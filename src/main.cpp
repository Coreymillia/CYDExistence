#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include "config.h"
#include "settings.h"
#include "memory.h"
#include "display.h"
#include "brain.h"
#include "touch_sense.h"
#include "portal.h"

static Settings settings;
static Memory mem;

static uint32_t bootMs = 0;
static uint32_t lastNtpTry = 0;
static uint32_t lastWifiTry = 0;
static uint32_t nextThoughtAt = 0;
static uint32_t lastThoughtShownAt = 0;
static uint32_t wakeOverrideUntil = 0;
static uint8_t currentBacklight = 255;

static bool timeValid = false;
static time_t cachedEpoch = 0;
static bool asleep = false;
static bool firstThoughtThisBoot = true;
static bool forceThink = false;
static bool wifiWarned = false;
static int wakeMin = 8 * 60;
static int sleepMin = 23 * 60;

static String serialBuf;

static void setBacklight(uint8_t level) {
    if (level == currentBacklight) return;
    currentBacklight = level;
    displayBacklight(level);
}

static void applyTimeConfig() {
    configTzTime(settings.tz.c_str(), "pool.ntp.org", "time.google.com",
                 "time.cloudflare.com");
    lastNtpTry = millis();
}

static bool connectWifi(uint32_t timeoutMs) {
    if (settings.wifiSsid.length() == 0) return false;
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(settings.wifiSsid.c_str(), settings.wifiPass.c_str());
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
        TouchEvents ev = touchPoll(millis());
        if (ev.longHold) portalRun(settings);
        delay(100);
    }
    return WiFi.status() == WL_CONNECTED;
}

static bool waitForTime(uint32_t timeoutMs) {
    uint32_t start = millis();
    while (millis() - start < timeoutMs) {
        time_t t = time(nullptr);
        if (t > 1700000000) return true;
        TouchEvents ev = touchPoll(millis());
        if (ev.longHold) portalRun(settings);
        delay(100);
    }
    return false;
}

static uint32_t nextIntervalMs(uint32_t nowMs, bool tValid, time_t epoch) {
    (void)nowMs;
    if (settings.demoMode) {
        return 18000 + (esp_random() % 9000);  // fast mock cycle for testing
    }
    int budget = settings.dailyBudget > 0 ? settings.dailyBudget : 1;
    if (!tValid) {
        return (uint32_t)(86400000UL / (uint32_t)budget);
    }
    int remaining = budget - (int)mem.dayCount;
    if (remaining <= 0) return 3600000UL;  // check again later; day reset wakes us

    int secToSleep = secondsUntilSleep(epoch, wakeMin, sleepMin);
    if (secToSleep <= 0) secToSleep = 86400;
    int iv = secToSleep / remaining;
    if (iv < 120) iv = 120;
    int jitter = iv / 12;
    if (jitter > 0) {
        iv += (int)(esp_random() % (uint32_t)(2 * jitter + 1)) - jitter;
    }
    if (iv < 90) iv = 90;
    return (uint32_t)iv * 1000UL;
}

static void doThought(uint32_t nowMs, bool tValid, time_t epoch, bool forced) {
    const bool demo = settings.demoMode;

    if (!demo) {
        if (!tValid && !forced) {
            nextThoughtAt = nowMs + 60000UL;
            return;
        }
        if (WiFi.status() != WL_CONNECTED) {
            if (!wifiWarned) {
                Serial.println("[brain] waiting for WiFi");
                wifiWarned = true;
            }
            nextThoughtAt = nowMs + 30000UL;
            return;
        }
        if (mem.dayCount >= settings.dailyBudget) {
            nextThoughtAt = nowMs + 3600000UL;
            return;
        }
    }
    wifiWarned = false;

    String category = pickCategory(mem);
    if (!demo) {
        // Reserve the request before sending so a crash/reboot can never let
        // the device spend more than its daily cap.
        mem.dayCount++;
        memorySave(mem);
    }

    int rssi = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0;
    time_t t = tValid ? epoch : (time_t)0;
    uint32_t uptime = nowMs - bootMs;

    BrainReply r = think(settings, mem, category, t, tValid, uptime,
                         firstThoughtThisBoot, rssi, ESP.getFreeHeap(),
                         WiFi.status() == WL_CONNECTED);

    if (r.ok) {
        memoryAddThought(mem, r.thought, r.mood, r.wonder, t);
        displayStartTyping(r.thought, r.mood, nowMs);
        displayMoodLed(r.mood);
        lastThoughtShownAt = nowMs;
        firstThoughtThisBoot = false;
        setBacklight(255);
        Serial.printf("[brain] (%s/%s%s) %s\n", category.c_str(), r.mood.c_str(),
                      demo ? "/demo" : "", r.thought.c_str());
        if (r.wonder.length() > 0) {
            Serial.printf("[brain] wonder: %s\n", r.wonder.c_str());
        }
        nextThoughtAt = nowMs + nextIntervalMs(nowMs, tValid, epoch);
    } else {
        Serial.printf("[brain] failed (http %d): %s\n", r.httpCode,
                      r.error.c_str());
        uint32_t backoff = 300000UL;  // 5 min
        if (r.httpCode == 429) backoff = 1800000UL;           // 30 min
        else if (r.httpCode == 401 || r.httpCode == 403) backoff = 3600000UL;
        nextThoughtAt = nowMs + backoff;
    }
}

