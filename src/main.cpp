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

// ---- UI state --------------------------------------------------------------
static int currentMode = MODE_CALM;
static bool settingsOpen = false;
static String lastThoughtText;
static String lastThoughtMood = "calm";
static bool haveThought = false;

static String serialBuf;

static void setBacklight(uint8_t level) {
    if (level == currentBacklight) return;
    currentBacklight = level;
    displayBacklight(level);
}

static void renderMain() {
    if (settingsOpen) {
        displayDrawHeader(currentMode, true);
        displayDrawSettings(settings.invertDisplay, settings.colorSwap,
                            settings.demoMode);
    } else {
        displayDrawHeader(currentMode, false);
        if (haveThought) {
            displayShowStatic(lastThoughtText, lastThoughtMood, currentMode);
        } else {
            displayClearContent();
        }
    }
}

static void changeMode(int dir) {
    int m = currentMode + dir;
    if (m < MODE_CALM) m = MODE_MAX;
    if (m > MODE_MAX) m = MODE_CALM;
    currentMode = m;
    settings.mode = (uint8_t)currentMode;
    saveSettings(settings);
    renderMain();
    Serial.printf("[mode] %d\n", currentMode);
}

static void applyPortalResult() {
    // The portal may have changed settings and returns here only when the
    // user skipped / chose demo mode (save & close restart the device).
    displaySetInvert(settings.invertDisplay);
    displaySetColorSwap(settings.colorSwap);
    wakeMin = parseHHMM(settings.wakeTime, 8 * 60);
    sleepMin = parseHHMM(settings.sleepTime, 23 * 60);
    lastWifiTry = 0;
}

static bool handleUiTap(int x, int y) {
    if (y >= 0 && y < HEADER_H) {
        if (x >= 0 && x < HDR_BACK_W) {
            if (settingsOpen) {
                settingsOpen = false;
                renderMain();
            } else {
                changeMode(-1);
            }
        } else if (x >= HDR_BACK_W && x < HDR_BACK_W + HDR_FWD_W) {
            if (!settingsOpen) changeMode(+1);
        } else if (x >= HDR_SET_X) {
            if (settingsOpen) {
                settingsOpen = false;
            } else {
                displayStop();
                settingsOpen = true;
            }
            renderMain();
        }
        return true;  // header taps are always UI, never "a touch from outside"
    }

    if (!settingsOpen) return false;

    if (x >= SET_ROW_X && x <= SET_ROW_X + SET_ROW_W) {
        for (int i = 0; i < SET_ROW_COUNT; i++) {
            int ry = SET_ROW_Y + i * SET_ROW_GAP;
            if (y >= ry && y < ry + SET_ROW_H) {
                switch (i) {
                    case 0:
                        settings.invertDisplay = !settings.invertDisplay;
                        saveSettings(settings);
                        displaySetInvert(settings.invertDisplay);
                        break;
                    case 1:
                        settings.colorSwap = !settings.colorSwap;
                        saveSettings(settings);
                        displaySetColorSwap(settings.colorSwap);
                        break;
                    case 2:
                        settings.demoMode = !settings.demoMode;
                        saveSettings(settings);
                        break;
                    case 3: {
                        bool res = portalRun(settings);
                        applyPortalResult();
                        if (res) settingsOpen = false;
                        break;
                    }
                    case 4:
                        settingsOpen = false;
                        break;
                }
                renderMain();
                return true;
            }
        }
    }
    return true;  // settings screen consumes all content taps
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
        if (ev.longHold) {
            displayStop();
            portalRun(settings);
            applyPortalResult();
        }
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
        if (ev.longHold) {
            displayStop();
            portalRun(settings);
            applyPortalResult();
        }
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
    if (remaining <= 0) return 3600000UL;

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
        lastThoughtText = r.thought;
        lastThoughtMood = r.mood;
        haveThought = true;
        if (!settingsOpen) {
            displayStartTyping(r.thought, r.mood, nowMs, currentMode);
        }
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
        if (r.httpCode == 429) backoff = 1800000UL;
        else if (r.httpCode == 401 || r.httpCode == 403) backoff = 3600000UL;
        nextThoughtAt = nowMs + backoff;
    }
}

