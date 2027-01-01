#include "portal.h"
#include "config.h"
#include "display.h"
#include "pixeljoy.h"
#include "touch_sense.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>

static WebServer server(80);
static DNSServer dns;
static Settings* portalCurrentSettings = nullptr;
static bool portalSkipRequested = false;

// ---- WiFi scan cache -------------------------------------------------------
struct WifiEntry {
    String ssid;
    int rssi = -999;
    int ch = 0;
    bool enc = false;
};

static WifiEntry scanCache[24];
static int scanCount = 0;
static uint32_t scanAt = 0;

static void doScan(bool force) {
    if (!force && scanCount > 0 && millis() - scanAt < 15000) return;
    int n = WiFi.scanNetworks(false, true);
    scanCount = 0;
    for (int i = 0; i < n; i++) {
        String ssid = WiFi.SSID(i);
        if (ssid.length() == 0) continue;
        int rssi = WiFi.RSSI(i);
        bool enc = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
        int ch = WiFi.channel(i);
        int found = -1;
        for (int k = 0; k < scanCount; k++) {
            if (scanCache[k].ssid == ssid) {
                found = k;
                break;
            }
        }
        if (found >= 0) {
            if (rssi > scanCache[found].rssi) {
                scanCache[found].rssi = rssi;
                scanCache[found].ch = ch;
                scanCache[found].enc = enc;
            }
        } else if (scanCount < 24) {
            scanCache[scanCount].ssid = ssid;
            scanCache[scanCount].rssi = rssi;
            scanCache[scanCount].ch = ch;
            scanCache[scanCount].enc = enc;
            scanCount++;
        }
    }
    WiFi.scanDelete();
    for (int a = 0; a < scanCount; a++) {
        for (int b = a + 1; b < scanCount; b++) {
            if (scanCache[b].rssi > scanCache[a].rssi) {
                WifiEntry tmp = scanCache[a];
                scanCache[a] = scanCache[b];
                scanCache[b] = tmp;
            }
        }
    }
    scanAt = millis();
}

// ---- timezone options ------------------------------------------------------
struct TzOption {
    const char* label;
    const char* tz;
};

