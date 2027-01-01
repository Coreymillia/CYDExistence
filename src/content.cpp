// Free external content sources for the rewriter modes:
//   WIKI   - en.wikipedia.org random page summary (no API key)
//   JOKES  - icanhazdadjoke.com random dad joke
//   QUOTES - zenquotes.io random quote + optional Wikipedia author context
// All fetches are free HTTPS requests (no Groq quota); Groq is used only to
// rewrite/comment on the fetched item in Mote's voice.

#include "content.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

static const char* SOURCE_NAMES[CONTENT_SOURCE_COUNT] = {
    "CHATBOT", "WIKI", "JOKES", "QUOTES", "MIX", "NWS"
};

const char* contentSourceName(uint8_t idx) {
    return SOURCE_NAMES[idx < CONTENT_SOURCE_COUNT ? idx : 0];
}

uint8_t contentSourceCount() { return CONTENT_SOURCE_COUNT; }

uint8_t contentResolveSource(uint8_t configured, uint16_t dailyBudget,
                             uint8_t nwsPerDay, uint8_t mixMask) {
    if (configured != CONTENT_MIX) return configured;

    // Spread the configured NWS turns evenly across the daily MIX budget.
    // E.g. budget=100, NWS/day=2 -> NWS around cycle 25 and 75.
    static uint16_t nwsAccum = 0;
    static uint16_t lastBudget = 0;
    static uint8_t lastNws = 255;
    if (dailyBudget < 1) dailyBudget = 1;
    if (dailyBudget != lastBudget || nwsPerDay != lastNws) {
        lastBudget = dailyBudget;
        lastNws = nwsPerDay;
        nwsAccum = nwsPerDay ? (uint16_t)(dailyBudget / 2) : 0;
    }
    if (nwsPerDay > 0) {
        nwsAccum += nwsPerDay;
        if (nwsAccum >= dailyBudget) {
            nwsAccum -= dailyBudget;
            return CONTENT_NWS;
        }
    }

    // The other turns rotate through a shuffled deck containing only the
    // enabled kinds (CHATBOT/WIKI/JOKES/QUOTES), no repeat until all appear.
    static uint8_t deck[4];
    static uint8_t pos = 4;
    static uint8_t lastPick = 255;
    static uint8_t lastMask = 0xFF;
    uint8_t enabled[4];
    uint8_t enabledCount = 0;
    for (uint8_t kind = 0; kind < 4; kind++) {
        if (mixMask & (1u << kind)) enabled[enabledCount++] = kind;
    }
    if (enabledCount == 0) {
        enabled[enabledCount++] = CONTENT_CHATBOT;  // safe fallback
    }
    if (mixMask != lastMask) {
        lastMask = mixMask;
        pos = 4;
        lastPick = 255;
    }
    if (pos >= enabledCount) {
        for (uint8_t i = 0; i < enabledCount; i++) deck[i] = enabled[i];
        for (int i = (int)enabledCount - 1; i > 0; i--) {
            int j = (int)(esp_random() % (uint32_t)(i + 1));
            uint8_t t = deck[i];
            deck[i] = deck[j];
            deck[j] = t;
        }
        if (enabledCount > 1 && deck[0] == lastPick) {
            uint8_t t = deck[0];
            deck[0] = deck[1];
            deck[1] = t;
        }
        pos = 0;
    }
    uint8_t pick = deck[pos++];
    lastPick = pick;
    return pick;
}

static String cleanText(const String& raw, int maxLen) {
    String s;
    s.reserve(raw.length());
    bool lastSpace = true;
    for (unsigned i = 0; i < raw.length(); i++) {
        unsigned char uc = (unsigned char)raw.charAt(i);
        if (uc >= 127) continue;
        if (uc == '\n' || uc == '\r' || uc == '\t' || uc == ' ') {
            if (!lastSpace) {
                s += ' ';
                lastSpace = true;
            }
            continue;
        }
        if (uc < 32) continue;
        char c = (char)uc;
        if (c == '*' || c == '`' || c == '#' || c == '_') continue;
        s += c;
        lastSpace = false;
    }
    s.trim();
    if (maxLen > 0 && (int)s.length() > maxLen) {
        int cut = -1;
        for (int i = maxLen - 1; i > maxLen / 2; i--) {
            char c = s.charAt(i);
            if (c == '.' || c == '!' || c == '?') {
                cut = i + 1;
                break;
            }
        }
        if (cut < 0) {
            for (int i = maxLen; i > maxLen / 2; i--) {
                if (s.charAt(i) == ' ') {
                    cut = i;
                    break;
                }
            }
        }
        if (cut < 0) cut = maxLen;
        s = s.substring(0, cut);
        s.trim();
    }
    return s;
}

