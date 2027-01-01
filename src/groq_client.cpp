#include "groq_client.h"
#include "config.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>

struct GroqModelInfo {
    const char* id;
    const char* name;
    bool gptOss;
};

static const GroqModelInfo MODELS[GROQ_MODEL_COUNT] = {
    {"openai/gpt-oss-20b", "gpt-oss-20b", true},
    {"openai/gpt-oss-120b", "gpt-oss-120b", true},
    {"qwen/qwen3.8-27b", "qwen3.8-27b", false}
};

struct ModelQuota {
    uint16_t used = 0;
    uint16_t limit = GROQ_MODEL_DAILY_LIMIT;
    uint32_t resetAt = 0;  // epoch seconds; 0 = fall back to UTC day key
    uint32_t dayKey = 0;   // UTC day key for fallback reset/day tracking
};

struct __attribute__((packed)) StoredModelQuota {
    uint16_t used;
    uint16_t limit;
    uint32_t resetAt;
    uint32_t dayKey;
};

static ModelQuota sQuota[GROQ_MODEL_COUNT];

// Paid DeepSeek request count for the software daily cap (UTC day fallback).
static uint16_t sDsUsed = 0;
static uint32_t sDsDayKey = 0;
static int s_lastModelUsed = -1;

static uint16_t clampLimit(int v) {
    if (v < 1) return GROQ_MODEL_DAILY_LIMIT;
    if (v > 65535) return 65535;
    return (uint16_t)v;
}

const char* groqModelName(int idx) {
    if (idx < 0 || idx >= GROQ_MODEL_COUNT) return "?";
    return MODELS[idx].name;
}

const char* groqModelLabel(int idx) {
    static const char* LABELS[GROQ_MODEL_COUNT] = {
        "GPT-OSS-20B", "GPT-OSS-120B", "QWEN3.8-27B"
    };
    if (idx < 0 || idx >= GROQ_MODEL_COUNT) return "?";
    return LABELS[idx];
}

const char* groqModelTag(int idx) {
    static const char* TAGS[GROQ_MODEL_COUNT] = {"20B", "120B", "QWEN"};
    if (idx < 0 || idx >= GROQ_MODEL_COUNT) return "?";
    return TAGS[idx];
}

const char* groqModelId(int idx) {
    if (idx < 0 || idx >= GROQ_MODEL_COUNT) return "";
    return MODELS[idx].id;
}

const char* providerName(uint8_t provider) {
    return provider == PROVIDER_DEEPSEEK ? "DEEPSEEK" : "GROQ";
}

bool isDeepSeekPeak(time_t now) {
    if (now <= 1700000000) return false;
    struct tm gt;
    struct tm* gtp = gmtime_r(&now, &gt);
    if (!gtp) return false;
    int wday = gtp->tm_wday;  // 0 Sun .. 6 Sat
    if (wday == 0 || wday == 6) return false;
    int h = gtp->tm_hour;
    return (h >= 1 && h < 4) || (h >= 6 && h < 10);
}

uint8_t effectiveProvider(const Settings& s) {
    if (s.provider != PROVIDER_DEEPSEEK || !s.deepseekPeakSaver)
        return s.provider;
    time_t now = time(nullptr);
    if (now <= 1700000000) return PROVIDER_DEEPSEEK;
    return isDeepSeekPeak(now) ? PROVIDER_GROQ : PROVIDER_DEEPSEEK;
}

bool llmHasKey(const Settings& s) {
    if (effectiveProvider(s) == PROVIDER_DEEPSEEK)
        return s.deepseekKey.length() > 0;
    return s.groqKey.length() > 0;
}

uint16_t deepseekTotalUsed() { return sDsUsed; }

uint16_t llmTotalUsed(const Settings& s) {
    return effectiveProvider(s) == PROVIDER_DEEPSEEK ? deepseekTotalUsed()
                                                     : groqTotalUsed();
}

bool llmQuotaHasCapacity(const Settings& s) {
    if (effectiveProvider(s) == PROVIDER_DEEPSEEK) return sDsUsed < 65535;
    return groqQuotaHasCapacity(s.modelSoftLimit);
}

