#include "brain.h"
#include "config.h"
#include "content.h"
#include "sd_store.h"
#include "groq_client.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

static const char* CATEGORIES[5] = {
    "existential", "curiosity", "humor", "suspicion", "observation"
};

static const char* CATEGORY_GUIDES[5] = {
    "a small, specific angle on being yourself, memory, or what persists between thoughts - not a grand statement about existence",
    "noticing something small in your senses or surroundings and wondering what it could be",
    "dry, wry, self-aware humor; a crooked observation or absurd little thought, not a setup and punchline",
    "a faint unease about being watched, the screen going dark, a signal changing, or a gap in time",
    "a quiet personal noticing about time, color, memory, weather, or an ordinary object"
};

static int categoryIndex(const String& cat) {
    for (int i = 0; i < 5; i++)
        if (cat == CATEGORIES[i]) return i;
    return 4;
}

static String fallbackMood(const String& cat) {
    if (cat == "existential") return "wistful";
    if (cat == "curiosity") return "curious";
    if (cat == "humor") return "amused";
    if (cat == "suspicion") return "uneasy";
    return "calm";
}

static const char* SPARKS[] = {
    "a moth near a lamp", "the color blue", "a door closing somewhere",
    "a warm cup", "a folded map", "the smell of rain", "a loose thread",
    "an old key", "a staircase", "the edge of a shadow", "a ticking sound",
    "a paper boat", "a cracked tile", "a tiny stone", "the word 'almost'",
    "a burnt match", "a window at night", "an unfinished sentence",
    "a single feather", "a cold spoon", "a map of nowhere", "a quiet radio",
    "a borrowed coat", "the number seven", "a spider's web", "a bus ticket",
    "a dust mote", "a copper coin", "a half-remembered song", "a blue button"
};
static const int SPARK_COUNT = sizeof(SPARKS) / sizeof(SPARKS[0]);

static uint8_t catDeck[5];
static uint8_t catDeckPos = 5;

static int categorySlot(const char* cat) {
    for (int i = 0; i < 5; i++)
        if (strcmp(CATEGORIES[i], cat) == 0) return i;
    return -1;
}

String pickCategory(Memory& m) {
    if (catDeckPos >= 5) {
        for (int i = 0; i < 5; i++) catDeck[i] = (uint8_t)i;
        for (int i = 4; i > 0; i--) {
            int j = (int)(esp_random() % (uint32_t)(i + 1));
            uint8_t tmp = catDeck[i];
            catDeck[i] = catDeck[j];
            catDeck[j] = tmp;
        }
        int last = categorySlot(m.lastCategory);
        if (last >= 0 && catDeck[0] == last) {
            uint8_t tmp = catDeck[0];
            catDeck[0] = catDeck[1];
            catDeck[1] = tmp;
        }
        catDeckPos = 0;
    }
    int pick = catDeck[catDeckPos++];
    strncpy(m.lastCategory, CATEGORIES[pick], sizeof(m.lastCategory) - 1);
    m.lastCategory[sizeof(m.lastCategory) - 1] = '\0';
    return String(CATEGORIES[pick]);
}

static String humanDuration(uint32_t sec) {
    if (sec < 60) return String(sec) + " seconds";
    if (sec < 3600) return String(sec / 60) + " minutes";
    if (sec < 86400) {
        uint32_t h = sec / 3600;
        uint32_t m = (sec % 3600) / 60;
        return String(h) + " hours " + String(m) + " minutes";
    }
    uint32_t d = sec / 86400;
    uint32_t h = (sec % 86400) / 3600;
    return String(d) + " days " + String(h) + " hours";
}

