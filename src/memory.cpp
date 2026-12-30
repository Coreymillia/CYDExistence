#include "memory.h"
#include "config.h"
#include <Preferences.h>
#include <ArduinoJson.h>
#include <time.h>

static uint32_t sQuotaEpoch = 0;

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
            JsonArray waArr = doc["wa"].as<JsonArray>();
            if (!wonArr.isNull()) {
                m.wonderCount = 0;
                int idx = 0;
                for (JsonVariant v : wonArr) {
                    if (m.wonderCount >= MAX_WONDERS) break;
                    copyTrim(m.wonders[m.wonderCount], sizeof(m.wonders[0]),
                             String((const char*)(v | "")));
                    if (m.wonders[m.wonderCount][0]) {
                        uint32_t at = 0;
                        bool hasAt = false;
                        if (!waArr.isNull() && idx < (int)waArr.size()) {
                            at = waArr[idx] | 0UL;
                            hasAt = true;
                        }
                        m.wonderAt[m.wonderCount] = hasAt ? at : m.totalThoughts;
                        m.wonderCount++;
                    }
                    idx++;
                }
            }
        }
    }

    // Dated quota record is authoritative: packed 64-bit NVS value
    // "q2" = [last UTC epoch:32][dayKey:16][dayCount:16].
    // Legacy q / d+c records had no timestamp and could contain an inflated
    // count from the old server-header sync; clear once on upgrade.
    Preferences qp;
    qp.begin("quota", true);
    if (qp.isKey("q2")) {
        uint64_t rec = qp.getULong64("q2", 0);
        uint32_t low = (uint32_t)(rec & 0xFFFFFFFFULL);
        m.dayKey = (low >> 16) & 0xFFFFUL;
        m.dayCount = (uint16_t)(low & 0xFFFFUL);
        m.quotaEpoch = (uint32_t)(rec >> 32);
        sQuotaEpoch = m.quotaEpoch;
        Serial.printf("[quota] restored day %lu count %u at epoch %lu\n",
                      (unsigned long)m.dayKey, m.dayCount,
                      (unsigned long)m.quotaEpoch);
    } else if (qp.isKey("q") || qp.isKey("d")) {
        m.dayKey = 0;
        m.dayCount = 0;
        m.quotaEpoch = 0;
        sQuotaEpoch = 0;
        Serial.println("[quota] legacy record cleared for dated quota");
    }
    qp.end();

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
    JsonArray waArr = doc["wa"].to<JsonArray>();
    for (uint8_t i = 0; i < m.wonderCount && i < MAX_WONDERS; i++) {
        wonArr.add(m.wonders[i]);
        waArr.add(m.wonderAt[i]);
    }

    String out;
    serializeJson(doc, out);

    Preferences p;
    p.begin(NVS_MEM, false);
    size_t wrote = p.putString("mem", out);
    if (wrote == 0) {
        Serial.printf("[mem] WARN save failed (json size %u)\n",
                      (unsigned)out.length());
    }
    p.end();

    time_t qt = time(nullptr);
    if (qt > 1700000000) sQuotaEpoch = (uint32_t)qt;
    uint32_t low = ((m.dayKey & 0xFFFFUL) << 16) |
                   (uint32_t)(m.dayCount & 0xFFFF);
    uint64_t rec = ((uint64_t)sQuotaEpoch << 32) | (uint64_t)low;
    Preferences qp;
    qp.begin("quota", false);
    size_t wq = qp.putULong64("q2", rec);
    if (wq == 0) {
        Serial.println("[quota] WARN save failed");
    } else {
        qp.remove("q");
        qp.remove("d");
        qp.remove("c");
    }
    qp.end();
}

void memoryReset(Memory& m) {
    m = Memory();
    sQuotaEpoch = 0;
    Preferences p;
    p.begin(NVS_MEM, false);
    p.clear();
    p.end();
    Preferences qp;
    qp.begin("quota", false);
    qp.clear();
    qp.end();
    m.bootCount = 1;
    memorySave(m);
}

void memoryResetQuota(Memory& m) {
    m.dayKey = 0;
    m.dayCount = 0;
    m.quotaEpoch = 0;
    sQuotaEpoch = 0;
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

    // Wonders are short-lived: prune any older than the TTL.
    uint32_t stamp = m.totalThoughts + 1;
    uint8_t w = 0;
    for (uint8_t i = 0; i < m.wonderCount; i++) {
        if (m.wonderAt[i] == 0) m.wonderAt[i] = stamp;
        bool expired = (stamp > m.wonderAt[i]) &&
                       ((stamp - m.wonderAt[i]) >= WONDER_TTL_THOUGHTS);
        if (expired) continue;
        if (w != i) {
            memcpy(m.wonders[w], m.wonders[i], sizeof(m.wonders[w]));
            m.wonderAt[w] = m.wonderAt[i];
        }
        w++;
    }
    m.wonderCount = w;

    if (wonder.length() > 0) {
        int duplicate = -1;
        for (uint8_t i = 0; i < m.wonderCount; i++) {
            if (strcasecmp(m.wonders[i], wonder.c_str()) == 0) {
                duplicate = i;
                break;
            }
        }
        if (duplicate >= 0) {
            m.wonderAt[duplicate] = stamp;  // refreshed
        } else {
            for (int i = MAX_WONDERS - 1; i > 0; i--) {
                memcpy(m.wonders[i], m.wonders[i - 1], sizeof(m.wonders[i]));
                m.wonderAt[i] = m.wonderAt[i - 1];
            }
            copyTrim(m.wonders[0], sizeof(m.wonders[0]), wonder);
            m.wonderAt[0] = stamp;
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