void groqQuotaSave() {
    StoredModelQuota arr[GROQ_MODEL_COUNT];
    for (int i = 0; i < GROQ_MODEL_COUNT; i++) {
        arr[i].used = sQuota[i].used;
        arr[i].limit = sQuota[i].limit;
        arr[i].resetAt = sQuota[i].resetAt;
        arr[i].dayKey = sQuota[i].dayKey;
    }
    Preferences p;
    p.begin("quota", false);
    size_t wrote = p.putBytes("gm", arr, sizeof(arr));
    uint64_t dsRec = ((uint64_t)sDsDayKey << 32) | (uint64_t)sDsUsed;
    size_t wroteDs = p.putULong64("ds", dsRec);
    if (wrote == 0 || wroteDs == 0) Serial.println("[quota] WARN save failed");
    p.end();
}

void groqQuotaLoad() {
    for (int i = 0; i < GROQ_MODEL_COUNT; i++) {
        sQuota[i] = ModelQuota();
    }
    Preferences p;
    p.begin("quota", true);
    size_t len = p.getBytesLength("gm");
    if (len == sizeof(StoredModelQuota) * GROQ_MODEL_COUNT) {
        StoredModelQuota arr[GROQ_MODEL_COUNT];
        if (p.getBytes("gm", arr, len) == len) {
            for (int i = 0; i < GROQ_MODEL_COUNT; i++) {
                sQuota[i].used = arr[i].used;
                sQuota[i].limit = clampLimit((int)arr[i].limit);
                sQuota[i].resetAt = arr[i].resetAt;
                sQuota[i].dayKey = arr[i].dayKey;
            }
        }
    }
    uint64_t dsRec = p.getULong64("ds", 0);
    sDsDayKey = (uint32_t)(dsRec >> 32);
    sDsUsed = (uint16_t)(dsRec & 0xFFFF);
    p.end();
    Serial.printf("[quota] loaded models: %s %u/%u, %s %u/%u, %s %u/%u | deepseek %u\n",
                  groqModelName(0), sQuota[0].used, sQuota[0].limit,
                  groqModelName(1), sQuota[1].used, sQuota[1].limit,
                  groqModelName(2), sQuota[2].used, sQuota[2].limit,
                  (unsigned)sDsUsed);
}

bool groqQuotaTick(time_t now) {
    if (now <= 1700000000) return false;
    uint32_t nowEp = (uint32_t)now;
    uint32_t dk = utcDayKey(now);
    bool changed = false;
    // Groq request usage is NOT cleared by a local timer. Keep the last
    // response-reported count; once resetAt passes, modelHasCapacity() allows
    // a probe request to re-read the real remaining count from the server
    // (handles trickle-back / rolling refills and external usage).
    for (int i = 0; i < GROQ_MODEL_COUNT; i++) {
        if (sQuota[i].dayKey != dk) {
            sQuota[i].dayKey = dk;
            changed = true;
        }
    }
    if (sDsDayKey == 0) {
        sDsDayKey = dk;
        changed = true;
    } else if (sDsDayKey != dk) {
        Serial.printf("[quota] deepseek UTC fallback day rollover (%u used -> 0)\n",
                      (unsigned)sDsUsed);
        sDsUsed = 0;
        sDsDayKey = dk;
        changed = true;
    }
    if (changed) groqQuotaSave();
    return changed;
}

void groqQuotaReset() {
    time_t now = time(nullptr);
    uint32_t dk = now > 1700000000 ? utcDayKey(now) : 0;
    for (int i = 0; i < GROQ_MODEL_COUNT; i++) {
        sQuota[i].used = 0;
        sQuota[i].limit = GROQ_MODEL_DAILY_LIMIT;
        sQuota[i].resetAt = 0;
        sQuota[i].dayKey = dk;
    }
    sDsUsed = 0;
    sDsDayKey = dk;
    s_lastModelUsed = -1;
    groqQuotaSave();
    Serial.println("[quota] all model counters reset");
}