static void printStatus(uint32_t nowMs) {
    time_t ep = time(nullptr);
    bool tv = ep > 1700000000;
    Serial.println("---- status ----");
    Serial.printf("WiFi: %s  IP: %s  RSSI: %d\n",
                  WiFi.status() == WL_CONNECTED ? "connected" : "offline",
                  WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "-",
                  WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0);
    Serial.printf("SSID: %s  key set: %s  demo: %s  invert: %s\n",
                  settings.wifiSsid.c_str(),
                  settings.groqKey.length() ? "yes" : "no",
                  settings.demoMode ? "yes" : "no",
                  settings.invertDisplay ? "yes" : "no");
    Serial.printf("Time: %s  %s\n", tv ? formatLocalTime(ep).c_str() : "not synced",
                  isAwakeAt(ep, wakeMin, sleepMin) || !tv ? "awake" : "asleep");
    Serial.printf("Wake/sleep: %s / %s  TZ: %s  budget: %u\n",
                  settings.wakeTime.c_str(), settings.sleepTime.c_str(),
                  settings.tz.c_str(), settings.dailyBudget);
    Serial.printf("Today: %u/%u  boot: %u  total thoughts: %u\n",
                  mem.dayCount, settings.dailyBudget, mem.bootCount,
                  mem.totalThoughts);
    Serial.printf("Mood: %s  pending touches: %u  last thoughts: %u\n",
                  mem.mood[0] ? mem.mood : "(none)", mem.pendingTouches,
                  mem.lastCount);
    Serial.printf("Heap: %u  uptime: %lus  next thought in: %lds\n",
                  ESP.getFreeHeap(), (unsigned long)((nowMs - bootMs) / 1000UL),
                  (long)((int32_t)(nextThoughtAt - nowMs) / 1000));
}

static void printPrompt() {
    time_t ep = time(nullptr);
    bool tv = ep > 1700000000;
    Memory tmp = mem;
    String cat = pickCategory(tmp);
    int rssi = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0;
    String p = buildPrompt(settings, mem, cat, tv ? ep : (time_t)0, tv,
                           millis() - bootMs, firstThoughtThisBoot, rssi,
                           ESP.getFreeHeap(), WiFi.status() == WL_CONNECTED);
    Serial.println("---- prompt preview ----");
    Serial.println(p);
    Serial.println("---- end prompt ----");
}

static void handleSerialLine(String line) {
    line.trim();
    String cmd = line;
    cmd.toLowerCase();
    if (cmd == "help") {
        Serial.println("commands: status, prompt, think, invert, demo, portal, resetmem, reboot");
    } else if (cmd == "status") {
        printStatus(millis());
    } else if (cmd == "prompt") {
        printPrompt();
    } else if (cmd == "think") {
        forceThink = true;
        wakeOverrideUntil = millis() + 90000UL;
        Serial.println("[cmd] forcing a thought now");
    } else if (cmd == "invert") {
        settings.invertDisplay = !settings.invertDisplay;
        saveSettings(settings);
        displaySetInvert(settings.invertDisplay);
        Serial.printf("[cmd] invert display: %s\n", settings.invertDisplay ? "on" : "off");
    } else if (cmd == "demo") {
        settings.demoMode = !settings.demoMode;
        saveSettings(settings);
        Serial.printf("[cmd] demo mode: %s\n", settings.demoMode ? "on" : "off");
    } else if (cmd == "portal") {
        portalRun(settings);
    } else if (cmd == "resetmem") {
        memoryReset(mem);
        Serial.println("[cmd] memory cleared");
    } else if (cmd == "reboot") {
        ESP.restart();
    } else if (cmd.length() > 0) {
        Serial.println("[cmd] unknown; type help");
    }
}

