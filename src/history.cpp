#include "history.h"
#include <Preferences.h>

static HistoryEntry ram[HISTORY_MAX];
static uint8_t ramCount = 0;
static uint8_t nextSlot = 0;  // NVS ring slot for the next write

static void copyField(char* dst, size_t cap, const String& src) {
    String t = src;
    t.trim();
    strncpy(dst, t.c_str(), cap - 1);
    dst[cap - 1] = '\0';
}

static String keyFor(char prefix, uint8_t slot) {
    char k[4];
    k[0] = prefix;
    k[1] = (char)('0' + (slot / 10));
    k[2] = (char)('0' + (slot % 10));
    k[3] = '\0';
    return String(k);
}

void historyLoad() {
    ramCount = 0;
    nextSlot = 0;

    Preferences p;
    p.begin("hist", true);
    uint8_t count = p.getUChar("c", 0);
    nextSlot = p.getUChar("n", 0);
    if (count > HISTORY_MAX) count = HISTORY_MAX;
    if (nextSlot >= HISTORY_MAX) nextSlot = 0;

    for (uint8_t i = 0; i < count; i++) {
        int slot = ((int)nextSlot - 1 - (int)i) % HISTORY_MAX;
        if (slot < 0) slot += HISTORY_MAX;
        HistoryEntry e;
        e.epoch = p.getUInt(keyFor('e', slot).c_str(), 0);
        String m = p.getString(keyFor('m', slot).c_str(), "");
        String t = p.getString(keyFor('t', slot).c_str(), "");
        copyField(e.mood, sizeof(e.mood), m);
        copyField(e.text, sizeof(e.text), t);
        if (e.text[0] == '\0') break;  // tolerate a partial/corrupt write
        ram[ramCount++] = e;
    }
    p.end();
}

static void saveMeta() {
    Preferences p;
    p.begin("hist", false);
    p.putUChar("c", ramCount);
    p.putUChar("n", nextSlot);
    p.end();
}

void historyAdd(const String& text, const String& mood, uint32_t epoch) {
    if (text.length() == 0) return;

    Preferences p;
    p.begin("hist", false);
    p.putUInt(keyFor('e', nextSlot).c_str(), epoch);
    p.putString(keyFor('m', nextSlot).c_str(), mood);
    p.putString(keyFor('t', nextSlot).c_str(), text);
    p.end();

    nextSlot = (uint8_t)((nextSlot + 1) % HISTORY_MAX);

    // newest first in RAM
    for (int i = HISTORY_MAX - 1; i > 0; i--) ram[i] = ram[i - 1];
    HistoryEntry& e = ram[0];
    e.epoch = epoch;
    copyField(e.mood, sizeof(e.mood), mood);
    copyField(e.text, sizeof(e.text), text);
    if (ramCount < HISTORY_MAX) ramCount++;
    saveMeta();
}

void historyClear() {
    ramCount = 0;
    nextSlot = 0;
    saveMeta();
}

int historyCount() { return ramCount; }

const HistoryEntry* historyGet(int index) {
    if (index < 0 || index >= ramCount) return nullptr;
    return &ram[index];
}