uint16_t groqModelUsed(int idx) {
    if (idx < 0 || idx >= GROQ_MODEL_COUNT) return 0;
    return sQuota[idx].used;
}

uint16_t groqModelLimit(int idx) {
    if (idx < 0 || idx >= GROQ_MODEL_COUNT) return 0;
    return sQuota[idx].limit;
}

uint32_t groqModelResetAt(int idx) {
    if (idx < 0 || idx >= GROQ_MODEL_COUNT) return 0;
    return sQuota[idx].resetAt;
}

uint16_t groqTotalUsed() {
    uint32_t total = 0;
    for (int i = 0; i < GROQ_MODEL_COUNT; i++) total += sQuota[i].used;
    return total > 65535 ? (uint16_t)65535 : (uint16_t)total;
}

static uint16_t effectiveModelLimit(int idx, uint8_t softLimit) {
    uint16_t cap = sQuota[idx].limit;
    if (softLimit > 0 && softLimit < cap) cap = softLimit;
    return cap;
}

uint16_t groqTotalCapacity(uint8_t softLimit) {
    uint32_t total = 0;
    for (int i = 0; i < GROQ_MODEL_COUNT; i++)
        total += effectiveModelLimit(i, softLimit);
    return total > 65535 ? (uint16_t)65535 : (uint16_t)total;
}

uint16_t groqTotalHeadroom(uint8_t softLimit) {
    uint32_t total = 0;
    for (int i = 0; i < GROQ_MODEL_COUNT; i++) {
        uint16_t cap = effectiveModelLimit(i, softLimit);
        if (sQuota[i].used < cap) total += cap - sQuota[i].used;
    }
    return total > 65535 ? (uint16_t)65535 : (uint16_t)total;
}

static bool probeAllowed(int idx, time_t now) {
    return sQuota[idx].resetAt != 0 && now > 1700000000 &&
           (uint32_t)now >= sQuota[idx].resetAt;
}

static bool modelHasCapacity(int idx, uint8_t softLimit) {
    if (sQuota[idx].used < effectiveModelLimit(idx, softLimit)) return true;
    // At the soft/hard cap, allow one probe once the server reset time has
    // arrived so headers can refresh the real used count.
    return probeAllowed(idx, time(nullptr));
}

bool groqQuotaHasCapacity(uint8_t softLimit) {
    for (int i = 0; i < GROQ_MODEL_COUNT; i++) {
        if (modelHasCapacity(i, softLimit)) return true;
    }
    return false;
}

bool groqProbeDue(uint8_t softLimit) {
    time_t now = time(nullptr);
    if (now <= 1700000000) return false;
    for (int i = 0; i < GROQ_MODEL_COUNT; i++) {
        if (sQuota[i].used >= effectiveModelLimit(i, softLimit) &&
            probeAllowed(i, now))
            return true;
    }
    return false;
}

int groqDisplayModelIndex(uint8_t preferred, uint8_t softLimit) {
    int start = (int)(preferred % GROQ_MODEL_COUNT);
    for (int off = 0; off < GROQ_MODEL_COUNT; off++) {
        int idx = (start + off) % GROQ_MODEL_COUNT;
        if (modelHasCapacity(idx, softLimit)) return idx;
    }
    if (s_lastModelUsed >= 0 && s_lastModelUsed < GROQ_MODEL_COUNT)
        return s_lastModelUsed;
    return start;
}

uint32_t groqNextResetEpoch(time_t now, uint8_t softLimit) {
    if (now <= 1700000000) return 0;
    uint32_t best = 0;
    for (int i = 0; i < GROQ_MODEL_COUNT; i++) {
        if (!modelHasCapacity(i, softLimit) && sQuota[i].resetAt != 0 &&
            sQuota[i].resetAt > (uint32_t)now) {
            if (best == 0 || sQuota[i].resetAt < best)
                best = sQuota[i].resetAt;
        }
    }
    return best;
}