static void printStatus(uint32_t nowMs) {
    time_t ep = time(nullptr);
    bool tv = ep > 1700000000;
    Serial.println("---- status ----");
    Serial.printf("Mode: %d  settingsOpen: %s  haveThought: %s\n",
                  currentMode, settingsOpen ? "yes" : "no",
                  haveThought ? "yes" : "no");
    Serial.printf("WiFi: %s  IP: %s  RSSI: %d\n",
                  WiFi.status() == WL_CONNECTED ? "connected" : "offline",
                  WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "-",
                  WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0);
    Serial.printf("SSID: %s  key set: %s  demo: %s  invert: %s  rgbswap: %s\n",
                  settings.wifiSsid.c_str(),
                  settings.groqKey.length() ? "yes" : "no",
                  settings.demoMode ? "yes" : "no",
                  settings.invertDisplay ? "yes" : "no",
                  settings.colorSwap ? "yes" : "no");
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
        Serial.println("commands: status, prompt, think, mode, invert, rgb, demo, portal, resetmem, reboot");
    } else if (cmd == "status") {
        printStatus(millis());
    } else if (cmd == "prompt") {
        printPrompt();
    } else if (cmd == "think") {
        forceThink = true;
        wakeOverrideUntil = millis() + 90000UL;
        Serial.println("[cmd] forcing a thought now");
    } else if (cmd == "mode") {
        changeMode(+1);
    } else if (cmd == "invert") {
        settings.invertDisplay = !settings.invertDisplay;
        saveSettings(settings);
        displaySetInvert(settings.invertDisplay);
        if (settingsOpen) renderMain();
        Serial.printf("[cmd] invert display: %s\n",
                      settings.invertDisplay ? "on" : "off");
    } else if (cmd == "rgb") {
        settings.colorSwap = !settings.colorSwap;
        saveSettings(settings);
        displaySetColorSwap(settings.colorSwap);
        renderMain();
        Serial.printf("[cmd] color swap: %s\n", settings.colorSwap ? "on" : "off");
    } else if (cmd == "demo") {
        settings.demoMode = !settings.demoMode;
        saveSettings(settings);
        if (settingsOpen) renderMain();
        Serial.printf("[cmd] demo mode: %s\n", settings.demoMode ? "on" : "off");
    } else if (cmd == "portal") {
        displayStop();
        bool res = portalRun(settings);
        applyPortalResult();
        asleep = false;
        if (res) {
            settingsOpen = false;
            renderMain();
        }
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
    currentMode = settings.mode;

    displayBegin(settings.invertDisplay, settings.colorSwap);
    touchBegin();
    displayShowMessage("EXISTENCE", "waking...",
                       displayMoodColor("curious"));

    memoryLoad(mem);
    Serial.printf("boot #%u, total thoughts: %u\n", mem.bootCount,
                  mem.totalThoughts);

    if (!settings.configured()) {
        Serial.println("[setup] no configuration; opening setup portal");
        portalRun(settings);
        applyPortalResult();
    }
    currentMode = settings.mode;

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
            Serial.printf("time synced: %s\n",
                          formatLocalTime(cachedEpoch).c_str());
        } else {
            Serial.println("[time] NTP did not answer yet; will retry");
        }
    } else if (settings.wifiSsid.length() > 0 && !settings.demoMode) {
        Serial.println("[setup] WiFi failed; opening setup portal");
        displayShowMessage("NO WIFI", "opening setup...", 0xF800);
        delay(1200);
        displayStop();
        portalRun(settings);
        applyPortalResult();
    } else {
        Serial.println("[wifi] starting offline (demo mode)");
    }

    bootMs = millis();
    lastThoughtShownAt = bootMs;
    haveThought = false;
    settingsOpen = false;
    displayStop();
    renderMain();
    setBacklight(200);
    displayLedOff();

    nextThoughtAt = millis() + (settings.demoMode ? 2500UL : 5000UL);
    Serial.printf("ready. mode %d, free heap: %u\n", currentMode,
                  ESP.getFreeHeap());
    Serial.println("type 'help' for serial commands");
}

void loop() {
    uint32_t nowMs = millis();

    // ---- touch: header/settings UI, sense taps, long hold for setup ---------
    TouchEvents ev = touchPoll(nowMs);
    if (ev.taps > 0) {
        Serial.printf("[touch] tap x=%d y=%d raw=%d,%d\n", ev.x, ev.y,
                      ev.rawX, ev.rawY);
        bool consumed = handleUiTap(ev.x, ev.y);
        if (!consumed && !settingsOpen) {
            mem.pendingTouches += ev.taps;
            if (mem.pendingTouches > 999) mem.pendingTouches = 999;
            Serial.printf("[touch] sense tap (pending %u)\n", mem.pendingTouches);
        }
    }
    if (ev.longHold) {
        Serial.println("[touch] long hold: opening setup portal");
        displayShowMessage("CONFIG", "opening setup...",
                           displayMoodColor("curious"));
        delay(300);
        displayStop();
        portalRun(settings);
        applyPortalResult();
        settingsOpen = false;
        asleep = false;
        renderMain();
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
            displayStop();
            setBacklight(0);
            displayLedOff();
            Serial.println("[sleep] going dark until wake time");
        }
        delay(10);
        return;
    }

    if (asleep) {
        asleep = false;
        displayStop();
        haveThought = false;
        displayLedOff();
        setBacklight(220);
        renderMain();
        nextThoughtAt = nowMs + 5000UL;
        lastThoughtShownAt = nowMs;
        Serial.println("[sleep] waking up");
    }

    // ---- display animation + backlight --------------------------------------
    displayUpdate(nowMs);
    uint8_t desired;
    if (settingsOpen || displayTypingActive()) {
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