static String urlEncode(const String& in) {
    static const char* hex = "0123456789ABCDEF";
    String out;
    out.reserve(in.length() + 8);
    for (unsigned i = 0; i < in.length(); i++) {
        unsigned char c = (unsigned char)in.charAt(i);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
            c == '~') {
            out += (char)c;
        } else if (c == ' ') {
            out += "%20";
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

static bool httpGetJson(const String& url, bool followRedirects,
                        String& payload, int& code, String& error) {
    code = 0;
    error = "";
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(10000);
    HTTPClient http;
    http.setTimeout(12000);
    http.setReuse(false);
    if (followRedirects)
        http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    if (!http.begin(client, url)) {
        error = "HTTP begin failed";
        return false;
    }
    http.addHeader("User-Agent",
                   "CYD-Existence/1.0 (github.com/Coreymillia/CYDExistence)");
    http.addHeader("Accept", "application/json");
    code = http.GET();
    if (code <= 0) {
        error = "HTTP request failed: " + String(code);
        http.end();
        return false;
    }
    if (code != 200) {
        error = "HTTP " + String(code);
        http.end();
        return false;
    }
    payload = http.getString();
    http.end();
    return payload.length() > 0;
}

static bool fetchWikiSummary(const String& url, bool followRedirects,
                             ContentItem& item, String& error) {
    String payload;
    int code = 0;
    if (!httpGetJson(url, followRedirects, payload, code, error)) return false;

    JsonDocument filter;
    filter["title"] = true;
    filter["description"] = true;
    filter["extract"] = true;
    filter["content_urls"]["desktop"]["page"] = true;
    JsonDocument doc;
    DeserializationError je =
        deserializeJson(doc, payload, DeserializationOption::Filter(filter));
    if (je) {
        error = "JSON: " + String(je.c_str());
        return false;
    }
    item.kind = CONTENT_WIKI;
    item.title = cleanText(String((const char*)(doc["title"] | "")), 90);
    item.text = cleanText(String((const char*)(doc["extract"] | "")), 560);
    item.author = cleanText(
        String((const char*)(doc["description"] | "")), 120);
    item.url = cleanText(
        String((const char*)(doc["content_urls"]["desktop"]["page"] | "")),
        160);
    if (item.title.length() == 0 || item.text.length() == 0) {
        error = "article summary empty";
        return false;
    }
    return true;
}

static bool fetchWiki(ContentItem& item, String& error) {
    // /page/random/summary responds 303 to the article's summary URL;
    // HTTPClient follows 303 GET redirects when enabled.
    bool ok = fetchWikiSummary(
        "https://en.wikipedia.org/api/rest_v1/page/random/summary", true,
        item, error);
    if (!ok) return false;
    return true;
}

static bool fetchJoke(ContentItem& item, String& error) {
    String payload;
    int code = 0;
    if (!httpGetJson("https://icanhazdadjoke.com/", false, payload, code,
                     error))
        return false;
    JsonDocument doc;
    DeserializationError je = deserializeJson(doc, payload);
    if (je) {
        error = "JSON: " + String(je.c_str());
        return false;
    }
    String joke =
        cleanText(String((const char*)(doc["joke"] | "")), 320);
    if (joke.length() == 0) {
        error = "joke empty";
        return false;
    }
    item.kind = CONTENT_JOKES;
    item.title = "Dad joke";
    item.text = joke;
    item.author = "icanhazdadjoke.com";
    return true;
}

static void fetchAuthorInfo(const String& author, ContentItem& item) {
    item.authorInfo = "";
    if (author.length() == 0) return;
    String lower = author;
    lower.toLowerCase();
    if (lower == "unknown" || lower == "anonymous" || lower == "unknown author")
        return;
    String url = "https://en.wikipedia.org/api/rest_v1/page/summary/" +
                 urlEncode(author);
    String payload;
    int code = 0;
    String err;
    if (!httpGetJson(url, true, payload, code, err)) return;
    JsonDocument filter;
    filter["description"] = true;
    filter["extract"] = true;
    JsonDocument doc;
    if (deserializeJson(doc, payload,
                        DeserializationOption::Filter(filter)))
        return;
    String info;
    const char* desc = doc["description"] | "";
    const char* ext = doc["extract"] | "";
    if (desc && desc[0]) {
        info = cleanText(String(desc), 100);
        info += ". ";
    }
    if (ext && ext[0]) info += cleanText(String(ext), 260);
    item.authorInfo = cleanText(info, 280);
}

static bool fetchQuote(ContentItem& item, String& error) {
    String payload;
    int code = 0;
    if (!httpGetJson("https://zenquotes.io/api/random", false, payload, code,
                     error))
        return false;
    JsonDocument doc;
    DeserializationError je = deserializeJson(doc, payload);
    if (je) {
        error = "JSON: " + String(je.c_str());
        return false;
    }
    JsonArray arr = doc.as<JsonArray>();
    if (arr.isNull() || arr.size() == 0) {
        error = "quote list empty";
        return false;
    }
    JsonObject obj = arr[0];
    String q = cleanText(String((const char*)(obj["q"] | "")), 340);
    String a = cleanText(String((const char*)(obj["a"] | "")), 60);
    if (q.length() == 0) {
        error = "quote empty";
        return false;
    }
    if (a.length() == 0) a = "Unknown";
    item.kind = CONTENT_QUOTES;
    item.title = "Quote";
    item.text = q;
    item.author = a;
    fetchAuthorInfo(a, item);
    return true;
}

bool contentFetch(uint8_t source, ContentItem& item, String& error) {
    item = ContentItem();
    error = "";
    if (WiFi.status() != WL_CONNECTED) {
        error = "WiFi not connected";
        return false;
    }
    switch (source) {
        case CONTENT_WIKI: return fetchWiki(item, error);
        case CONTENT_JOKES: return fetchJoke(item, error);
        case CONTENT_QUOTES: return fetchQuote(item, error);
        default:
            error = "not a fetchable source";
            return false;
    }
}

String contentWeatherPromptBlock(const String& period, const String& shortF,
                                 const String& temp, const String& wind,
                                 const String& nextName,
                                 const String& nextShort,
                                 const String& nextTemp, bool hasAlerts,
                                 const String& alertSummary) {
    String s;
    s.reserve(420);
    s += "The current local NWS forecast has surfaced:\n";
    s += "Period: ";
    s += cleanText(period, 60);
    s += "\nConditions: ";
    s += cleanText(shortF, 80);
    if (temp.length()) {
        s += "\nTemperature: ";
        s += cleanText(temp, 20);
    }
    if (wind.length()) {
        s += "\nWind: ";
        s += cleanText(wind, 40);
    }
    if (nextName.length()) {
        s += "\nNext period: ";
        s += cleanText(nextName, 40);
        s += ", ";
        s += cleanText(nextShort, 80);
        if (nextTemp.length()) {
            s += ", ";
            s += cleanText(nextTemp, 20);
        }
    }
    if (hasAlerts && alertSummary.length()) {
        s += "\nActive weather alerts nearby: ";
        s += cleanText(alertSummary, 190);
    } else {
        s += "\nActive weather alerts nearby: none.";
    }
    s += "\n";
    return s;
}

String contentPromptBlock(const ContentItem& item) {
    String s;
    s.reserve(800);
    if (item.kind == CONTENT_WIKI) {
        s += "A random Wikipedia article has surfaced:\n";
        s += "Title: ";
        s += item.title;
        s += "\n";
        if (item.author.length() > 0) {
            s += "Description: ";
            s += item.author;
            s += "\n";
        }
        s += "Extract: ";
        s += item.text;
        s += "\n";
    } else if (item.kind == CONTENT_JOKES) {
        s += "A random dad joke has surfaced:\n";
        s += "Joke: ";
        s += item.text;
        s += "\n";
    } else if (item.kind == CONTENT_QUOTES) {
        s += "A random quotation has surfaced:\n";
        s += "Quote: ";
        s += item.text;
        s += "\n";
        s += "Author: ";
        s += item.author;
        s += "\n";
        if (item.authorInfo.length() > 0) {
            s += "About the author: ";
            s += item.authorInfo;
            s += "\n";
        }
    }
    return s;
}