// Groq's reset headers use duration strings like "1m26.4s", "2h3m", "15m"
// or plain seconds. Returns seconds (0 if unparseable/empty).
static long parseResetDuration(const String& s) {
    if (s.length() == 0) return 0;
    double total = 0;
    double num = 0;
    bool haveNum = false;
    bool sawUnit = false;
    for (unsigned i = 0; i < s.length(); i++) {
        char c = s.charAt(i);
        if ((c >= '0' && c <= '9') || c == '.') {
            if (c == '.') {
                // ignore malformed repeated dots
                continue;
            }
            num = num * 10.0 + (c - '0');
            haveNum = true;
            // decimal part is handled roughly below by re-scanning
            if (i + 1 < s.length() && s.charAt(i + 1) == '.') {
                i++;
                double frac = 0.1;
                while (i + 1 < s.length()) {
                    char d = s.charAt(i + 1);
                    if (d < '0' || d > '9') break;
                    num += (d - '0') * frac;
                    frac *= 0.1;
                    i++;
                }
            }
        } else if (c == 'd' || c == 'D' || c == 'h' || c == 'H' ||
                   c == 'm' || c == 'M' || c == 's' || c == 'S') {
            if (!haveNum) {
                num = 0;
            }
            double mult = 1;
            if (c == 'd' || c == 'D') mult = 86400;
            else if (c == 'h' || c == 'H') mult = 3600;
            else if (c == 'm' || c == 'M') mult = 60;
            total += num * mult;
            num = 0;
            haveNum = false;
            sawUnit = true;
        } else if (c == ' ') {
            // skip; continue parsing next component
        } else {
            // Unexpected character (e.g. HTTP-date Retry-After): stop.
            if (!haveNum && !sawUnit) return 0;
        }
    }
    if (haveNum) total += num;  // plain seconds / trailing number
    long sec = (long)(total + 0.5);
    if (sec < 1 && total > 0) sec = 1;
    return sec > 0 ? sec : 0;
}

static void updateModelQuota(int idx, int code, int lim, int rem, int usedHdr,
                             const String& resetHdr, const String& retryHdr,
                             uint32_t nowEp) {
    bool changed = false;
    if (lim > 0) {
        uint16_t l = clampLimit(lim);
        if (sQuota[idx].limit != l) {
            sQuota[idx].limit = l;
            changed = true;
        }
    }
    int used = -1;
    if (usedHdr >= 0) used = usedHdr;
    else if (lim >= 0 && rem >= 0) used = lim - rem;
    if (used >= 0) {
        if (used < 0) used = 0;
        uint16_t u = used > 65535 ? 65535 : (uint16_t)used;
        if (sQuota[idx].used != u) {
            sQuota[idx].used = u;
            changed = true;
        }
    }
    if (nowEp > 0) {
        uint32_t dk = (uint32_t)((time_t)nowEp / 86400);
        if (sQuota[idx].dayKey != dk) {
            sQuota[idx].dayKey = dk;
            changed = true;
        }
        long resetSec = parseResetDuration(resetHdr);
        if (resetSec <= 0) resetSec = parseResetDuration(retryHdr);
        if (resetSec > 0) {
            uint32_t ra = nowEp + (uint32_t)resetSec;
            if (sQuota[idx].resetAt != ra) {
                sQuota[idx].resetAt = ra;
                changed = true;
            }
        } else if (sQuota[idx].resetAt <= nowEp) {
            // No reset header: use a 15-minute probe window only.
            sQuota[idx].resetAt = nowEp + 900;
            changed = true;
        }
    }
    if (code == 429) {
        // A 429 means this model has no requests available right now. Trust
        // the response headers when present; otherwise mark it full and use
        // Groq's suggested 15-minute retry window until the next probe.
        if (used < 0 && sQuota[idx].used < sQuota[idx].limit) {
            sQuota[idx].used = sQuota[idx].limit;
            changed = true;
        }
        if (nowEp > 0 && sQuota[idx].resetAt <= nowEp) {
            sQuota[idx].resetAt = nowEp + 900;
            changed = true;
        }
    }
    // No usable headers (network error/proxy): keep the last known values;
    // do not invent or reset a local counter.
    if (changed) groqQuotaSave();
}