static const TzOption TZ_OPTIONS[] = {
    {"US Eastern (New York)", "EST5EDT,M3.2.0,M11.1.0"},
    {"US Central (Chicago)", "CST6CDT,M3.2.0,M11.1.0"},
    {"US Mountain (Denver)", "MST7MDT,M3.2.0,M11.1.0"},
    {"US Arizona (Phoenix)", "MST7"},
    {"US Pacific (Los Angeles)", "PST8PDT,M3.2.0,M11.1.0"},
    {"US Alaska", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"US Hawaii", "HST10"},
    {"UTC", "UTC0"},
    {"UK / Ireland", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Central Europe (Berlin/Paris)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Eastern Europe (Athens/Helsinki)", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"India", "IST-5:30"},
    {"China / Singapore", "CST-8"},
    {"Japan / Korea", "JST-9"},
    {"Australia (Sydney)", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"New Zealand", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
};
static const int TZ_COUNT = sizeof(TZ_OPTIONS) / sizeof(TZ_OPTIONS[0]);

// ---- helpers ---------------------------------------------------------------
static String htmlEscape(const String& in) {
    String out;
    out.reserve(in.length() + 16);
    for (unsigned i = 0; i < in.length(); i++) {
        char c = in.charAt(i);
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out += c; break;
        }
    }
    return out;
}

static String pageForm(const Settings& cur) {
    String wake = cur.wakeTime.length() ? cur.wakeTime : String(DEF_WAKE);
    String sleep = cur.sleepTime.length() ? cur.sleepTime : String(DEF_SLEEP);
    String tz = cur.tz.length() ? cur.tz : String(DEF_TZ);

    String h;
    h.reserve(7000);
    h += F("<!DOCTYPE html><html><head><meta charset='utf-8'>"
           "<meta name='viewport' content='width=device-width,initial-scale=1'>"
           "<title>CYD Existence Setup</title><style>"
           "body{font-family:system-ui,sans-serif;background:#0b0d10;color:#d9e2e8;"
           "margin:0;padding:18px;}h1{font-size:20px;color:#58d6d6;margin:0 0 4px;}"
           "p{color:#93a1ad;font-size:13px;margin:0 0 16px;}"
           "label{display:block;font-size:12px;color:#9fb0be;margin:12px 0 4px;}"
           "input[type=text],input[type=password],input[type=time],input[type=number],"
           "select{width:100%;box-sizing:border-box;padding:9px;border-radius:6px;"
           "border:1px solid #2a333c;background:#141a20;color:#e8f0f5;font-size:15px;}"
           ".row{display:flex;gap:10px;}.row>div{flex:1;}"
           ".chk{display:flex;align-items:center;gap:8px;margin:14px 0;font-size:14px;}"
           ".hint{font-size:11px;color:#6f7f8c;margin-top:4px;}"
           "button,.btn{display:inline-block;margin-top:14px;width:100%;box-sizing:border-box;"
           "padding:12px;border:0;border-radius:8px;background:#1d9a9a;color:#031313;"
           "font-size:16px;font-weight:700;text-align:center;text-decoration:none;}"
           ".secondary{background:#2b3540;color:#d9e2e8;}"
           "a{color:#58d6d6;}"
           "</style></head><body><h1>CYD Existence</h1>"
           "<p>Configure the device, save, and it will restart.</p>"
           "<form method='POST' action='/save'>");

    // ---- WiFi scanner dropdown ----
    h += "<label>WiFi network (2.4 GHz) - <a href='/'>rescan</a></label>";
    h += "<select name='ssid'>";
    bool savedListed = false;
    if (cur.wifiSsid.length() > 0) {
        for (int i = 0; i < scanCount; i++) {
            if (scanCache[i].ssid == cur.wifiSsid) savedListed = true;
        }
    }
    if (cur.wifiSsid.length() > 0 && !savedListed) {
        h += "<option value='" + htmlEscape(cur.wifiSsid) + "' selected>" +
             htmlEscape(cur.wifiSsid) + " (saved)</option>";
        savedListed = true;
    }
    for (int i = 0; i < scanCount; i++) {
        const WifiEntry& e = scanCache[i];
        String label = e.ssid + "  (" + String(e.rssi) + " dBm, ch" +
                       String(e.ch) + (e.enc ? ", locked" : ", open") + ")";
        h += "<option value='" + htmlEscape(e.ssid) + "'";
        if (e.ssid == cur.wifiSsid) h += " selected";
        h += ">" + htmlEscape(label) + "</option>";
    }
    if (scanCount == 0 && cur.wifiSsid.length() == 0) {
        h += "<option value=''>(no networks found - type one below)</option>";
    }
    h += "</select>";
    h += "<label>or type a network name (overrides the list)</label>"
         "<input type='text' name='ssid_manual' maxlength='32' value='' "
         "placeholder='hidden / not listed SSID'>";
    h += "<label>WiFi password</label><input type='password' name='pass' "
         "maxlength='64' value='" + htmlEscape(cur.wifiPass) + "'>";

    // ---- AI provider / keys ----
    h += "<label>AI provider</label><select name='provider'>";
    h += String("<option value='0'") +
         (cur.provider == PROVIDER_GROQ ? " selected" : "") +
         ">Groq (free tier, 3-model failover)</option>";
    h += String("<option value='1'") +
         (cur.provider == PROVIDER_DEEPSEEK ? " selected" : "") +
         ">DeepSeek (paid alternative)</option>";
    h += "</select>";
    h += "<div class='hint'>DeepSeek uses deepseek-flash only (non-thinking) with a "
         "small 240-token completion cap.</div>";
    h += "<label>Groq API key</label><input type='text' name='key' maxlength='160' value='" +
         htmlEscape(cur.groqKey) + "'>"
         "<div class='hint'>Stored only in the device's flash.</div>";
    h += String("<label class='chk'><input type='checkbox' name='dssave' ") +
         (cur.deepseekPeakSaver ? "checked" : "") +
         "> DeepSeek peak saver (use Groq during 01-04 and 06-10 UTC weekdays)</label>";
    // ---- PixelJoy BLE LED panel ----
    h += String("<label class='chk'><input type='checkbox' name='pjen' ") +
         (cur.pjEnabled ? "checked" : "") +
         "> Enable PixelJoy BLE LED mirror (latest thought/chat)</label>";
    h += "<label>PixelJoy BLE address (aa:bb:cc:dd:ee:ff)</label>"
         "<input type='text' name='pjaddr' maxlength='17' value='" +
         htmlEscape(cur.pjAddress) + "' placeholder='aa:bb:cc:dd:ee:ff'>";
    h += "<label>PixelJoy model PID</label>"
         "<input type='text' name='pjmdl' maxlength='4' value='" +
         htmlEscape(cur.pjModel) + "' placeholder='P0AD'>";
    h += "<label>PixelJoy color</label><select name='pjcol'>";
    for (uint8_t i = 0; i < pixelJoyColorCount(); i++) {
        h += String("<option value='") + String(i) + "'" +
             (cur.pjColor == i ? " selected" : "") + ">" +
             String(pixelJoyColorName(i)) + "</option>";
    }
    h += "</select>";
    h += "<label>PixelJoy scroll speed</label><select name='pjspd'>";
    for (uint8_t i = 0; i < 3; i++) {
        h += String("<option value='") + String(i) + "'" +
             (cur.pjSpeed == i ? " selected" : "") + ">" +
             String(pixelJoySpeedName(i)) + "</option>";
    }
    h += "</select>";
    h += "<div class='hint'>Live mirror briefly turns WiFi off, connects BLE, "
         "sends the newest thought or chat reply, then restores WiFi. Disabled "
         "during sleep. Run serial pjtest once to discover/save a panel.</div>";
    h += "<label>MIX settings (which sources are mixed in)</label>";
    h += String("<label class='chk'><input type='checkbox' name='mixcb' ") +
         ((cur.mixMask & 1u) ? "checked" : "") + "> CHATBOT</label>";
    h += String("<label class='chk'><input type='checkbox' name='mixwiki' ") +
         ((cur.mixMask & 2u) ? "checked" : "") + "> WIKI</label>";
    h += String("<label class='chk'><input type='checkbox' name='mixjokes' ") +
         ((cur.mixMask & 4u) ? "checked" : "") + "> JOKES (dad jokes)</label>";
    h += String("<label class='chk'><input type='checkbox' name='mixquotes' ") +
         ((cur.mixMask & 8u) ? "checked" : "") + "> QUOTES</label>";
    h += "<div class='hint'>NWS frequency is still controlled by NWS SET on "
         "Page 7. If all are off, MIX falls back to CHATBOT.</div>";
    h += "<label>DeepSeek API key (optional paid provider)</label>"
         "<input type='password' name='dskey' maxlength='160' value='" +
         htmlEscape(cur.deepseekKey) + "'>"
         "<div class='hint'>Stored only in the device's flash. Used when "
         "AI provider is set to DeepSeek.</div>";

    // ---- schedule / budget ----
    h += "<div class='row'><div><label>Wake time</label>"
         "<input type='time' name='wake' value='" + htmlEscape(wake) + "'></div>"
         "<div><label>Sleep time</label>"
         "<input type='time' name='sleep' value='" + htmlEscape(sleep) + "'></div></div>";
    h += "<div class='hint'>Same time for both = always awake. If wake is later "
         "than sleep, the window runs overnight.</div>";

    h += "<label>Thoughts per day (Groq requests, max " + String(MAX_BUDGET) + ")</label>"
         "<input type='number' name='budget' min='1' max='" + String(MAX_BUDGET) +
         "' value='" + String(cur.dailyBudget) + "'>";

    // ---- GPS coordinates (NWS weather alerts) ----
    h += "<label>Latitude / Longitude (for NWS weather alerts)</label>";
    h += "<div class='row'><div><input type='text' name='lat' maxlength='15' "
         "placeholder='e.g. 40.7128' value='" + htmlEscape(cur.latitude) +
         "'></div><div><input type='text' name='lon' maxlength='15' "
         "placeholder='e.g. -74.0060' value='" + htmlEscape(cur.longitude) +
         "'></div></div>";
    h += "<div class='hint'>US coordinates enable free NWS active weather "
         "alerts in the character's context. Leave blank to disable.</div>";

    // ---- timezone dropdown ----
    h += "<label>Timezone</label><select name='tz'>";
    bool tzMatched = false;
    for (int i = 0; i < TZ_COUNT; i++) {
        h += "<option value='" + String(TZ_OPTIONS[i].tz) + "'";
        if (tz == TZ_OPTIONS[i].tz) {
            h += " selected";
            tzMatched = true;
        }
        h += ">" + String(TZ_OPTIONS[i].label) + "</option>";
    }
    if (!tzMatched) {
        h += "<option value='" + htmlEscape(tz) + "' selected>Custom: " +
             htmlEscape(tz) + "</option>";
    }
    h += "</select>";

    // ---- display colours ----
    h += "<label>Background colour</label><select name='bg'>";
    for (uint8_t i = 0; i < displayBgCount(); i++) {
        h += "<option value='" + String(i) + "'";
        if (cur.bgColor == i) h += " selected";
        h += ">" + String(displayBgName(i)) + "</option>";
    }
    h += "</select>";
    h += "<label>Text colour</label><select name='txt'>";
    for (uint8_t i = 0; i < displayTextCount(); i++) {
        h += "<option value='" + String(i) + "'";
        if (cur.textColor == i) h += " selected";
        h += ">" + String(displayTextName(i)) + "</option>";
    }
    h += "</select>";

    // ---- display / behaviour ----
    h += String("<label class='chk'><input type='checkbox' name='demo' ") +
         (cur.demoMode ? "checked" : "") +
         "> Demo mode (offline, fast mock thoughts, no Groq calls)</label>";
    h += String("<label class='chk'><input type='checkbox' name='invert' ") +
         (cur.invertDisplay ? "checked" : "") +
         "> Invert display colours</label>";
    h += String("<label class='chk'><input type='checkbox' name='rgbswap' ") +
         (cur.colorSwap ? "checked" : "") +
         "> Swap red / blue colour order (fix BGR/RGB panels)</label>";

    h += "<label>Sleep screen style</label><select name='sleepstyle'>";
    for (int i = 0; i < 3; i++) {
        h += "<option value='" + String(i) + "'";
        if (cur.sleepStyle == i) h += " selected";
        h += ">" + String(displaySleepStyleName(i)) + "</option>";
    }
    h += "</select>";
    h += "<div class='hint'>CANNED = typed sleep thoughts; VISUAL = calm "
         "screensavers; MIX = both alternating.</div>";
    h += String("<label class='chk'><input type='checkbox' name='chime' ") +
         (cur.clockChime ? "checked" : "") +
         "> Hourly clock chime (local, canned, no Groq)</label>";
    h += String("<label class='chk'><input type='checkbox' name='pausegroq' ") +
         (cur.pauseGroq ? "checked" : "") +
         "> Pause Groq requests</label>";

    h += "<button type='submit'>Save &amp; restart</button>";
    h += "<button type='submit' class='secondary' formaction='/skip' "
         "formmethod='post'>Skip AP / use demo mode</button>";
    h += "<a class='btn secondary' href='/close'>Close AP and restart</a>";
    h += "</form></body></html>";
    return h;
}

static Settings settingsFromForm(const Settings& base, bool forceDemo) {
    Settings s = base;
    String manual = server.arg("ssid_manual");
    manual.trim();
    if (manual.length() > 0) {
        s.wifiSsid = manual;
    } else if (server.hasArg("ssid")) {
        s.wifiSsid = server.arg("ssid");
    }
    if (server.hasArg("pass")) s.wifiPass = server.arg("pass");
    if (server.hasArg("key")) s.groqKey = server.arg("key");
    if (server.hasArg("dskey")) s.deepseekKey = server.arg("dskey");
    if (server.hasArg("provider")) {
        s.provider = (uint8_t)constrain(server.arg("provider").toInt(), 0,
                                        PROVIDER_COUNT - 1);
    }
    if (server.hasArg("pjaddr")) s.pjAddress = server.arg("pjaddr");
    if (server.hasArg("pjmdl")) s.pjModel = server.arg("pjmdl");
    if (server.hasArg("pjcol")) {
        s.pjColor = (uint8_t)constrain(server.arg("pjcol").toInt(), 0, 7);
    }
    if (server.hasArg("pjspd")) {
        s.pjSpeed = (uint8_t)constrain(server.arg("pjspd").toInt(), 0, 2);
    }
    if (server.hasArg("wake")) s.wakeTime = server.arg("wake");
    if (server.hasArg("sleep")) s.sleepTime = server.arg("sleep");
    if (server.hasArg("tz")) s.tz = server.arg("tz");
    if (server.hasArg("budget")) {
        s.dailyBudget = (uint16_t)constrain(server.arg("budget").toInt(), 1, MAX_BUDGET);
    }
    if (server.hasArg("bg")) {
        s.bgColor = (uint8_t)constrain(server.arg("bg").toInt(), 0,
                                      (int)displayBgCount() - 1);
    }
    if (server.hasArg("txt")) {
        s.textColor = (uint8_t)constrain(server.arg("txt").toInt(), 0,
                                        (int)displayTextCount() - 1);
    }
    if (server.hasArg("lat")) {
        String v = server.arg("lat");
        v.trim();
        float f;
        if (parseCoord(v, -90.0f, 90.0f, f)) s.latitude = v;
        else s.latitude = "";
    }
    if (server.hasArg("lon")) {
        String v = server.arg("lon");
        v.trim();
        float f;
        if (parseCoord(v, -180.0f, 180.0f, f)) s.longitude = v;
        else s.longitude = "";
    }
    if (server.hasArg("sleepstyle")) {
        s.sleepStyle = (uint8_t)constrain(server.arg("sleepstyle").toInt(), 0, 2);
    }
    s.clockChime = server.hasArg("chime");
    s.pauseGroq = server.hasArg("pausegroq");
    s.deepseekPeakSaver = server.hasArg("dssave");
    s.pjEnabled = server.hasArg("pjen");
    uint8_t mixMask = 0;
    if (server.hasArg("mixcb")) mixMask |= 1u;
    if (server.hasArg("mixwiki")) mixMask |= 2u;
    if (server.hasArg("mixjokes")) mixMask |= 4u;
    if (server.hasArg("mixquotes")) mixMask |= 8u;
    s.mixMask = mixMask;
    s.demoMode = forceDemo ? true : server.hasArg("demo");
    s.invertDisplay = server.hasArg("invert");
    s.colorSwap = server.hasArg("rgbswap");

    s.wifiSsid.trim();
    s.groqKey.trim();
    s.deepseekKey.trim();
    s.pjAddress.trim();
    s.pjModel.trim();
    s.pjModel.toUpperCase();
    s.tz.trim();
    if (parseHHMM(s.wakeTime, -1) < 0) s.wakeTime = DEF_WAKE;
    if (parseHHMM(s.sleepTime, -1) < 0) s.sleepTime = DEF_SLEEP;
    if (s.tz.length() == 0) s.tz = DEF_TZ;
    return s;
}

static void handleRoot() {
    Settings cur = portalCurrentSettings ? *portalCurrentSettings : Settings();
    doScan(false);
    server.send(200, "text/html", pageForm(cur));
}

static void handleSave() {
    Settings base = portalCurrentSettings ? *portalCurrentSettings : Settings();
    Settings s = settingsFromForm(base, false);
    if (s.wifiSsid.length() == 0 && !s.demoMode) {
        server.send(200, "text/html",
                    "<!DOCTYPE html><html><body style='font-family:sans-serif;"
                    "background:#0b0d10;color:#d9e2e8;padding:20px'>"
                    "<h2 style='color:#e08a6a'>WiFi name is required</h2>"
                    "<p><a style='color:#58d6d6' href='/'>Go back</a></p>"
                    "</body></html>");
        return;
    }
    saveSettings(s);
    if (portalCurrentSettings) *portalCurrentSettings = s;

    String h = F("<!DOCTYPE html><html><head><meta charset='utf-8'>"
                 "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                 "<style>body{font-family:sans-serif;background:#0b0d10;color:#d9e2e8;"
                 "padding:24px;}h2{color:#58d6d6;}</style></head><body>"
                 "<h2>Saved</h2><p>Restarting. You can rejoin your normal WiFi now.</p>"
                 "</body></html>");
    server.send(200, "text/html", h);
    delay(800);
    ESP.restart();
}

static void handleSkip() {
    Settings base = portalCurrentSettings ? *portalCurrentSettings : Settings();
    Settings s = settingsFromForm(base, true);
    saveSettings(s);
    if (portalCurrentSettings) *portalCurrentSettings = s;
    server.send(200, "text/html",
                "<!DOCTYPE html><html><body style='font-family:sans-serif;"
                "background:#0b0d10;color:#d9e2e8;padding:24px'>"
                "<h2 style='color:#58d6d6'>Demo mode</h2>"
                "<p>Closing the setup AP and starting in demo mode.</p>"
                "</body></html>");
    portalSkipRequested = true;
}

static void handleClose() {
    server.send(200, "text/html",
                "<!DOCTYPE html><html><body style='font-family:sans-serif;"
                "background:#0b0d10;color:#d9e2e8;padding:24px'>"
                "<h2 style='color:#58d6d6'>Restarting</h2>"
                "<p>Closing the setup AP.</p>"
                "</body></html>");
    delay(600);
    ESP.restart();
}

static void handleNotFound() {
    server.sendHeader("Location", String("http://") + PORTAL_IP + "/", true);
    server.send(302, "text/plain", "");
}

static void closePortal() {
    server.stop();
    dns.stop();
    WiFi.scanDelete();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    scanCount = 0;
}

bool portalRun(Settings& current) {
    portalCurrentSettings = &current;
    portalSkipRequested = false;
    scanCount = 0;

    WiFi.disconnect(true);
    WiFi.mode(WIFI_AP_STA);  // AP_STA so the WiFi scanner can scan while the AP is up
    WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1),
                      IPAddress(255, 255, 255, 0));
    WiFi.softAP(AP_SSID);

    displayBacklight(220);
    displayLedOff();
    displayShowSetup(String(AP_SSID), String(PORTAL_IP), current.invertDisplay);

    dns.start(53, "*", WiFi.softAPIP());
    server.on("/", HTTP_GET, handleRoot);
    server.on("/save", HTTP_POST, handleSave);
    server.on("/skip", HTTP_POST, handleSkip);
    server.on("/close", HTTP_GET, handleClose);
    server.onNotFound(handleNotFound);
    server.begin();

    Serial.println("[portal] setup AP started");
    Serial.print("[portal] join: ");
    Serial.println(AP_SSID);
    Serial.print("[portal] open: http://");
    Serial.println(PORTAL_IP);

    while (true) {
        dns.processNextRequest();
        server.handleClient();

        TouchEvents ev = touchPoll(millis());
        if (ev.taps > 0) {
            int x = ev.x, y = ev.y;
            Serial.printf("[portal] tap x=%d y=%d\n", x, y);
            if (y >= SETUP_BTN_Y && y < SETUP_BTN_Y + SETUP_BTN_H) {
                if (x >= SETUP_INVERT_X && x < SETUP_INVERT_X + SETUP_INVERT_W) {
                    current.invertDisplay = !current.invertDisplay;
                    saveSettings(current);
                    displaySetInvert(current.invertDisplay);
                    displayShowSetup(String(AP_SSID), String(PORTAL_IP),
                                     current.invertDisplay);
                    Serial.printf("[portal] invert: %s\n",
                                  current.invertDisplay ? "on" : "off");
                } else if (x >= SETUP_SKIP_X && x < SETUP_SKIP_X + SETUP_SKIP_W) {
                    current.demoMode = true;
                    saveSettings(current);
                    portalSkipRequested = true;
                    Serial.println("[portal] skip AP -> demo mode");
                }
            }
        }

        if (portalSkipRequested) {
            delay(400);
            closePortal();
            return true;
        }
        delay(2);
    }
}
