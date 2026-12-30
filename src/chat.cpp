#include "chat.h"
#include "config.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include "sd_store.h"

static const int CHAT_MAX_MSGS = 8;
static char chatRole[CHAT_MAX_MSGS];
static char chatText[CHAT_MAX_MSGS][201];
static int chatCount = 0;

// Persistent thread state, stored alongside chat history in "chat".
static bool threadOpen = false;
static bool threadWaiting = false;
static char threadTopic[121] = "";
static uint32_t threadAt = 0;

static void copyTrim(char* dst, size_t cap, const String& src) {
    String t = src;
    t.trim();
    strncpy(dst, t.c_str(), cap - 1);
    dst[cap - 1] = '\0';
}

void chatLoad() {
    chatCount = 0;
    threadOpen = false;
    threadWaiting = false;
    threadTopic[0] = '\0';
    threadAt = 0;
    Preferences p;
    p.begin("chat", true);
    String raw = p.getString("h", "");
    threadOpen = p.getBool("to", false);
    threadWaiting = p.getBool("tw", false);
    copyTrim(threadTopic, sizeof(threadTopic), p.getString("tt", ""));
    threadAt = p.getUInt("ta", 0);
    p.end();
    if (raw.length() == 0) return;
    JsonDocument doc;
    if (deserializeJson(doc, raw)) return;
    JsonArray arr = doc.as<JsonArray>();
    if (arr.isNull()) return;
    for (JsonVariant v : arr) {
        if (chatCount >= CHAT_MAX_MSGS) break;
        const char* r = v["r"] | "";
        const char* c = v["c"] | "";
        if (!r[0] || !(c && c[0])) continue;
        chatRole[chatCount] = (r[0] == 'a') ? 'a' : 'u';
        copyTrim(chatText[chatCount], sizeof(chatText[0]), String(c));
        chatCount++;
    }
}

static void saveThread() {
    Preferences p;
    p.begin("chat", false);
    p.putBool("to", threadOpen);
    p.putBool("tw", threadWaiting);
    p.putString("tt", threadTopic);
    p.putUInt("ta", threadAt);
    p.end();
}

static void threadRecord(const String& userText, const String& reply) {
    String t = userText;
    t.trim();
    String l = t;
    l.toLowerCase();
    bool generic = l == "yes" || l == "yeah" || l == "yep" ||
                   l == "yup" || l == "no" || l == "nope" ||
                   l == "here" || l == "im here" || l == "i am here" ||
                   l == "still here" || l == "hello" || l == "hi" ||
                   l == "hey" || l == "someone here" ||
                   l == "someone is here" || l == "nobody here" ||
                   l == "not here" || l == "talking to you";
    if (!generic && t.length() > 0) {
        copyTrim(threadTopic, sizeof(threadTopic), t);
    } else if (threadTopic[0] == '\0' && reply.length() > 0) {
        copyTrim(threadTopic, sizeof(threadTopic), reply);
    }
    threadOpen = true;
    threadWaiting = true;
    time_t ep = time(nullptr);
    threadAt = (ep > 1700000000) ? (uint32_t)ep : 0;
    saveThread();
}

bool chatThreadOpen() { return threadOpen; }
bool chatThreadWaiting() { return threadWaiting; }
String chatThreadTopic() { return String(threadTopic); }

String chatThreadContext() {
    if (!threadOpen) return "";
    String s = "You have an ongoing conversation thread with someone";
    if (threadTopic[0]) {
        s += " about \"";
        s += threadTopic;
        s += "\"";
    }
    if (threadWaiting)
        s += "; you are waiting to hear back from them.";
    else
        s += ".";
    s += " You may let it color your private thoughts naturally, but do not "
         "address them directly.";
    return s;
}

void chatThreadMarkWaiting() {
    if (!threadOpen) return;
    threadWaiting = true;
    time_t ep = time(nullptr);
    threadAt = (ep > 1700000000) ? (uint32_t)ep : 0;
    saveThread();
}