static int headerInt(HTTPClient& http, const char* name) {
    String v = http.header(name);
    if (v.length() == 0) return -1;
    v.trim();
    if (v.length() == 0) return -1;
    return v.toInt();
}

static void deepseekBumpUsed() {
    time_t now = time(nullptr);
    if (now > 1700000000) {
        uint32_t dk = utcDayKey(now);
        if (sDsDayKey != dk) {
            sDsUsed = 0;
            sDsDayKey = dk;
        }
    }
    if (sDsUsed < 65535) sDsUsed++;
    groqQuotaSave();
}

static GroqReply deepseekComplete(const Settings& s, JsonDocument& req,
                                  size_t promptChars, int maxCompletion) {
    GroqReply out;
    if (s.deepseekKey.length() == 0) {
        out.error = "DeepSeek API key is not configured";
        return out;
    }
    if (WiFi.status() != WL_CONNECTED) {
        out.error = "WiFi not connected";
        return out;
    }
    time_t nowT = time(nullptr);
    uint32_t nowEp = nowT > 1700000000 ? (uint32_t)nowT : 0;
    if (nowEp) groqQuotaTick(nowT);

    int cap = maxCompletion;
    if (cap > DEEPSEEK_MAX_COMPLETION_TOKENS)
        cap = DEEPSEEK_MAX_COMPLETION_TOKENS;
    int maxOut = groqCompletionBudget(promptChars, cap);
    out.maxCompletion = maxOut;

    JsonObject root = req.as<JsonObject>();
    root["model"] = DEEPSEEK_MODEL;
    root["max_tokens"] = maxOut;
    root.remove("max_completion_tokens");
    root.remove("reasoning_effort");
    root.remove("reasoning_format");
    JsonObject thinking = root["thinking"].to<JsonObject>();
    thinking["type"] = "disabled";

    String body;
    serializeJson(req, body);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(20000);
    HTTPClient http;
    http.setTimeout(25000);
    http.setReuse(false);
    if (!http.begin(client, DEEPSEEK_ENDPOINT)) {
        out.error = "HTTP begin failed";
        return out;
    }
    http.addHeader("Content-Type", "application/json");
    http.addHeader("Authorization", "Bearer " + s.deepseekKey);
    http.addHeader("User-Agent", "CYD-Existence/1.0");

    deepseekBumpUsed();
    int code = http.POST(body);
    out.httpCode = code;
    String payload;
    if (code > 0) payload = http.getString();
    http.end();
    Serial.printf("[deepseek] %s http=%d used=%u/%u\n", DEEPSEEK_MODEL, code,
                  (unsigned)sDsUsed, 65535U);
    if (code <= 0) {
        out.error = "HTTP request failed: " + String(code) + " " +
                    HTTPClient::errorToString(code);
        return out;
    }

    JsonDocument resp;
    DeserializationError je = deserializeJson(resp, payload);
    if (je) {
        out.error = String("JSON parse failed: ") + je.c_str();
        return out;
    }
    if (code != 200) {
        const char* detail = resp["error"]["message"] | "";
        String err = "DeepSeek HTTP " + String(code);
        if (detail && detail[0]) err += String(": ") + detail;
        out.error = err;
        return out;
    }
    const char* cstr = resp["choices"][0]["message"]["content"] | "";
    out.finishReason = resp["choices"][0]["finish_reason"] | "";
    out.content = String(cstr);
    out.promptTokens = resp["usage"]["prompt_tokens"] | 0UL;
    out.completionTokens = resp["usage"]["completion_tokens"] | 0UL;
    out.totalTokens = resp["usage"]["total_tokens"] | 0UL;
    out.httpCode = 200;
    out.ok = true;
    out.modelIndex = -1;
    out.modelName = DEEPSEEK_MODEL;
    out.quotaLimit = -1;
    out.quotaRemaining = -1;
    Serial.printf("[deepseek] %s ok tokens=%lu (p=%lu c=%lu) finish=%s\n",
                  DEEPSEEK_MODEL, (unsigned long)out.totalTokens,
                  (unsigned long)out.promptTokens,
                  (unsigned long)out.completionTokens,
                  out.finishReason.length() ? out.finishReason.c_str() : "?");
    return out;
}

