#include "weather.h"
#include "config.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <string.h>

WeatherResult weatherFetch(const Settings& s) {
    WeatherResult r;
    if (!s.hasGps()) {
        r.error = "no GPS coordinates";
        return r;
    }
    if (WiFi.status() != WL_CONNECTED) {
        r.error = "WiFi not connected";
        return r;
    }
    float lat, lon;
    if (!parseCoord(s.latitude, -90.0f, 90.0f, lat) ||
        !parseCoord(s.longitude, -180.0f, 180.0f, lon)) {
        r.error = "invalid GPS coordinates";
        return r;
    }

    String url = String(NWS_ENDPOINT) + String(lat, 4) + "," + String(lon, 4);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(15000);

    HTTPClient http;
    http.setTimeout(18000);
    http.setReuse(false);
    if (!http.begin(client, url)) {
        r.error = "HTTP begin failed";
        return r;
    }
    http.addHeader("User-Agent",
                   "CYD-Existence/1.0 (github.com/Coreymillia/CYDExistence)");
    http.addHeader("Accept", "application/geo+json");

    int code = http.GET();
    r.httpCode = code;
    if (code <= 0) {
        r.error = "HTTP request failed: " + String(code);
        http.end();
        return r;
    }
    String payload = http.getString();
    http.end();

    if (code != 200) {
        r.error = "NWS HTTP " + String(code);
        return r;
    }

    // Filter to just the fields we need; active alerts include geometry and
    // long descriptions that would be too big to parse fully on the ESP32.
    JsonDocument filter;
    filter["features"][0]["properties"]["event"] = true;
    filter["features"][0]["properties"]["severity"] = true;
    filter["features"][0]["properties"]["areaDesc"] = true;

    JsonDocument doc;
    DeserializationError err =
        deserializeJson(doc, payload, DeserializationOption::Filter(filter));
    if (err) {
        r.error = String("NWS JSON: ") + err.c_str();
        return r;
    }

    JsonArray features = doc["features"].as<JsonArray>();
    int count = 0;
    String sum;
    if (!features.isNull()) {
        for (JsonVariant v : features) {
            JsonObject p = v["properties"].as<JsonObject>();
            const char* event = p["event"] | "";
            const char* sev = p["severity"] | "";
            const char* area = p["areaDesc"] | "";
            if (!event || !event[0]) continue;

            if (sum.length() > 0) sum += "; ";
            sum += event;
            if (sev && sev[0] && strcasecmp(sev, "Unknown") != 0) {
                sum += " (";
                sum += sev;
                sum += ")";
            }
            if (area && area[0]) {
                String a(area);
                int comma = a.indexOf(',');
                if (comma > 0 && comma < 60) a = a.substring(0, comma);
                if (a.length() > 45) a = a.substring(0, 45);
                sum += " near ";
                sum += a;
            }
            count++;
            if (count >= 2) break;
            if (sum.length() > 150) break;
        }
    }
    if (sum.length() > 180) sum = sum.substring(0, 177) + "...";

    r.ok = true;
    r.hasAlerts = count > 0;
    r.summary = sum;
    return r;
}
