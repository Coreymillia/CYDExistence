#pragma once
#include <Arduino.h>
#include <time.h>
#include "settings.h"
#include "memory.h"

struct BrainReply {
    bool ok = false;
    String thought;
    String mood;
    String wonder;
    int httpCode = 0;
    String error;
    uint32_t totalTokens = 0;
    int quotaLimit = -1;
    int quotaRemaining = -1;
};

// Picks the next thought angle, avoiding an immediate repeat, and records it
// in m.lastCategory.
String pickCategory(Memory& m);

// Builds the full prompt. Exposed so `prompt` on the serial console can show
// exactly what would be sent.
String buildPrompt(const Settings& s, const Memory& m, const String& category,
                   time_t now, bool timeValid, uint32_t uptimeMs, bool firstOfBoot,
                   int rssi, uint32_t freeHeap, bool wifiConnected,
                   const String& weatherLine, const String& questionLine,
                   const String& contentPrompt = "",
                   uint8_t contentKind = CONTENT_CHATBOT);

// Calls Groq (or produces a mock thought in demo mode).
BrainReply think(const Settings& s, const Memory& m, const String& category,
                 time_t now, bool timeValid, uint32_t uptimeMs, bool firstOfBoot,
                 int rssi, uint32_t freeHeap, bool wifiConnected,
                 const String& weatherLine, const String& questionLine,
                 const String& contentPrompt = "",
                 uint8_t contentKind = CONTENT_CHATBOT);

// Sleep-time canned messages (display only; never sent to Groq or saved).
int sleepCannedCount();
void getSleepCanned(int index, String& text, String& mood);
