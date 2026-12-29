#include "portal.h"
#include "config.h"
#include "display.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>

static WebServer server(80);
static DNSServer dns;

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
    h.reserve(5000);
    h += F("<!DOCTYPE html><html><head><meta charset='utf-8'>"
           "<meta name='viewport' content='width=device-width,initial-scale=1'>"
           "<title>CYD Existence Setup</title><style>"
           "body{font-family:system-ui,sans-serif;background:#0b0d10;color:#d9e2e8;"
           "margin:0;padding:18px;}h1{font-size:20px;color:#58d6d6;margin:0 0 4px;}"
           "p{color:#93a1ad;font-size:13px;margin:0 0 16px;}"
           "label{display:block;font-size:12px;color:#9fb0be;margin:12px 0 4px;}"
           "input[type=text],input[type=password],input[type=time],input[type=number]{"
           "width:100%;box-sizing:border-box;padding:9px;border-radius:6px;"
           "border:1px solid #2a333c;background:#141a20;color:#e8f0f5;font-size:15px;}"
           ".row{display:flex;gap:10px;}.row>div{flex:1;}"
           ".chk{display:flex;align-items:center;gap:8px;margin:14px 0;font-size:14px;}"
           ".hint{font-size:11px;color:#6f7f8c;margin-top:4px;}"
           "button{margin-top:18px;width:100%;padding:12px;border:0;border-radius:8px;"
           "background:#1d9a9a;color:#031313;font-size:16px;font-weight:700;}"
           "</style></head><body><h1>CYD Existence</h1>"
           "<p>Configure the device, then it will restart and wake up.</p>"
           "<form method='POST' action='/save'>");

    h += "<label>WiFi network (2.4 GHz)</label><input type='text' name='ssid' maxlength='32' value='" +
         htmlEscape(cur.wifiSsid) + "'><label>WiFi password</label>"
         "<input type='password' name='pass' maxlength='64' value='" +
         htmlEscape(cur.wifiPass) + "'>";
    h += "<label>Groq API key</label><input type='text' name='key' maxlength='160' value='" +
         htmlEscape(cur.groqKey) + "'>"
         "<div class='hint'>Stored only in the device's flash.</div>";

    h += "<div class='row'><div><label>Wake time</label>"
         "<input type='time' name='wake' value='" + htmlEscape(wake) + "'></div>"
         "<div><label>Sleep time</label>"
         "<input type='time' name='sleep' value='" + htmlEscape(sleep) + "'></div></div>";
    h += "<div class='hint'>Same time for both = always awake. If wake is later "
         "than sleep, the window runs overnight.</div>";

    h += "<label>Thoughts per day (Groq requests, max " + String(MAX_BUDGET) + ")</label>"
         "<input type='number' name='budget' min='1' max='" + String(MAX_BUDGET) + "' value='" +
         String(cur.dailyBudget) + "'>";

    h += "<label>Timezone (POSIX TZ string)</label>"
         "<input type='text' name='tz' maxlength='63' value='" + htmlEscape(tz) + "'>"
         "<div class='hint'>Default is US Eastern with DST: EST5EDT,M3.2.0,M11.1.0</div>";

    h += String("<label class='chk'><input type='checkbox' name='demo' ") +
         (cur.demoMode ? "checked" : "") +
         "> Demo mode (offline, fast mock thoughts, no Groq calls)</label>";
    h += String("<label class='chk'><input type='checkbox' name='invert' ") +
         (cur.invertDisplay ? "checked" : "") +
         "> Invert display colours</label>";

    h += "<button type='submit'>Save &amp; restart</button></form></body></html>";
    return h;
}

static void handleRoot() {
    // The form is generated with the last-saved settings from NVS, held in a
    // static copy set in portalRun.
    extern Settings* portalCurrentSettings;
    Settings cur = portalCurrentSettings ? *portalCurrentSettings : Settings();
    server.send(200, "text/html", pageForm(cur));
}

static void handleSave() {
    Settings s;
    s.wifiSsid = server.arg("ssid");
    s.wifiPass = server.arg("pass");
    s.groqKey = server.arg("key");
    s.wakeTime = server.arg("wake");
    s.sleepTime = server.arg("sleep");
    s.tz = server.arg("tz");
    s.dailyBudget = (uint16_t)constrain(server.arg("budget").toInt(), 1, MAX_BUDGET);
    s.demoMode = server.hasArg("demo");
    s.invertDisplay = server.hasArg("invert");

    s.wifiSsid.trim();
    s.groqKey.trim();
    s.tz.trim();
    if (parseHHMM(s.wakeTime, -1) < 0) s.wakeTime = DEF_WAKE;
    if (parseHHMM(s.sleepTime, -1) < 0) s.sleepTime = DEF_SLEEP;
    if (s.tz.length() == 0) s.tz = DEF_TZ;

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

    String h = F("<!DOCTYPE html><html><head><meta charset='utf-8'>"
                 "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                 "<style>body{font-family:sans-serif;background:#0b0d10;color:#d9e2e8;"
                 "padding:24px;}h2{color:#58d6d6;}</style></head><body>"
                 "<h2>Saved</h2><p>Restarting. You can rejoin your normal WiFi now.</p>"
                 "</body></html>");
    server.send(200, "text/html", h);
    delay(900);
    ESP.restart();
}

static void handleNotFound() {
    server.sendHeader("Location", String("http://") + PORTAL_IP + "/", true);
    server.send(302, "text/plain", "");
}

Settings* portalCurrentSettings = nullptr;

void portalRun(const Settings& current) {
    Settings copy = current;
    portalCurrentSettings = &copy;

    WiFi.disconnect(true);
    WiFi.mode(WIFI_AP);
    WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1),
                      IPAddress(255, 255, 255, 0));
    WiFi.softAP(AP_SSID);

    displayBacklight(220);
    displayLedOff();
    displayShowSetup(String(AP_SSID), String(PORTAL_IP));

    dns.start(53, "*", WiFi.softAPIP());
    server.on("/", HTTP_GET, handleRoot);
    server.on("/save", HTTP_POST, handleSave);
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
        delay(2);
    }
}
