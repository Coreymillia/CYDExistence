#include "trivia.h"
#include "groq_client.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>

static const char* CATEGORY_NAMES[TRIVIA_CATEGORY_COUNT] = {
    "SCIENCE", "HISTORY", "GEOGRAPHY", "MATH", "WORDS"
};
static const char* CATEGORY_GUIDES[TRIVIA_CATEGORY_COUNT] = {
    "biology, chemistry, physics, astronomy, earth science",
    "world history, U.S. history, ancient civilizations, famous historical events and figures",
    "countries, capitals, rivers, mountains, oceans, continents, landmarks",
    "simple arithmetic, percentages, fractions, or short word problems with one exact numeric answer",
    "vocabulary, definitions, spelling, grammar, and word meanings"
};

const char* triviaCategoryName(uint8_t idx) {
    return CATEGORY_NAMES[idx < TRIVIA_CATEGORY_COUNT ? idx : 0];
}

static void copyClean(char* dst, size_t cap, const String& src, int maxLen) {
    String s;
    s.reserve(src.length());
    bool lastSpace = true;
    for (unsigned i = 0; i < src.length(); i++) {
        unsigned char uc = (unsigned char)src.charAt(i);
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
        if (c == '`' || c == '#') continue;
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
    if (maxLen > 0 && (int)s.length() > maxLen) s = s.substring(0, maxLen);
    s.trim();
    strncpy(dst, s.c_str(), cap - 1);
    dst[cap - 1] = '\0';
}

void triviaLoad(TriviaState& t) {
    t = TriviaState();
    Preferences p;
    p.begin("trivia", true);
    String raw = p.getString("s", "");
    p.end();
    if (raw.length() == 0) return;
    JsonDocument doc;
    if (deserializeJson(doc, raw)) return;
    t.haveQuestion = doc["hq"] | false;
    t.answered = doc["ansd"] | false;
    t.category = doc["cat"] | (uint8_t)0;
    t.answer = (int8_t)(doc["ans"] | -1);
    t.selected = (int8_t)(doc["sel"] | -1);
    t.asked = doc["asked"] | (uint16_t)0;
    t.correct = doc["cor"] | (uint16_t)0;
    t.streak = doc["stk"] | (uint16_t)0;
    t.bestStreak = doc["bst"] | (uint16_t)0;
    t.lastCategory = doc["last"] | (uint8_t)255;
    t.sessionCategory = doc["scat"] | (uint8_t)0;
    copyClean(t.question, sizeof(t.question),
              String((const char*)(doc["q"] | "")), 120);
    copyClean(t.why, sizeof(t.why), String((const char*)(doc["w"] | "")), 140);
    JsonArray arr = doc["o"].as<JsonArray>();
    int n = 0;
    if (!arr.isNull()) {
        for (JsonVariant v : arr) {
            if (n >= 4) break;
            copyClean(t.opts[n], sizeof(t.opts[n]),
                      String((const char*)(v | "")), 48);
            n++;
        }
    }
    if (t.category >= TRIVIA_CATEGORY_COUNT) t.category = 0;
    if (t.sessionCategory >= TRIVIA_CATEGORY_COUNT)
        t.sessionCategory = t.category;
    if (t.lastCategory >= TRIVIA_CATEGORY_COUNT) t.lastCategory = 255;
    if (t.answer < 0 || t.answer > 3) t.answer = -1;
    if (t.selected < -1 || t.selected > 3) t.selected = -1;
    if (!t.haveQuestion || t.question[0] == '\0' || t.answer < 0) {
        t.haveQuestion = false;
        t.answered = false;
        t.selected = -1;
    }
}

void triviaSave(const TriviaState& t) {
    JsonDocument doc;
    doc["hq"] = t.haveQuestion;
    doc["ansd"] = t.answered;
    doc["cat"] = t.category;
    doc["ans"] = t.answer;
    doc["sel"] = t.selected;
    doc["asked"] = t.asked;
    doc["cor"] = t.correct;
    doc["stk"] = t.streak;
    doc["bst"] = t.bestStreak;
    doc["last"] = t.lastCategory;
    doc["scat"] = t.sessionCategory;
    doc["q"] = t.question;
    doc["w"] = t.why;
    JsonArray arr = doc["o"].to<JsonArray>();
    for (int i = 0; i < 4; i++) arr.add(t.opts[i]);
    String out;
    serializeJson(doc, out);
    Preferences p;
    p.begin("trivia", false);
    size_t n = p.putString("s", out);
    if (n == 0) Serial.println("[trivia] WARN save failed");
    p.end();
}

void triviaReset(TriviaState& t) {
    t = TriviaState();
    triviaSave(t);
}

static String triviaPrompt(const TriviaState& t, uint8_t cat) {
    String p;
    p.reserve(1500);
    p += "You are writing ONE multiple-choice trivia question for a small-screen game.\n";
    p += "Category: ";
    p += CATEGORY_NAMES[cat];
    p += " (";
    p += CATEGORY_GUIDES[cat];
    p += ").\n";
    p += "Rules:\n";
    p += "- Use a well-established, unambiguous fact. For math, make sure there is exactly one exact numeric answer. Write math operators explicitly in ASCII (+ - * / =); never omit an operator or use Unicode symbols like × or ÷.\n";
    p += "- Do not use pop music, TV, movies, celebrities, sports, or current events.\n";
    p += "- Plain ASCII only, no markdown, no emojis.\n";
    p += "- Question: 15 words or fewer (max 65 characters).\n";
    p += "- Provide exactly four options A-D, each max 20 characters, with only one correct.\n";
    p += "- WHY: one short explanation, max 120 characters.\n";
    if (t.haveQuestion && t.question[0]) {
        p += "- Do not repeat this previous question: \"";
        p += String(t.question).substring(0, 100);
        p += "\"\n";
    }
    p += "Output exactly these eight lines, with nothing before or after:\n";
    p += "CATEGORY: ";
    p += CATEGORY_NAMES[cat];
    p += "\nQ: <question>\nA: <option>\nB: <option>\nC: <option>\nD: <option>\nANSWER: <A-D>\nWHY: <explanation>\n";
    return p;
}

TriviaReply triviaGenerate(const Settings& s, TriviaState& t,
                           uint8_t category) {
    TriviaReply out;
    if (s.groqKey.length() == 0) {
        out.error = "Groq key not set";
        return out;
    }
    if (WiFi.status() != WL_CONNECTED) {
        out.error = "No WiFi";
        return out;
    }

    uint8_t cat = category < TRIVIA_CATEGORY_COUNT ? category : 0;
    String prompt = triviaPrompt(t, cat);

    JsonDocument req;
    JsonArray msgs = req["messages"].to<JsonArray>();
    JsonObject m = msgs.add<JsonObject>();
    m["role"] = "user";
    m["content"] = prompt;
    req["temperature"] = 0.4;

    GroqReply gr = groqComplete(s, req, prompt.length(),
                                TRIVIA_MAX_COMPLETION_TOKENS);
    out.httpCode = gr.httpCode;
    if (!gr.ok) {
        out.error = gr.error.length() ? gr.error : String("Groq request failed");
        return out;
    }
    String content = gr.content;
    if (content.length() == 0) {
        Serial.printf("[groq] trivia empty content: finish=%s maxOut=%d "
                      "promptTok=%lu completionTok=%lu model=%s\n",
                      gr.finishReason.length() ? gr.finishReason.c_str() : "?",
                      gr.maxCompletion, (unsigned long)gr.promptTokens,
                      (unsigned long)gr.completionTokens,
                      gr.modelName.c_str());
        out.error = "Groq response had no text";
        return out;
    }

    String q, opts[4], why;
    int ans = -1;
    int pos = 0;
    while (pos < (int)content.length()) {
        int nl = content.indexOf('\n', pos);
        String line = nl < 0 ? content.substring(pos)
                             : content.substring(pos, nl);
        line.trim();
        while (line.startsWith("*") || line.startsWith("#") ||
               line.startsWith("-") || line.startsWith("`"))
            line = line.substring(1), line.trim();
        String up = line;
        up.toUpperCase();
        auto val = [&](const char* marker) {
            String v = line.substring(strlen(marker));
            v.trim();
            while (v.startsWith("*") || v.startsWith("`") || v.startsWith("#"))
                v = v.substring(1), v.trim();
            while (v.endsWith("*") || v.endsWith("`"))
                v = v.substring(0, v.length() - 1), v.trim();
            return v;
        };
        if (up.startsWith("Q:")) {
            q = val("Q:");
        } else if (up.startsWith("A:")) {
            opts[0] = val("A:");
        } else if (up.startsWith("B:")) {
            opts[1] = val("B:");
        } else if (up.startsWith("C:")) {
            opts[2] = val("C:");
        } else if (up.startsWith("D:")) {
            opts[3] = val("D:");
        } else if (up.startsWith("ANSWER:")) {
            String a = val("ANSWER:");
            a.toUpperCase();
            if (a.length() > 0 && a.charAt(0) >= 'A' && a.charAt(0) <= 'D')
                ans = a.charAt(0) - 'A';
        } else if (up.startsWith("WHY:")) {
            why = val("WHY:");
        }
        if (nl < 0) break;
        pos = nl + 1;
    }

    char qc[121], oc[4][49], wc[141];
    copyClean(qc, sizeof(qc), q, 110);
    for (int i = 0; i < 4; i++)
        copyClean(oc[i], sizeof(oc[i]), opts[i], 22);
    copyClean(wc, sizeof(wc), why, 140);
    bool valid = qc[0] && oc[0][0] && oc[1][0] && oc[2][0] && oc[3][0] &&
                 ans >= 0 && ans <= 3;
    if (!valid) {
        Serial.println("[trivia] malformed question response");
        out.error = "Trivia format error";
        return out;
    }

    t.haveQuestion = true;
    t.answered = false;
    t.selected = -1;
    t.category = cat;
    t.answer = (int8_t)ans;
    t.lastCategory = cat;
    t.sessionCategory = cat;
    strncpy(t.question, qc, sizeof(t.question) - 1);
    t.question[sizeof(t.question) - 1] = '\0';
    for (int i = 0; i < 4; i++) {
        strncpy(t.opts[i], oc[i], sizeof(t.opts[i]) - 1);
        t.opts[i][sizeof(t.opts[i]) - 1] = '\0';
    }
    strncpy(t.why, wc, sizeof(t.why) - 1);
    t.why[sizeof(t.why) - 1] = '\0';
    out.ok = true;
    return out;
}
