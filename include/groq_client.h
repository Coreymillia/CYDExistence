#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <time.h>
#include "settings.h"

// Free Groq models used by the device. Each has its own free-tier request
// quota; requests start at the preferred model and fail over when a model
// reaches the soft switch cap or returns HTTP 429.

struct GroqReply {
    bool ok = false;
    int httpCode = 0;
    int modelIndex = -1;
    String modelName;
    String content;
    String finishReason;
    String error;
    uint32_t totalTokens = 0;
    uint32_t promptTokens = 0;
    uint32_t completionTokens = 0;
    int maxCompletion = 0;
    int quotaLimit = -1;
    int quotaRemaining = -1;
};

const char* groqModelName(int idx);   // short label for serial/status
const char* groqModelLabel(int idx);  // uppercase label for settings UI
const char* groqModelTag(int idx);    // short header tag (20B / 120B / QWEN)
const char* groqModelId(int idx);     // Groq API model id

// Provider helpers (Groq free tier or optional paid DeepSeek Flash).
const char* providerName(uint8_t provider);  // "GROQ" / "DEEPSEEK"
bool isDeepSeekPeak(time_t now);             // 01-04 / 06-10 UTC weekdays
uint8_t effectiveProvider(const Settings& s); // applies DeepSeek peak saver
bool llmHasKey(const Settings& s);
uint16_t deepseekTotalUsed();
uint16_t llmTotalUsed(const Settings& s);
bool llmQuotaHasCapacity(const Settings& s);

// Per-model quota persistence in NVS namespace "quota", key "gm".
void groqQuotaLoad();
void groqQuotaSave();
bool groqQuotaTick(time_t now);   // true if any model reset/changed
void groqQuotaReset();
uint16_t groqModelUsed(int idx);
uint16_t groqModelLimit(int idx);
uint32_t groqModelResetAt(int idx);
uint16_t groqTotalUsed();
uint16_t groqTotalCapacity(uint8_t softLimit = 0);
uint16_t groqTotalHeadroom(uint8_t softLimit = 0);
bool groqQuotaHasCapacity(uint8_t softLimit = 0);
bool groqProbeDue(uint8_t softLimit = 0);
int groqDisplayModelIndex(uint8_t preferred, uint8_t softLimit);
uint32_t groqNextResetEpoch(time_t now, uint8_t softLimit = 0);

// Sends a chat-completions request. `req` must already contain "messages"
// (and optional "temperature"). The helper fills model/reasoning/completion
// limits, applies Groq's x-ratelimit headers to per-model quota, and retries
// the next eligible model when a model answers HTTP 429.
GroqReply groqComplete(const Settings& s, JsonDocument& req, size_t promptChars,
                       int maxCompletion);