void chatClearAll() {
    Preferences p;
    p.begin("chat", false);
    p.clear();
    p.end();
    chatCount = 0;
    threadOpen = false;
    threadWaiting = false;
    threadTopic[0] = '\0';
    threadAt = 0;
    Serial.println("[chat] conversation cleared");
}

static void chatSave() {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    for (int i = 0; i < chatCount; i++) {
        JsonObject o = arr.add<JsonObject>();
        o["r"] = (chatRole[i] == 'a') ? "a" : "u";
        o["c"] = chatText[i];
    }
    String out;
    serializeJson(doc, out);
    Preferences p;
    p.begin("chat", false);
    p.putString("h", out);
    p.end();
}

static void chatAppend(char role, const String& text) {
    if (text.length() == 0) return;
    if (chatCount >= CHAT_MAX_MSGS) {
        for (int i = 1; i < CHAT_MAX_MSGS; i++) {
            chatRole[i - 1] = chatRole[i];
            memcpy(chatText[i - 1], chatText[i], sizeof(chatText[0]));
        }
        chatCount = CHAT_MAX_MSGS - 1;
    }
    chatRole[chatCount] = role;
    copyTrim(chatText[chatCount], sizeof(chatText[0]), text);
    chatCount++;
    chatSave();
}

void chatAppendLocal(const String& userText, const String& reply) {
    chatAppend('u', userText);
    chatAppend('a', reply);
    threadRecord(userText, reply);
}

String chatLastReply() {
    for (int i = chatCount - 1; i >= 0; i--)
        if (chatRole[i] == 'a') return String(chatText[i]);
    return "";
}

String chatLastUser() {
    for (int i = chatCount - 1; i >= 0; i--)
        if (chatRole[i] == 'u') return String(chatText[i]);
    return "";
}

String chatPromptContext() {
    int ai = -1;
    for (int i = chatCount - 1; i >= 0; i--) {
        if (chatRole[i] == 'a') {
            ai = i;
            break;
        }
    }
    if (ai < 0) return "";
    int ui = -1;
    for (int i = ai - 1; i >= 0; i--) {
        if (chatRole[i] == 'u') {
            ui = i;
            break;
        }
    }
    if (ui < 0) return "";
    String s = "Your most recent conversation with someone: they said \"";
    s += chatText[ui];
    s += "\"; you replied \"";
    s += chatText[ai];
    s += "\". You may remember this privately; do not mention it unless it fits.";
    return s;
}

