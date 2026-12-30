#pragma once
#include <Arduino.h>
#include <time.h>
#include "config.h"

struct Memory {
    uint32_t birthEpoch = 0;
    uint32_t bootCount = 0;
    uint32_t lastThoughtEpoch = 0;
    uint32_t totalThoughts = 0;

    char mood[24] = "";
    char lastCategory[16] = "";

    // newest first
    char last[RECENT_THOUGHTS][MAX_THOUGHT_CHARS + 1];
    uint8_t lastCount = 0;

    char wonders[MAX_WONDERS][MAX_WONDER_CHARS + 1];
    uint32_t wonderAt[MAX_WONDERS] = {};  // totalThoughts when added
    uint8_t wonderCount = 0;

    // daily Groq attempt budget
    uint32_t dayKey = 0;
    uint16_t dayCount = 0;
    uint32_t quotaEpoch = 0;  // UTC epoch of last quota save

    // screen touches seen since the last thought (a faint sense of contact)
    uint32_t pendingTouches = 0;
};

// Loads from NVS, increments bootCount, and writes it back immediately so a
// boot loop is visible in the persisted state.
void memoryLoad(Memory& m);
void memorySave(const Memory& m);
void memoryReset(Memory& m);
void memoryResetQuota(Memory& m);

// Appends a thought (newest first), updates mood, adds an optional wonder,
// clears pending touches, and saves.
void memoryAddThought(Memory& m, const String& thought, const String& mood,
                      const String& wonder, time_t now);
