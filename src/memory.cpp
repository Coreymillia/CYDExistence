#include "memory.h"
#include "config.h"
#include <Preferences.h>
#include <ArduinoJson.h>

static void copyTrim(char* dst, size_t cap, const String& src) {
    String t = src;
    t.trim();
    strncpy(dst, t.c_str(), cap - 1);
    dst[cap - 1] = '\0';
}

void memoryLoad(Memory& m) {
    m = Memory();

    Preferences p;
    p.begin(NVS_MEM, true);
    String raw = p.getString("mem", "");
    p.end();

    if (raw.length() > 0) {
        JsonDocument doc;
        if (!deserializeJson(doc, raw)) {
            m.birthEpoch = doc["be"] | 0UL;
            m.bootCount = doc["bc"] | 0UL;
            m.lastThoughtEpoch = doc["lt"] | 0UL;
            m.totalThoughts = doc["tt"] | 0UL;
            m.dayKey = doc["dk"] | 0UL;
            m.dayCount = doc["dc"] | (uint16_t)0;
            m.pendingTouches = doc["pt"] | 0UL;
            copyTrim(m.mood, sizeof(m.mood), String((const char*)(doc["mo"] | "")));
            copyTrim(m.lastCategory, sizeof(m.lastCategory),
                     String((const char*)(doc["lc"] | "")));

            JsonArray lastArr = doc["last"].as<JsonArray>();
            if (!lastArr.isNull()) {
                m.lastCount = 0;
                for (JsonVariant v : lastArr) {
                    if (m.lastCount >= RECENT_THOUGHTS) break;
                    copyTrim(m.last[m.lastCount], sizeof(m.last[0]),
                             String((const char*)(v | "")));
                    if (m.last[m.lastCount][0]) m.lastCount++;
                }
            }
            JsonArray wonArr = doc["won"].as<JsonArray>();
            if (!wonArr.isNull()) {
                m.wonderCount = 0;
                for (JsonVariant v : wonArr) {
                    if (m.wonderCount >= MAX_WONDERS) break;
                    copyTrim(m.wonders[m.wonderCount], sizeof(m.wonders[0]),
                             String((const char*)(v | "")));
                    if (m.wonders[m.wonderCount][0]) m.wonderCount++;
                }
            }
        }
    }

    m.bootCount++;
    memorySave(m);
}

void memorySave(const Memory& m) {
    JsonDocument doc;
    doc["be"] = m.birthEpoch;
    doc["bc"] = m.bootCount;
    doc["lt"] = m.lastThoughtEpoch;
    doc["tt"] = m.totalThoughts;
    doc["dk"] = m.dayKey;
    doc["dc"] = m.dayCount;
    doc["pt"] = m.pendingTouches;
    doc["mo"] = m.mood;
    doc["lc"] = m.lastCategory;

    JsonArray lastArr = doc["last"].to<JsonArray>();
    for (uint8_t i = 0; i < m.lastCount && i < RECENT_THOUGHTS; i++)
        lastArr.add(m.last[i]);

    JsonArray wonArr = doc["won"].to<JsonArray>();
    for (uint8_t i = 0; i < m.wonderCount && i < MAX_WONDERS; i++)
        wonArr.add(m.wonders[i]);

    String out;
    serializeJson(doc, out);

    Preferences p;
    p.begin(NVS_MEM, false);
    p.putString("mem", out);
    p.end();
}

void memoryReset(Memory& m) {
    m = Memory();
    Preferences p;
    p.begin(NVS_MEM, false);
    p.clear();
    p.end();
    m.bootCount = 1;
    memorySave(m);
}

void memoryAddThought(Memory& m, const String& thought, const String& mood,
                      const String& wonder, time_t now) {
    // shift recent thoughts down (newest at [0])
    for (int i = RECENT_THOUGHTS - 1; i > 0; i--) {
        memcpy(m.last[i], m.last[i - 1], sizeof(m.last[i]));
    }
    copyTrim(m.last[0], sizeof(m.last[0]), thought);
    m.lastCount = (m.lastCount < RECENT_THOUGHTS)
                      ? (uint8_t)(m.lastCount + 1)
                      : (uint8_t)RECENT_THOUGHTS;

    if (mood.length() > 0) {
        copyTrim(m.mood, sizeof(m.mood), mood);
    }

    if (wonder.length() > 0) {
        bool duplicate = false;
        for (uint8_t i = 0; i < m.wonderCount; i++) {
            if (strcasecmp(m.wonders[i], wonder.c_str()) == 0) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            for (int i = MAX_WONDERS - 1; i > 0; i--)
                memcpy(m.wonders[i], m.wonders[i - 1], sizeof(m.wonders[i]));
            copyTrim(m.wonders[0], sizeof(m.wonders[0]), wonder);
            if (m.wonderCount < MAX_WONDERS) m.wonderCount++;
        }
    }

    m.totalThoughts++;
    if (now > 0) {
        if (m.birthEpoch == 0) m.birthEpoch = (uint32_t)now;
        m.lastThoughtEpoch = (uint32_t)now;
    }
    m.pendingTouches = 0;
    memorySave(m);
}