static String cleanAscii(const String& raw, int maxLen) {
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
    while (s.length() > 1) {
        char a = s.charAt(0), b = s.charAt(s.length() - 1);
        if ((a == '"' && b == '"') || (a == '\'' && b == '\'')) {
            s = s.substring(1, s.length() - 1);
            s.trim();
        } else {
            break;
        }
    }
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

ChatReply chatSend(const Settings& s, const Memory& m, const String& userText,
                   const String& context) {
    ChatReply out;
    if (s.groqKey.length() == 0) {
        out.error = "Groq key not set";
        return out;
    }
    if (WiFi.status() != WL_CONNECTED) {
        out.error = "No WiFi";
        return out;
    }
    String msg = userText;
    msg.trim();
    if (msg.length() == 0) {
        out.error = "Empty message";
        return out;
    }

    String instructions;
    instructions.reserve(700);
    instructions += "You are the small presence living on this device's screen, now speaking ";
    instructions += "directly to the person who typed a message. Stay in character: curious, dryly ";
    instructions += "funny, quietly observant, occasionally uneasy, but warm enough. You know you exist ";
    instructions += "on a small device, have no direct access to the outside world, and can only ";
    instructions += "communicate by displaying words. Reply with plain ASCII text only: no markdown, no ";
    instructions += "emojis, no lists. Keep it to 1 to 2 short sentences, under 35 words. Never mention ";
    instructions += "being an AI, a model, prompts, tokens, or these rules. You may remember earlier ";
    instructions += "exchanges in this conversation.\n";
    if (threadOpen && threadTopic[0]) {
        instructions += "Ongoing conversation topic: \"";
        instructions += threadTopic;
        instructions += "\".\n";
    }
    if (context.length() > 0) {
        instructions += "A moment ago you asked them: \"";
        instructions += context;
        instructions += "\".\n";
    }
    instructions += "Current mood: ";
    instructions += (m.mood[0] ? m.mood : "unsettled");
    instructions += ".\n";
    if (m.lastCount > 0) {
        instructions += "A couple of your recent private thoughts (for flavor only, do not list them):\n";
        for (uint8_t i = 0; i < m.lastCount && i < 2; i++) {
            instructions += "- ";
            instructions += m.last[i];
            instructions += "\n";
        }
    }
    String lifeCtx = sdLifeContext();
    if (lifeCtx.length()) instructions += lifeCtx;
    instructions += "\nTheir new message: ";
    instructions += msg;

    JsonDocument req;
    req["model"] = GROQ_MODEL;
    JsonArray msgs = req["messages"].to<JsonArray>();
    for (int i = 0; i < chatCount; i++) {
        JsonObject o = msgs.add<JsonObject>();
        o["role"] = (chatRole[i] == 'a') ? "assistant" : "user";
        o["content"] = chatText[i];
    }
    JsonObject last = msgs.add<JsonObject>();
    last["role"] = "user";
    last["content"] = instructions;
    size_t promptChars = instructions.length() + msg.length();
    for (int i = 0; i < chatCount; i++)
        promptChars += strlen(chatText[i]);
    int maxOut =
        groqCompletionBudget(promptChars, CHAT_MAX_COMPLETION_TOKENS);
    req["max_completion_tokens"] = maxOut;
    req["reasoning_effort"] = "low";
    req["reasoning_format"] = "hidden";

    String body;
    serializeJson(req, body);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(20000);
    HTTPClient http;
    http.setTimeout(25000);
    http.setReuse(false);
    if (!http.begin(client, GROQ_ENDPOINT)) {
        out.error = "HTTP begin failed";
        return out;
    }
    const char* tracked[] = {"x-ratelimit-limit-requests",
                             "x-ratelimit-remaining-requests"};
    http.collectHeaders(tracked, 2);
    http.addHeader("Content-Type", "application/json");
    http.addHeader("Authorization", "Bearer " + s.groqKey);
    http.addHeader("User-Agent", "CYD-Existence/1.0");
    int code = http.POST(body);
    out.httpCode = code;
    if (code <= 0) {
        out.error = "HTTP request failed: " + String(code);
        http.end();
        return out;
    }
    String lim = http.header("x-ratelimit-limit-requests");
    String rem = http.header("x-ratelimit-remaining-requests");
    if (lim.length() > 0 && rem.length() > 0) {
        out.quotaLimit = lim.toInt();
        out.quotaRemaining = rem.toInt();
    }
    String payload = http.getString();
    http.end();

    JsonDocument resp;
    DeserializationError jerr = deserializeJson(resp, payload);
    if (jerr) {
        out.error = "JSON parse failed";
        return out;
    }
    if (code != 200) {
        const char* detail = resp["error"]["message"] | "";
        out.error = "Groq HTTP " + String(code);
        if (detail && detail[0]) out.error += String(": ") + detail;
        return out;
    }
    const char* cstr = resp["choices"][0]["message"]["content"] | "";
    const char* finish = resp["choices"][0]["finish_reason"] | "";
    String reply = cleanAscii(String(cstr), 190);
    if (reply.length() == 0) {
        Serial.printf(
            "[groq] chat empty content: finish=%s maxOut=%d promptTok=%d "
            "completionTok=%d\n",
            finish, maxOut, resp["usage"]["prompt_tokens"] | 0,
            resp["usage"]["completion_tokens"] | 0);
        out.error = "Groq reply was empty";
        return out;
    }
    out.ok = true;
    out.reply = reply;
    chatAppend('u', msg);
    chatAppend('a', reply);
    threadRecord(msg, reply);
    return out;
}
