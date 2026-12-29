#pragma once
#include <Arduino.h>
#include "config.h"

// Persistent on-device message history (internal flash / NVS, no SD required).
// Keeps the most recent HISTORY_MAX messages, newest first in RAM.
#define HISTORY_MAX 16

struct HistoryEntry {
    uint32_t epoch;
    char mood[16];
    char text[MAX_THOUGHT_CHARS + 1];
};

void historyLoad();
void historyAdd(const String& text, const String& mood, uint32_t epoch);
void historyClear();

int historyCount();
const HistoryEntry* historyGet(int index);  // 0 = newest
