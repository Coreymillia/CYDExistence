#include <stdlib.h>
#include "history.h"
#include <Preferences.h>

// History lives in NVS namespace "hist". New compact format: one key per slot
// ("h00".."h11") holding "epoch|mood|text", plus meta keys "c" (count) and
// "n" (next slot). Older firmware used three keys per slot (e00/m00/t00);
// historyLoad migrates those automatically and frees the extra keys.
static HistoryEntry ram[HISTORY_MAX];
static uint8_t ramCount = 0;
static uint8_t nextSlot = 0;  // NVS ring slot for the next write
static const uint8_t LEGACY_SLOTS = 16;
static HistoryEntry loaded[LEGACY_SLOTS];
static uint32_t loadedEpoch[LEGACY_SLOTS];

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

static bool parseCompact(const String& raw, HistoryEntry& e) {
    int p1 = raw.indexOf('|');
    if (p1 <= 0) return false;
    int p2 = raw.indexOf('|', p1 + 1);
    if (p2 < 0) return false;
    e.epoch = (uint32_t)strtoul(raw.substring(0, p1).c_str(), nullptr, 10);
    copyField(e.mood, sizeof(e.mood), raw.substring(p1 + 1, p2));
    copyField(e.text, sizeof(e.text), raw.substring(p2 + 1));
    return e.text[0] != '\0';
}

static bool readSlot(Preferences& p, uint8_t slot, HistoryEntry& e,
                     bool& wasLegacy) {
    wasLegacy = false;
    String raw = p.getString(keyFor('h', slot).c_str(), "");
    if (raw.length() && parseCompact(raw, e)) return true;
    String text = p.getString(keyFor('t', slot).c_str(), "");
    if (text.length() == 0) return false;
    e.epoch = p.getUInt(keyFor('e', slot).c_str(), 0);
    copyField(e.mood, sizeof(e.mood),
              p.getString(keyFor('m', slot).c_str(), ""));
    copyField(e.text, sizeof(e.text), text);
    wasLegacy = true;
    return e.text[0] != '\0';
}

static void migrateToCompact(uint8_t count) {
    // We already hold the loaded newest-first entries in loaded[0..count-1].
    Preferences p;
    p.begin("hist", false);
    p.clear();
    for (uint8_t i = 0; i < count; i++) {
        uint8_t slot = (uint8_t)((count - 1 - i) % HISTORY_MAX);
        String raw = String((unsigned long)loaded[i].epoch);
        raw += '|';
        raw += loaded[i].mood;
        raw += '|';
        raw += loaded[i].text;
        if (p.putString(keyFor('h', slot).c_str(), raw) == 0) {
            Serial.printf("[hist] WARN migration write failed slot %u\n", slot);
        }
    }
    p.putUChar("c", count);
    p.putUChar("n", count % HISTORY_MAX);
    p.end();
    nextSlot = (uint8_t)(count % HISTORY_MAX);
    Serial.printf("[hist] migrated %u entries to compact NVS format\n", count);
}

