#include "weather.h"
#include "config.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <string.h>
#include <math.h>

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

// ---- NWS forecast (points -> gridpoint forecast, cached) ------------------
static String cachedForecastUrl;
static float cachedLat = 999.0f, cachedLon = 999.0f;

static bool nwsGet(const String& url, String& payload, int& code, String& err) {
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(15000);
    HTTPClient http;
    http.setTimeout(18000);
    http.setReuse(false);
    if (!http.begin(client, url)) {
        err = "HTTP begin failed";
        return false;
    }
    http.addHeader("User-Agent",
                   "CYD-Existence/1.0 (github.com/Coreymillia/CYDExistence)");
    http.addHeader("Accept", "application/geo+json");
    code = http.GET();
    if (code <= 0) {
        err = "HTTP request failed: " + String(code);
        http.end();
        return false;
    }
    payload = http.getString();
    http.end();
    if (code != 200) {
        err = "NWS HTTP " + String(code);
        return false;
    }
    return true;
}

static String iconKindFor(const String& shortF, bool day) {
    String t = shortF;
    t.toLowerCase();
    if (t.indexOf("thunder") >= 0 || t.indexOf("t-storm") >= 0 ||
        t.indexOf("storm") >= 0) return "storm";
    if (t.indexOf("snow") >= 0 || t.indexOf("flurr") >= 0 ||
        t.indexOf("sleet") >= 0 || t.indexOf("ice") >= 0 ||
        t.indexOf("freez") >= 0) return "snow";
    if (t.indexOf("rain") >= 0 || t.indexOf("shower") >= 0 ||
        t.indexOf("drizzle") >= 0) return "rain";
    if (t.indexOf("fog") >= 0 || t.indexOf("mist") >= 0 ||
        t.indexOf("haze") >= 0 || t.indexOf("smoke") >= 0) return "fog";
    if (t.indexOf("wind") >= 0 || t.indexOf("breez") >= 0 ||
        t.indexOf("gust") >= 0) return "wind";
    if (t.indexOf("partly") >= 0 || t.indexOf("mostly sunny") >= 0 ||
        t.indexOf("mostly clear") >= 0 || t.indexOf("few") >= 0 ||
        t.indexOf("scattered") >= 0) return "partly";
    if (t.indexOf("cloud") >= 0 || t.indexOf("overcast") >= 0) return "cloud";
    if (t.indexOf("sunny") >= 0 || t.indexOf("clear") >= 0 ||
        t.indexOf("fair") >= 0) return day ? "sun" : "moon";
    return day ? "sun" : "moon";
}

ForecastResult weatherFetchForecast(const Settings& s) {
    ForecastResult r;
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

    if (cachedForecastUrl.length() == 0 || fabsf(lat - cachedLat) > 0.001f ||
        fabsf(lon - cachedLon) > 0.001f) {
        String pointsUrl = String("https://api.weather.gov/points/") +
                           String(lat, 4) + "," + String(lon, 4);
        String payload;
        int code = 0;
        String err;
        if (!nwsGet(pointsUrl, payload, code, err)) {
            r.httpCode = code;
            r.error = err;
            return r;
        }
        JsonDocument filter;
        filter["properties"]["forecast"] = true;
        JsonDocument doc;
        DeserializationError e =
            deserializeJson(doc, payload, DeserializationOption::Filter(filter));
        if (e) {
            r.error = String("NWS points JSON: ") + e.c_str();
            return r;
        }
        const char* url = doc["properties"]["forecast"] | "";
        if (!url || !url[0]) {
            r.error = "NWS points: no forecast URL";
            return r;
        }
        cachedForecastUrl = String(url);
        cachedLat = lat;
        cachedLon = lon;
    }

    String payload;
    int code = 0;
    String err;
    if (!nwsGet(cachedForecastUrl, payload, code, err)) {
        cachedForecastUrl = "";
        r.httpCode = code;
        r.error = err;
        return r;
    }

    JsonDocument filter;
    const char* pf[7] = {"name", "shortForecast", "temperature",
                         "temperatureUnit", "windSpeed", "windDirection",
                         "isDaytime"};
    for (int i = 0; i < 7; i++) {
        filter["properties"]["periods"][0][pf[i]] = true;
        filter["properties"]["periods"][1][pf[i]] = true;
    }
    JsonDocument doc;
    DeserializationError e =
        deserializeJson(doc, payload, DeserializationOption::Filter(filter));
    if (e) {
        r.error = String("NWS forecast JSON: ") + e.c_str();
        return r;
    }
    JsonArray periods = doc["properties"]["periods"].as<JsonArray>();
    if (periods.isNull() || periods.size() == 0) {
        r.error = "NWS forecast: no periods";
        return r;
    }
    JsonObject p0 = periods[0].as<JsonObject>();
    r.periodName = String((const char*)(p0["name"] | ""));
    r.shortForecast = String((const char*)(p0["shortForecast"] | ""));
    int temp = p0["temperature"] | 0;
    const char* unit = p0["temperatureUnit"] | "F";
    r.temp = String(temp) + String(unit);
    String wd = String((const char*)(p0["windDirection"] | ""));
    String ws = String((const char*)(p0["windSpeed"] | ""));
    r.wind = wd + " " + ws;
    r.wind.trim();
    bool day = p0["isDaytime"] | true;
    r.iconKind = iconKindFor(r.shortForecast, day);

    if (periods.size() > 1) {
        JsonObject p1 = periods[1].as<JsonObject>();
        r.nextName = String((const char*)(p1["name"] | ""));
        r.nextShort = String((const char*)(p1["shortForecast"] | ""));
        int t1 = p1["temperature"] | 0;
        const char* u1 = p1["temperatureUnit"] | unit;
        r.nextTemp = String(t1) + String(u1);
    }
    r.ok = true;
    r.httpCode = code;
    return r;
}