GroqReply groqComplete(const Settings& s, JsonDocument& req, size_t promptChars,
                       int maxCompletion) {
    uint8_t eff = effectiveProvider(s);
    if (eff == PROVIDER_DEEPSEEK)
        return deepseekComplete(s, req, promptChars, maxCompletion);
    if (s.provider == PROVIDER_DEEPSEEK && s.deepseekPeakSaver)
        Serial.println("[provider] DeepSeek peak saver -> using Groq");
    GroqReply out;
    if (s.groqKey.length() == 0) {
        out.error = "Groq API key is not configured";
        return out;
    }
    if (WiFi.status() != WL_CONNECTED) {
        out.error = "WiFi not connected";
        return out;
    }

    time_t nowT = time(nullptr);
    uint32_t nowEp = nowT > 1700000000 ? (uint32_t)nowT : 0;
    if (nowEp) groqQuotaTick(nowT);

    int maxOut = groqCompletionBudget(promptChars, maxCompletion);
    out.maxCompletion = maxOut;

    bool attempted = false;
    bool any429 = false;
    int lastCode = 0;
    String lastError;
    int lastLimit = -1;
    int lastRemaining = -1;
    int lastModel = -1;

    int preferred = s.model % GROQ_MODEL_COUNT;
    for (int off = 0; off < GROQ_MODEL_COUNT; off++) {
        int idx = (preferred + off) % GROQ_MODEL_COUNT;
        if (!modelHasCapacity(idx, s.modelSoftLimit)) continue;
        attempted = true;
        lastModel = idx;
        s_lastModelUsed = idx;
        const GroqModelInfo& mi = MODELS[idx];
        Serial.printf("[groq] trying %s (%u/%u, soft %u)\n", mi.name,
                      sQuota[idx].used, sQuota[idx].limit,
                      (unsigned)effectiveModelLimit(idx, s.modelSoftLimit));

        JsonObject root = req.as<JsonObject>();
        root["model"] = mi.id;
        root["max_completion_tokens"] = maxOut;
        if (mi.gptOss) {
            root["reasoning_effort"] = "low";
            root["reasoning_format"] = "hidden";
        } else {
            // Qwen3 on Groq supports "none" to skip hidden thinking.
            root["reasoning_effort"] = "none";
            root.remove("reasoning_format");
        }

        String body;
        serializeJson(req, body);

        WiFiClientSecure client;
        client.setInsecure();
        client.setTimeout(20000);
        HTTPClient http;
        http.setTimeout(25000);
        http.setReuse(false);
        if (!http.begin(client, GROQ_ENDPOINT)) {
            lastCode = 0;
            lastError = "HTTP begin failed";
            break;
        }
        const char* tracked[] = {
            "x-ratelimit-limit-requests",
            "x-ratelimit-remaining-requests",
            "x-ratelimit-used-requests",
            "x-ratelimit-reset-requests",
            "retry-after"
        };
        http.collectHeaders(tracked, 5);
        http.addHeader("Content-Type", "application/json");
        http.addHeader("Authorization", "Bearer " + s.groqKey);
        http.addHeader("User-Agent", "CYD-Existence/1.0");

        int code = http.POST(body);
        String resetHdr = http.header("x-ratelimit-reset-requests");
        String retryHdr = http.header("retry-after");
        int lim = headerInt(http, "x-ratelimit-limit-requests");
        int rem = headerInt(http, "x-ratelimit-remaining-requests");
        int usedHdrInt = headerInt(http, "x-ratelimit-used-requests");
        String payload;
        if (code > 0) payload = http.getString();
        http.end();

        updateModelQuota(idx, code, lim, rem, usedHdrInt, resetHdr, retryHdr,
                         nowEp);
        int usedNow = (int)sQuota[idx].used;
        int limNow = (int)sQuota[idx].limit;
        long resetLeft = 0;
        if (sQuota[idx].resetAt != 0 && nowEp > 0 &&
            sQuota[idx].resetAt > nowEp)
            resetLeft = (long)(sQuota[idx].resetAt - nowEp);
        Serial.printf("[groq] %s http=%d used=%d/%d reset=%lds\n",
                      mi.name, code, usedNow, limNow, resetLeft);
        lastLimit = limNow;
        lastRemaining = limNow > usedNow ? limNow - usedNow : 0;

        if (code <= 0) {
            lastCode = code;
            lastError = "HTTP request failed: " + String(code) + " " +
                        HTTPClient::errorToString(code);
            Serial.printf("[groq] POST failed code=%d err=%s heap=%u maxAlloc=%u\n",
                          code, HTTPClient::errorToString(code).c_str(),
                          ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
            break;
        }

        JsonDocument resp;
        DeserializationError je = deserializeJson(resp, payload);
        if (je) {
            lastCode = code;
            lastError = String("JSON parse failed: ") + je.c_str();
            break;
        }

        if (code != 200) {
            const char* detail = resp["error"]["message"] | "";
            String err = "Groq HTTP " + String(code);
            if (detail && detail[0]) err += String(": ") + detail;
            lastCode = code;
            lastError = err;
            if (code == 429) {
                any429 = true;
                Serial.printf("[groq] %s rate-limited (429); trying next model\n",
                              mi.name);
                continue;
            }
            if (code == 400 || code == 404) {
                // Retired/renamed model or parameter difference: try the next
                // model instead of leaving the device stuck on the fallback.
                Serial.printf("[groq] %s error (%d: %s); trying next model\n",
                              mi.name, code, detail ? detail : "");
                if (nowEp > 0) {
                    sQuota[idx].used = sQuota[idx].limit;
                    sQuota[idx].resetAt = nowEp + 3600;
                    groqQuotaSave();
                }
                lastCode = code;
                lastError = err;
                continue;
            }
            out.httpCode = code;
            out.modelIndex = idx;
            out.modelName = mi.name;
            out.error = err;
            out.quotaLimit = lastLimit;
            out.quotaRemaining = lastRemaining;
            return out;
        }

        const char* cstr = resp["choices"][0]["message"]["content"] | "";
        out.finishReason = resp["choices"][0]["finish_reason"] | "";
        out.content = String(cstr);
        out.promptTokens = resp["usage"]["prompt_tokens"] | 0UL;
        out.completionTokens = resp["usage"]["completion_tokens"] | 0UL;
        out.totalTokens = resp["usage"]["total_tokens"] | 0UL;
        if (out.content.length() == 0) {
            Serial.printf("[groq] %s returned empty content (finish=%s); trying next model\n",
                          mi.name, out.finishReason.length() ? out.finishReason.c_str() : "?");
            lastCode = 200;
            lastError = "Groq response had no text";
            lastLimit = (int)sQuota[idx].limit;
            lastRemaining = 0;
            continue;
        }
        out.httpCode = 200;
        out.ok = true;
        out.modelIndex = idx;
        out.modelName = mi.name;
        out.quotaLimit = lastLimit;
        out.quotaRemaining = lastRemaining;
        Serial.printf("[groq] %s ok tokens=%lu (p=%lu c=%lu) finish=%s\n",
                      mi.name, (unsigned long)out.totalTokens,
                      (unsigned long)out.promptTokens,
                      (unsigned long)out.completionTokens,
                      out.finishReason.length() ? out.finishReason.c_str()
                                                : "?");
        return out;
    }

    if (!attempted) {
        out.httpCode = 429;
        out.error = "All Groq models at daily limit";
        out.quotaLimit = 0;
        out.quotaRemaining = 0;
        return out;
    }
    out.httpCode = any429 ? 429 : lastCode;
    out.modelIndex = lastModel;
    out.error = lastError.length() ? lastError : String("Groq request failed");
    out.quotaLimit = lastLimit;
    out.quotaRemaining = lastRemaining;
    return out;
}