void historyLoad() {
    ramCount = 0;
    nextSlot = 0;

    Preferences p;
    p.begin("hist", true);
    uint8_t count = p.getUChar("c", 0);
    uint8_t oldNext = p.getUChar("n", 0);
    if (count > LEGACY_SLOTS) count = LEGACY_SLOTS;
    if (oldNext >= LEGACY_SLOTS) oldNext = 0;

    bool anyLegacy = false;
    bool oldFormat = count > HISTORY_MAX || oldNext >= HISTORY_MAX;
    for (uint8_t s = HISTORY_MAX; s < LEGACY_SLOTS; s++) {
        if (p.isKey(keyFor('h', s).c_str())) oldFormat = true;
    }
    for (uint8_t s = 0; s < LEGACY_SLOTS; s++) {
        if (p.isKey(keyFor('e', s).c_str()) ||
            p.isKey(keyFor('m', s).c_str()) ||
            p.isKey(keyFor('t', s).c_str())) {
            anyLegacy = true;
            oldFormat = true;
            break;
        }
    }

    uint8_t nLoaded = 0;
    if (count > 0) {
        for (uint8_t i = 0; i < count; i++) {
            int slot = ((int)oldNext - 1 - (int)i) % LEGACY_SLOTS;
            if (slot < 0) slot += LEGACY_SLOTS;
            HistoryEntry e;
            bool leg = false;
            if (readSlot(p, (uint8_t)slot, e, leg)) {
                loaded[nLoaded] = e;
                loadedEpoch[nLoaded] = e.epoch;
                nLoaded++;
                if (leg) anyLegacy = true;
            }
        }
    }

    if (nLoaded == 0) {
        // Meta missing/corrupt or old historyClear only zeroed the count:
        // recover any intact slot entries and order by epoch.
        for (uint8_t slot = 0; slot < LEGACY_SLOTS; slot++) {
            HistoryEntry e;
            bool leg = false;
            if (!readSlot(p, slot, e, leg)) continue;
            loaded[nLoaded] = e;
            loadedEpoch[nLoaded] = e.epoch;
            nLoaded++;
            if (leg) anyLegacy = true;
        }
        // Simple insertion sort, newest first.
        for (uint8_t i = 1; i < nLoaded; i++) {
            HistoryEntry e = loaded[i];
            uint32_t ep = loadedEpoch[i];
            int j = (int)i - 1;
            while (j >= 0 && loadedEpoch[j] < ep) {
                loaded[j + 1] = loaded[j];
                loadedEpoch[j + 1] = loadedEpoch[j];
                j--;
            }
            loaded[j + 1] = e;
            loadedEpoch[j + 1] = ep;
        }
        nextSlot = (uint8_t)(nLoaded % HISTORY_MAX);
        oldFormat = true;
        Serial.printf("[hist] recovered %u entries from intact slots\n",
                      nLoaded);
    }
    p.end();

    if (nLoaded > HISTORY_MAX) nLoaded = HISTORY_MAX;
    if (oldFormat && nLoaded > 0) {
        migrateToCompact(nLoaded);
    } else if (oldFormat && nLoaded == 0) {
        Preferences w;
        w.begin("hist", false);
        w.clear();
        w.putUChar("c", 0);
        w.putUChar("n", 0);
        w.end();
        nextSlot = 0;
        Serial.println("[hist] cleared stale history keys");
    } else {
        nextSlot = oldNext < HISTORY_MAX ? oldNext : 0;
        if (anyLegacy) {
            Preferences w;
            w.begin("hist", false);
            for (uint8_t s = 0; s < LEGACY_SLOTS; s++) {
                w.remove(keyFor('e', s).c_str());
                w.remove(keyFor('m', s).c_str());
                w.remove(keyFor('t', s).c_str());
                if (s >= HISTORY_MAX) w.remove(keyFor('h', s).c_str());
            }
            w.end();
        }
    }

    for (uint8_t i = 0; i < nLoaded && i < HISTORY_MAX; i++)
        ram[ramCount++] = loaded[i];
    if (ramCount > 0)
        Serial.printf("[hist] loaded %u entries\n", ramCount);
}

static void saveMeta() {
    Preferences p;
    p.begin("hist", false);
    size_t a = p.putUChar("c", ramCount);
    size_t b = p.putUChar("n", nextSlot);
    if (a == 0 || b == 0) Serial.println("[hist] WARN meta save failed");
    p.end();
}

void historyAdd(const String& text, const String& mood, uint32_t epoch) {
    if (text.length() == 0) return;

    Preferences p;
    p.begin("hist", false);
    String raw = String((unsigned long)epoch);
    raw += '|';
    raw += mood;
    raw += '|';
    raw += text;
    String key = keyFor('h', nextSlot);
    size_t wrote = p.putString(key.c_str(), raw);
    if (wrote == 0) {
        Serial.printf("[hist] WARN save failed (slot %u, len %u)\n", nextSlot,
                      (unsigned)raw.length());
    }
    // Drop any leftover legacy keys for this slot to reclaim NVS space.
    p.remove(keyFor('e', nextSlot).c_str());
    p.remove(keyFor('m', nextSlot).c_str());
    p.remove(keyFor('t', nextSlot).c_str());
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
    Preferences p;
    p.begin("hist", false);
    p.clear();
    p.putUChar("c", 0);
    p.putUChar("n", 0);
    p.end();
}

int historyCount() { return ramCount; }

const HistoryEntry* historyGet(int index) {
    if (index < 0 || index >= ramCount) return nullptr;
    return &ram[index];
}