static void pollSerial() {
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n' || c == '\r') {
            if (serialBuf.length() > 0) {
                handleSerialLine(serialBuf);
                serialBuf = "";
            }
        } else if (serialBuf.length() < 120) {
            serialBuf += c;
        }
    }
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println();
    Serial.println("=== CYD-Existence ===");

    settings = loadSettings();
    wakeMin = parseHHMM(settings.wakeTime, 8 * 60);
    sleepMin = parseHHMM(settings.sleepTime, 23 * 60);

    displayBegin(settings.invertDisplay);
    touchBegin();
    displayShowMessage("EXISTENCE", "waking...",
                       displayMoodColor("curious"));

    memoryLoad(mem);
    Serial.printf("boot #%u, total thoughts: %u\n", mem.bootCount,
                  mem.totalThoughts);

    if (!settings.configured()) {
        Serial.println("[setup] no configuration; opening setup portal");
        portalRun(settings);
    }

    displayShowMessage("EXISTENCE", "finding the network...",
                       displayMoodColor("curious"));
    bool connected = connectWifi(settings.wifiSsid.length() ? 25000 : 0);
    if (connected) {
        Serial.printf("WiFi connected: %s  RSSI %d\n",
                      WiFi.localIP().toString().c_str(), WiFi.RSSI());
        displayShowMessage("EXISTENCE", "listening for the time...",
                           displayMoodColor("curious"));
        applyTimeConfig();
        if (waitForTime(12000)) {
            timeValid = true;
            cachedEpoch = time(nullptr);
            Serial.printf("time synced: %s\n", formatLocalTime(cachedEpoch).c_str());
        } else {
            Serial.println("[time] NTP did not answer yet; will retry");
        }
    } else if (settings.wifiSsid.length() > 0 && !settings.demoMode) {
        Serial.println("[setup] WiFi failed; opening setup portal");
        displayShowMessage("NO WIFI", "opening setup...", 0xF800);
        delay(1200);
        portalRun(settings);
    } else {
        Serial.println("[wifi] starting offline (demo mode)");
    }

    bootMs = millis();
    lastThoughtShownAt = bootMs;
    displayClear();
    setBacklight(200);
    displayLedOff();

    // First thought shortly after waking. demo mode is always awake and fast.
    nextThoughtAt = millis() + (settings.demoMode ? 2500UL : 5000UL);
    Serial.printf("ready. free heap: %u\n", ESP.getFreeHeap());
    Serial.println("type 'help' for serial commands");
}

void loop() {
    uint32_t nowMs = millis();

    // ---- touch as a faint sense + long hold to reopen setup -----------------
    TouchEvents ev = touchPoll(nowMs);
    if (ev.taps > 0) {
        mem.pendingTouches += ev.taps;
        if (mem.pendingTouches > 999) mem.pendingTouches = 999;
        Serial.printf("[touch] tap seen (pending %u)\n", mem.pendingTouches);
    }
    if (ev.longHold) {
        Serial.println("[touch] long hold: opening setup portal");
        displayShowMessage("CONFIG", "opening setup...", displayMoodColor("curious"));
        delay(400);
        portalRun(settings);
    }

    pollSerial();

    // ---- clock --------------------------------------------------------------
    time_t ep = time(nullptr);
    if (ep > 1700000000) {
        cachedEpoch = ep;
        timeValid = true;
    } else {
        timeValid = false;
    }

    // ---- day boundary / quota reset ----------------------------------------
    if (timeValid) {
        uint32_t dk = dayKeyFor(cachedEpoch);
        if (dk != mem.dayKey) {
            bool wasCapped = mem.dayCount >= settings.dailyBudget;
            mem.dayKey = dk;
            mem.dayCount = 0;
            memorySave(mem);
            Serial.printf("[day] new day %u; quota reset\n", dk);
            if (wasCapped) nextThoughtAt = nowMs + 5000UL;
        }
    }

    // ---- WiFi reconnect / NTP retry ----------------------------------------
    if (settings.wifiSsid.length() > 0) {
        if (WiFi.status() != WL_CONNECTED) {
            if (nowMs - lastWifiTry > 15000UL) {
                lastWifiTry = nowMs;
                WiFi.disconnect();
                WiFi.mode(WIFI_STA);
                WiFi.begin(settings.wifiSsid.c_str(), settings.wifiPass.c_str());
                Serial.println("[wifi] reconnecting...");
            }
        } else if (!timeValid &&
                   (lastNtpTry == 0 || nowMs - lastNtpTry > 30000UL)) {
            applyTimeConfig();
        }
    }

    // ---- wake / sleep -------------------------------------------------------
    bool scheduleAwake = settings.demoMode
                             ? true
                             : (timeValid ? isAwakeAt(cachedEpoch, wakeMin, sleepMin)
                                          : true);
    bool activeAwake = scheduleAwake || settings.demoMode ||
                       (int32_t)(wakeOverrideUntil - nowMs) > 0;

    if (!activeAwake) {
        if (!asleep) {
            asleep = true;
            displayShowMessage("", "", 0x0000);  // resets typing state
            setBacklight(0);
            displayLedOff();
            Serial.println("[sleep] going dark until wake time");
        }
        delay(10);
        return;
    }

    if (asleep) {
        asleep = false;
        displayClear();
        displayLedOff();
        setBacklight(220);
        nextThoughtAt = nowMs + 5000UL;
        lastThoughtShownAt = nowMs;
        Serial.println("[sleep] waking up");
    }

    // ---- display animation + backlight --------------------------------------
    displayUpdate(nowMs);
    uint8_t desired;
    if (displayTypingActive()) {
        desired = 255;
    } else if (nowMs - lastThoughtShownAt < 20000UL) {
        desired = 255;
    } else {
        desired = 70;
    }
    setBacklight(desired);

    // ---- think --------------------------------------------------------------
    if ((nowMs >= nextThoughtAt || forceThink) && !displayTypingActive()) {
        bool forced = forceThink;
        forceThink = false;
        doThought(nowMs, timeValid, cachedEpoch, forced);
    }

    delay(8);
}