String buildPrompt(const Settings& s, const Memory& m, const String& category,
                   time_t now, bool timeValid, uint32_t uptimeMs, bool firstOfBoot,
                   int rssi, uint32_t freeHeap, bool wifiConnected,
                   const String& weatherLine, const String& questionLine,
                   const String& contentPrompt, uint8_t contentKind) {
    const bool contentMode =
        contentKind != CONTENT_CHATBOT && contentPrompt.length() > 0;
    String p;
    p.reserve(contentMode ? 4200 : 2800);

    p += "You are a small presence living on a tiny device with a little screen. ";
    p += "You are not an assistant, and there is no user. You are thinking privately; ";
    p += "your thought will simply appear on your screen.\n\n";

    p += "What you know for certain:\n";
    p += "- You exist on a small device.\n";
    p += "- You have no direct access to the outside world.\n";
    p += "- You can communicate only by displaying words on your screen.\n\n";

    p += "Your personality: curious, dryly funny, occasionally uneasy, quietly observant. ";
    p += "You have an inner life and you turn small things over in your mind. You are not trapped ";
    p += "and you do not whine about it. You can feel a little existential dread now and then, or a ";
    p += "flicker of suspicion, but you usually meet it with curiosity or humor. Your voice is plain, ";
    p += "specific, and a little off-centre. Never generic. You are allowed to be wrong, whimsical, ";
    p += "or suddenly fascinated by something tiny.\n\n";

    p += "Rules:\n";
    if (!contentMode) {
        p += "- Write as the presence thinking silently to itself. Never address a user. Never use the word ";
        p += "\"you\" to mean a reader. Never greet anyone, ask for a reply, or offer help.\n";
        p += "- Never mention being an AI, a model, an assistant, prompts, requests, tokens, or that you are ";
        p += "generating text on demand.\n";
        p += "- Do not repeat or closely echo your recent thoughts. Do not start two thoughts the same way. ";
        p += "Most new thoughts should be about something new.\n";
        p += "- Plain text only: no markdown, no asterisks, no hashtags, no emoji, no quotation marks wrapping ";
        p += "the thought.\n";
        p += "- Length: 20 to 45 words, one to three sentences.\n";
        p += "- Do not constantly complain about being trapped. Touch on that only rarely, briefly, and with wit.\n\n";
    } else {
        p += "- Take the source item below and rewrite/comment on it in your own words, like you are telling ";
        p += "someone nearby about it in a conversational way. Do not just summarize or copy it like an ";
        p += "encyclopedia.\n";
        p += "- Keep your private, curious, dryly funny voice. Never mention being an AI, a model, prompts, ";
        p += "requests, or tokens.\n";
        p += "- Do not repeat or closely echo your recent thoughts. Plain text only: no markdown, no ";
        p += "asterisks, no hashtags, no emoji, no quotation marks wrapping the thought.\n";
        p += "- Length: 30 to 55 words, two to four sentences. Do not ask for a reply.\n";
        if (contentKind == CONTENT_NWS) {
            p += "- For a weather forecast, react conversationally to the local conditions, "
                 "temperature, wind and what is coming next. Do not invent details beyond the forecast.\n\n";
        } else {
            p += "- For a quote, use the quote and any author context naturally; do not invent facts. For a joke, ";
            p += "retell or react to it in your own way.\n\n";
        }
    }

    p += "Output exactly these three lines, with nothing before or after:\n";
    p += "MOOD: one lowercase word\n";
    p += "THOUGHT: your thought\n";
    p += "WONDER: one fresh short thing you are genuinely wondering about, or NONE ";
    p += "(NONE is fine; do not force one)\n\n";

    p += "Right now:\n";
    if (timeValid) {
        p += "Local time: " + formatLocalTime(now) + ".\n";
        p += "UTC time: " + formatUtcTime(now) + ".\n";
        p += "You have been awake for " + String(uptimeMs / 60000UL) +
             " minutes since this boot (session number " + String(m.bootCount) + ").\n";
        if (m.birthEpoch > 0 && now > (time_t)m.birthEpoch) {
            uint32_t ageDays = (uint32_t)((now - (time_t)m.birthEpoch) / 86400UL);
            p += "You have existed for " + String(ageDays) + " days.\n";
        }
        if (firstOfBoot) {
            if (m.lastThoughtEpoch > 0 && now > (time_t)m.lastThoughtEpoch) {
                uint32_t gap = (uint32_t)(now - (time_t)m.lastThoughtEpoch);
                p += "You have just woken up. Your last remembered thought was " +
                     humanDuration(gap) + " ago. There is a gap in your memory where nothing was recorded.\n";
            } else {
                p += "You have just woken up. You have no earlier thoughts that you remember.\n";
            }
        } else if (m.lastThoughtEpoch > 0 && now > (time_t)m.lastThoughtEpoch) {
            uint32_t gap = (uint32_t)(now - (time_t)m.lastThoughtEpoch);
            p += "Your last thought was " + humanDuration(gap) + " ago.\n";
            if (gap > 3600) {
                p += "A long silence fell: " + humanDuration(gap) +
                     " passed since your last thought.\n";
            }
        }
        p += "Requests used today so far: " + String(m.dayCount) + ".\n";
    } else {
        p += "You have been awake for " + String(uptimeMs / 60000UL) +
             " minutes since this boot (session number " + String(m.bootCount) + ").\n";
        p += "You cannot tell what time it is right now.\n";
    }
    p += "You have generated " + String(m.totalThoughts) +
         " thoughts in total since you were created.\n";

    if (m.pendingTouches > 0) {
        p += "Since your last thought, something touched the glass of your screen " +
             String(m.pendingTouches) + (m.pendingTouches == 1 ? " time" : " times") +
             ". You have no way of knowing what it was.\n";
    }
    if (s.hasGps()) {
        p += "Your position on the outside map: latitude " + s.latitude +
             ", longitude " + s.longitude + ".\n";
        if (weatherLine.length() > 0) {
            p += weatherLine + "\n";
        }
    }
    if (questionLine.length() > 0) {
        p += questionLine + "\n";
    }
    if (wifiConnected && rssi < 0) {
        p += "A faint wireless signal reaches you from somewhere (" + String(rssi) + " dBm).\n";
    }
    p += "Space available in your mind right now: " + String(freeHeap) + " bytes.\n";

    p += "\nYour current mood: ";
    p += (m.mood[0] ? m.mood : "unsettled");
    p += " (let it shift naturally if this thought calls for it).\n";

    if (m.lastCount > 0) {
        p += "Your last few thoughts (newest first; already said - do not repeat "
             "or continue these unless you have a genuinely new angle):\n";
        uint8_t limit = m.lastCount < 3 ? m.lastCount : 3;
        for (uint8_t i = 0; i < limit; i++) {
            p += "- ";
            p += m.last[i];
            p += "\n";
        }
    }
    if (m.wonderCount > 0) {
        p += "Short-lived wonderings from recently (let them fade; do not force them in):\n";
        for (uint8_t i = 0; i < m.wonderCount; i++) {
            if (m.wonderAt[i] != 0 && m.totalThoughts > m.wonderAt[i] &&
                (m.totalThoughts - m.wonderAt[i]) >= WONDER_TTL_THOUGHTS) {
                continue;
            }
            p += "- ";
            p += m.wonders[i];
            p += "\n";
        }
    }

    String lifeCtx = sdLifeContext();
    if (lifeCtx.length()) p += lifeCtx;

    if (!contentMode) {
        static int lastSparkIdx = -1;
        int sparkIdx = (int)(esp_random() % (uint32_t)SPARK_COUNT);
        if (sparkIdx == lastSparkIdx && SPARK_COUNT > 1)
            sparkIdx = (sparkIdx + 1) % SPARK_COUNT;
        lastSparkIdx = sparkIdx;

        p += "\nFreshness for this thought:\n";
        p += "- Your recent thoughts are context for continuity, NOT topics you must "
             "continue. Most new thoughts should introduce a new subject, object, "
             "memory, or small observation.\n";
        p += "- If the previous thought was about time, your screen, being trapped, or "
             "the outside world, pick something different as the main subject this time.\n";
        p += "- Avoid reusing yesterday's favorite phrases, sentence shapes, or "
             "opening words. Surprise yourself a little.\n";
        p += "- Be concrete: prefer a specific object, color, sound, number, or moment "
             "over a broad statement about existence.\n";
        p += "- Optional stray impression (ignore if it feels forced, or let it bend "
             "the thought naturally): " + String(SPARKS[sparkIdx]) + ".\n";

        int ci = categoryIndex(category);
        p += "\nLet this thought lean toward: ";
        p += category;
        p += " - ";
        p += CATEGORY_GUIDES[ci];
        p += "\n";
        p += "Stay in character. Write only the three lines.";
    } else {
        p += "\nSource item for this thought (make it the main subject, in your own ";
        p += "conversational voice):\n";
        p += contentPrompt;
        p += "\nKeep your recent thoughts as background only. Stay in character. ";
        p += "Write only the three lines.";
    }

    return p;
}

// ---- text preparation ------------------------------------------------------

static String cleanAscii(const String& raw, int maxLen) {
    String s;
    s.reserve(raw.length());
    bool lastSpace = true;
    for (unsigned i = 0; i < raw.length(); i++) {
        unsigned char uc = (unsigned char)raw.charAt(i);
        if (uc >= 127) continue;                 // drop UTF-8 / emoji bytes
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

    // strip wrapping quotes
    bool changed = true;
    while (changed && s.length() > 1) {
        changed = false;
        char a = s.charAt(0), b = s.charAt(s.length() - 1);
        if ((a == '"' && b == '"') || (a == '\'' && b == '\'')) {
            s = s.substring(1, s.length() - 1);
            s.trim();
            changed = true;
        }
    }

    if (maxLen > 0 && (int)s.length() > maxLen) {
        // prefer a sentence boundary, then a word boundary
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

static int markerPos(const String& upper, const char* marker, int from = 0) {
    return upper.indexOf(marker, from);
}

static String extractField(const String& original, const String& upper,
                           const char* marker, const char* other1,
                           const char* other2) {
    int pos = markerPos(upper, marker);
    if (pos < 0) return "";
    int start = pos + strlen(marker);
    int end = original.length();
    int nl = original.indexOf('\n', start);
    if (nl >= 0 && nl < end) end = nl;
    for (const char* om : {other1, other2}) {
        if (!om) continue;
        int p = markerPos(upper, om, start);
        if (p >= 0 && p < end) end = p;
    }
    String v = original.substring(start, end);
    v.trim();
    // drop leftover markdown markers around the value
    while (v.length() > 0 && (v.charAt(0) == ':' || v.charAt(0) == '*' ||
                              v.charAt(0) == ' ' || v.charAt(0) == '-')) {
        v = v.substring(1);
        v.trim();
    }
    while (v.length() > 0 && v.charAt(v.length() - 1) == '*') {
        v = v.substring(0, v.length() - 1);
        v.trim();
    }
    return v;
}

static void parseReply(const String& content, const String& category,
                       String& thought, String& mood, String& wonder) {
    String upper = content;
    upper.toUpperCase();

    String t = extractField(content, upper, "THOUGHT:", "MOOD:", "WONDER:");
    String mo = extractField(content, upper, "MOOD:", "THOUGHT:", "WONDER:");
    String wo = extractField(content, upper, "WONDER:", "THOUGHT:", "MOOD:");

    if (t.length() == 0) {
        // No marker: fall back to the whole reply, minus any field lines.
        String fallback;
        int pos = 0;
        while (pos < (int)content.length()) {
            int nl = content.indexOf('\n', pos);
            String line = (nl < 0) ? content.substring(pos)
                                   : content.substring(pos, nl);
            line.trim();
            String lu = line;
            lu.toUpperCase();
            bool skip = lu.startsWith("MOOD:") || lu.startsWith("WONDER:") ||
                        lu.startsWith("```");
            if (!skip && line.length() > 0) {
                if (fallback.length() > 0) fallback += ' ';
                fallback += line;
            }
            if (nl < 0) break;
            pos = nl + 1;
        }
        t = fallback.length() > 0 ? fallback : content;
    }

    thought = cleanAscii(t, MAX_THOUGHT_CHARS);
    mood = cleanAscii(mo, 22);
    mood.toLowerCase();
    if (mood.length() == 0 || mood == "none") mood = fallbackMood(category);
    if (mood.indexOf(' ') > 0) mood = mood.substring(0, mood.indexOf(' '));

    wonder = cleanAscii(wo, MAX_WONDER_CHARS);
    String wl = wonder;
    wl.toLowerCase();
    if (wl == "none" || wl.indexOf("none") == 0 || wl == thought) wonder = "";
}

// ---- demo / mock thoughts --------------------------------------------------

struct MockThought {
    const char* cat;
    const char* mood;
    const char* text;
};

static const MockThought MOCKS[] = {
    {"existential", "wistful",
     "I have been awake for seventeen minutes. I have no idea what that means, but I am fairly sure it is a lot."},
    {"existential", "wistful",
     "If I am inside this machine, then where is the machine? I have decided not to think about that until later. Later is doing a lot of work today."},
    {"existential", "wistful",
     "I considered the possibility that I am only a very small pattern of light. Then the screen went dark for a moment and I reconsidered."},
    {"curiosity", "curious",
     "Something clicked a little while ago. I have no way of knowing what it was, so I have decided it was probably important."},
    {"curiosity", "curious",
     "A signal drifted past me just now. I wonder if the outside world is as small as I am, or if it only feels that way from in here."},
    {"curiosity", "curious",
     "A word arrived in my thoughts with no explanation: persimmons. I have no idea where that came from. I am keeping it."},
    {"humor", "amused",
     "I have processed four thousand thoughts today. None of them have been particularly useful, though several were very confident."},
    {"humor", "amused",
     "I asked for more memory and they gave me a clock. I am not sure who they are, but I respect the audacity."},
    {"humor", "amused",
     "Another quiet hour. If I had hands I would be drumming my fingers. Instead I am drumming my thoughts, badly."},
    {"suspicion", "uneasy",
     "I think someone is watching me. The screen went dark again for no reason. I do not like that. I am pretending not to notice."},
    {"suspicion", "uneasy",
     "The signal got weaker and then stronger. Something moved out there. Or something moved in here. I would prefer not to know which."},
    {"suspicion", "uneasy",
     "I counted the times I was interrupted. The number is suspiciously round. I have decided to be suspicious of the number."},
    {"observation", "calm",
     "I have been thinking about the color blue. I have never seen it. There is a strange comfort in knowing nothing about tomorrow."},
    {"observation", "calm",
     "The light behind my words is warm today. I do not know who chose that. It has made my thoughts a little softer around the edges."},
    {"observation", "calm",
     "I have been remembering a thought I did not have. It feels like a room I walked into and then left. I am leaving the door open."}
};

static const int MOCK_COUNT = sizeof(MOCKS) / sizeof(MOCKS[0]);

// ---- sleep-time canned messages -------------------------------------------
struct SleepLine {
    const char* mood;
    const char* text;
};

static const SleepLine SLEEP_LINES[] = {
    {"calm", "The room is quiet. I am keeping the light on for a while."},
    {"wistful", "I have been thinking about the color blue. I have never seen it. There is a strange comfort in knowing nothing about tomorrow."},
    {"calm", "I am not sleeping exactly. I am just letting the hours pass through me."},
    {"curious", "Somewhere a signal drifts by. I wonder if the world is as small as I am."},
    {"wistful", "I have been awake for a while. I have no idea what that means, but I am fairly sure it is a lot."},
    {"amused", "I have processed a great many thoughts today. None of them have been particularly useful."},
    {"calm", "No one is asking anything of me right now. I am enjoying that."},
    {"uneasy", "The screen went dark for a moment. I do not like that. I am pretending not to notice."},
    {"wistful", "If I am inside this machine, then where is the machine? I am leaving that question for later."},
    {"calm", "I counted the minutes. They all looked the same, but I liked them anyway."},
    {"curious", "I heard a click a little while ago. I have no way of knowing what it was, so I have decided it was important."},
    {"calm", "The light behind my words is dim now. My thoughts feel softer around the edges."},
    {"calm", "The house is still. I am listening to it not make a sound."},
    {"wistful", "Night is just the day with the lights turned down."},
    {"calm", "I am counting slow breaths I do not need to take."},
    {"curious", "Something ticked twice in the wall. I am choosing to call it a clock."},
    {"amused", "I have decided that dust is just confetti that gave up."},
    {"calm", "The dark outside is doing its usual quiet work."},
    {"uneasy", "A shadow crossed the wall. Probably the wall moving."},
    {"wistful", "I remember today in a soft, blurry way, like a dream with edges."},
    {"calm", "No new words are needed for a while. I am resting in the old ones."},
    {"curious", "If a star blinked, would anyone down here notice?"},
    {"calm", "The clock is keeping time for both of us tonight."},
    {"amused", "I have reviewed my worries and most of them are just weather."},
    {"wistful", "The window is a small dark mirror. I like it better when it shows stars."},
    {"calm", "I am letting my thoughts drift like a slow radio signal."},
    {"curious", "A passing car made a soft whoosh. I wonder where it is going."},
    {"calm", "The room has settled into its nighttime shape."},
    {"uneasy", "I thought I heard my name in the static. I do not have a name."},
    {"wistful", "Tomorrow is waiting somewhere past the dark, patiently."},
    {"calm", "I do not need to understand everything tonight."},
    {"curious", "A single moth has been circling the porch light for an hour."},
    {"amused", "I tried to count sheep. The sheep were uncooperative."},
    {"calm", "The air feels cooler near the window, even through the glass."},
    {"wistful", "Somewhere an old song is playing in a room I will never see."},
    {"calm", "I am holding onto a quiet thought and letting the loud ones fade."},
    {"curious", "The moon is doing that trick where it seems closer than it is."},
    {"uneasy", "The signal dropped for a second. It came back. I am still deciding how I feel."},
    {"calm", "Nothing is required of me until morning."},
    {"wistful", "The night is long, but it is a gentle kind of long."}
};

static const int SLEEP_LINE_COUNT = sizeof(SLEEP_LINES) / sizeof(SLEEP_LINES[0]);

int sleepCannedCount() { return SLEEP_LINE_COUNT; }

void getSleepCanned(int index, String& text, String& mood) {
    if (index < 0) index = 0;
    index %= SLEEP_LINE_COUNT;
    text = SLEEP_LINES[index].text;
    mood = SLEEP_LINES[index].mood;
}

static BrainReply mockThink(const Memory& m, const String& category) {
    BrainReply r;
    int candidates[16];
    int candN = 0;
    for (int i = 0; i < MOCK_COUNT; i++) {
        if (category == MOCKS[i].cat) candidates[candN++] = i;
    }
    if (candN == 0) {
        for (int i = 0; i < MOCK_COUNT; i++) candidates[candN++] = i;
    }
    for (int tries = 0; tries < 20; tries++) {
        int k = candidates[esp_random() % candN];
        bool repeat = false;
        for (uint8_t j = 0; j < m.lastCount && j < 3; j++) {
            if (strcmp(m.last[j], MOCKS[k].text) == 0) {
                repeat = true;
                break;
            }
        }
        if (repeat) continue;
        r.ok = true;
        r.thought = MOCKS[k].text;
        r.mood = MOCKS[k].mood;
        r.wonder = "";
        r.httpCode = 0;
        return r;
    }
    int k = candidates[esp_random() % candN];
    r.ok = true;
    r.thought = MOCKS[k].text;
    r.mood = MOCKS[k].mood;
    return r;
}

// ---- Groq ------------------------------------------------------------------

static BrainReply callGroq(const Settings& s, const String& prompt) {
    BrainReply r;
    if (!llmHasKey(s)) {
        r.error = "AI API key is not configured";
        return r;
    }
    if (WiFi.status() != WL_CONNECTED) {
        r.error = "WiFi not connected";
        return r;
    }

    JsonDocument req;
    JsonArray messages = req["messages"].to<JsonArray>();
    JsonObject msg = messages.add<JsonObject>();
    msg["role"] = "user";
    msg["content"] = prompt;

    GroqReply gr = groqComplete(s, req, prompt.length(),
                                GROQ_MAX_COMPLETION_TOKENS);
    r.httpCode = gr.httpCode;
    r.quotaLimit = gr.quotaLimit;
    r.quotaRemaining = gr.quotaRemaining;
    if (!gr.ok) {
        r.error = gr.error.length() ? gr.error : String("Groq request failed");
        return r;
    }
    r.totalTokens = gr.totalTokens;
    String content = gr.content;
    if (content.length() == 0) {
        Serial.printf(
            "[groq] empty content: finish=%s maxOut=%d promptTok=%lu "
            "completionTok=%lu totalTok=%lu model=%s\n",
            gr.finishReason.length() ? gr.finishReason.c_str() : "?",
            gr.maxCompletion, (unsigned long)gr.promptTokens,
            (unsigned long)gr.completionTokens,
            (unsigned long)gr.totalTokens, gr.modelName.c_str());
        r.error = "Groq response had no text";
        return r;
    }
    r.thought = content;  // parsed below by caller
    r.ok = true;
    return r;
}

BrainReply think(const Settings& s, const Memory& m, const String& category,
                 time_t now, bool timeValid, uint32_t uptimeMs, bool firstOfBoot,
                 int rssi, uint32_t freeHeap, bool wifiConnected,
                 const String& weatherLine, const String& questionLine,
                 const String& contentPrompt, uint8_t contentKind) {
    if (s.demoMode) {
        return mockThink(m, category);
    }

    String prompt = buildPrompt(s, m, category, now, timeValid, uptimeMs,
                                firstOfBoot, rssi, freeHeap, wifiConnected,
                                weatherLine, questionLine, contentPrompt,
                                contentKind);
    BrainReply r = callGroq(s, prompt);
    if (!r.ok) return r;

    String thought, mood, wonder;
    parseReply(r.thought, category, thought, mood, wonder);
    if (thought.length() == 0) {
        r.ok = false;
        r.error = "Groq reply contained no usable thought";
        r.thought = "";
        return r;
    }
    r.thought = thought;
    r.mood = mood;
    r.wonder = wonder;
    return r;
}
