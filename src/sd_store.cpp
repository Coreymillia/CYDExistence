// Optional SD card support for CYD-Existence.
//
// CYD original SD slot: CS 5, SCK 18, MISO 19, MOSI 23 on a dedicated HSPI
// bus (display/touch use VSPI on their own pins). The card is entirely
// optional: mount failures, removed cards and reinsertion never crash; log
// writes simply stop until the card comes back, then resume with a gap.

#include "sd_store.h"
#include "config.h"
#include <SPI.h>
#include <SD.h>

static SPIClass sdSpi(HSPI);
static bool sdBusBegun = false;
static bool sdMounted = false;
static bool sdEnabled = true;
static bool sdAbsentLogged = false;
static uint32_t sdNextMountTry = 0;
static const uint32_t SD_RETRY_MS = 120000UL;
static const char* SD_LOG_PATH = "/life.log";

struct LifeEntry {
    uint32_t epoch;
    char type[10];
    char a[90];
    char b[181];
};
static LifeEntry sdRecent[4];
static uint8_t sdRecentCount = 0;

static void copyClean(char* dst, size_t cap, const String& src, int maxLen) {
    String s;
    s.reserve(src.length());
    for (unsigned i = 0; i < src.length(); i++) {
        unsigned char uc = (unsigned char)src.charAt(i);
        if (uc >= 127 || uc < 32 || uc == '\t' || uc == '\n' ||
            uc == '\r') {
            if ((uc == '\n' || uc == '\r' || uc == '\t') && s.length() &&
                s.charAt(s.length() - 1) != ' ')
                s += ' ';
            continue;
        }
        s += (char)uc;
    }
    s.trim();
    if (maxLen > 0 && (int)s.length() > maxLen) s = s.substring(0, maxLen);
    strncpy(dst, s.c_str(), cap - 1);
    dst[cap - 1] = '\0';
}

static void addRecent(uint32_t epoch, const char* type, const String& a,
                      const String& b) {
    if (sdRecentCount >= 4) {
        for (int i = 1; i < 4; i++) sdRecent[i - 1] = sdRecent[i];
        sdRecentCount = 3;
    }
    LifeEntry& e = sdRecent[sdRecentCount++];
    e.epoch = epoch;
    copyClean(e.type, sizeof(e.type), String(type), 9);
    copyClean(e.a, sizeof(e.a), a, 80);
    copyClean(e.b, sizeof(e.b), b, 170);
}

static void parseLogLine(const String& line) {
    if (line.length() < 3) return;
    int p1 = line.indexOf('\t');
    if (p1 <= 0) return;
    int p2 = line.indexOf('\t', p1 + 1);
    if (p2 < 0) return;
    int p3 = line.indexOf('\t', p2 + 1);
    String es = line.substring(0, p1);
    String type = line.substring(p1 + 1, p2);
    String a = line.substring(p2 + 1, p3 < 0 ? line.length() : p3);
    String b = p3 < 0 ? String("") : line.substring(p3 + 1);
    uint32_t ep = (uint32_t)strtoul(es.c_str(), nullptr, 10);
    addRecent(ep, type.c_str(), a, b);
}

static void loadRecentFromCard() {
    sdRecentCount = 0;
    if (!sdMounted) return;
    File f = SD.open(SD_LOG_PATH, FILE_READ);
    if (!f) return;
    size_t sz = f.size();
    bool tailStart = false;
    if (sz > 4096) {
        f.seek(sz - 4096);
        tailStart = true;
    }
    String data = f.readString();
    f.close();
    int pos = 0;
    if (tailStart) {
        int nl = data.indexOf('\n');
        pos = nl >= 0 ? nl + 1 : data.length();
    }
    while (pos < (int)data.length()) {
        int nl = data.indexOf('\n', pos);
        String line = nl < 0 ? data.substring(pos) : data.substring(pos, nl);
        line.trim();
        if (line.length()) parseLogLine(line);
        if (nl < 0) break;
        pos = nl + 1;
    }
}

static bool tryMount() {
    if (!sdEnabled) return false;
    if (!sdBusBegun) {
        sdSpi.begin(18, 19, 23, 5);  // SCK, MISO, MOSI, CS
        sdBusBegun = true;
    }
    if (!SD.begin(5, sdSpi, 4000000, "/sd", 1)) {
        SD.end();
        sdMounted = false;
        return false;
    }
    sdMounted = true;
    sdAbsentLogged = false;
    loadRecentFromCard();
    Serial.printf("[sd] mounted: %llu MB, %u recent log entries\n",
                  (unsigned long long)(SD.cardSize() >> 20),
                  (unsigned)sdRecentCount);
    return true;
}

static void markLost(const char* reason) {
    sdMounted = false;
    SD.end();
    sdNextMountTry = millis() + SD_RETRY_MS;
    Serial.printf("[sd] card lost (%s); continuing without SD\n", reason);
}

void sdSetEnabled(bool on) {
    if (on == sdEnabled) return;
    sdEnabled = on;
    if (!on) {
        if (sdMounted) SD.end();
        sdMounted = false;
        sdRecentCount = 0;
        Serial.println("[sd] disabled in settings");
    } else {
        sdAbsentLogged = false;
        sdNextMountTry = millis();
        Serial.println("[sd] enabled in settings");
    }
}

void sdInit() {
    if (!sdEnabled) return;
    sdNextMountTry = millis();
    if (!tryMount()) {
        sdNextMountTry = millis() + SD_RETRY_MS;
        if (!sdAbsentLogged) {
            sdAbsentLogged = true;
            Serial.println("[sd] no card (optional); continuing without SD");
        }
    }
}

void sdTick() {
    if (!sdEnabled || sdMounted) return;
    uint32_t now = millis();
    if ((int32_t)(now - sdNextMountTry) < 0) return;
    sdNextMountTry = now + SD_RETRY_MS;
    if (!tryMount() && !sdAbsentLogged) {
        sdAbsentLogged = true;
        Serial.println("[sd] still no card (optional)");
    }
}

bool sdReady() { return sdEnabled && sdMounted; }

bool sdLogEvent(const char* type, const String& field1, const String& field2,
                uint32_t epoch) {
    if (!sdEnabled) return false;
    if (!sdMounted) {
        if ((int32_t)(millis() - sdNextMountTry) >= 0) sdTick();
        if (!sdMounted) return false;
    }
    if (epoch == 0) {
        time_t now = time(nullptr);
        if (now > 1700000000) epoch = (uint32_t)now;
    }
    String a, b;
    a.reserve(field1.length());
    b.reserve(field2.length());
    for (unsigned i = 0; i < field1.length(); i++) {
        char c = field1.charAt(i);
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        if ((unsigned char)c >= 32 && (unsigned char)c < 127) a += c;
    }
    for (unsigned i = 0; i < field2.length(); i++) {
        char c = field2.charAt(i);
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        if ((unsigned char)c >= 32 && (unsigned char)c < 127) b += c;
    }
    if (a.length() > 180) a = a.substring(0, 180);
    if (b.length() > 300) b = b.substring(0, 300);
    String line = String((unsigned long)epoch) + "\t" + type + "\t" + a +
                  "\t" + b + "\n";
    File f = SD.open(SD_LOG_PATH, FILE_APPEND);
    if (!f) {
        markLost("open");
        return false;
    }
    size_t n = f.print(line);
    f.close();
    if (n == 0) {
        markLost("write");
        return false;
    }
    addRecent(epoch, type, a, b);
    return true;
}

static String epochUtc(uint32_t ep) {
    if (ep <= 1700000000UL) return String("time unknown");
    time_t t = (time_t)ep;
    struct tm tmv;
    struct tm* g = gmtime(&t);
    if (!g) return String("time unknown");
    tmv = *g;
    char buf[24];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d UTC",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour,
             tmv.tm_min);
    return String(buf);
}

String sdLifeContext() {
    if (!sdEnabled || sdRecentCount == 0) return "";
    int start = sdRecentCount > 3 ? sdRecentCount - 3 : 0;
    String s;
    s.reserve(700);
    s += "\nRecent timestamped life log entries (UTC):\n";
    for (int i = start; i < sdRecentCount; i++) {
        const LifeEntry& e = sdRecent[i];
        s += "- ";
        s += epochUtc(e.epoch);
        s += " ";
        s += e.type;
        if (strcmp(e.type, "CHAT") == 0) {
            s += ": they said \"";
            s += String(e.a).substring(0, 90);
            s += "\"; you replied \"";
            s += String(e.b).substring(0, 140);
            s += "\"\n";
        } else if (strcmp(e.type, "THOUGHT") == 0) {
            s += " (mood ";
            s += e.a;
            s += "): \"";
            s += String(e.b).substring(0, 150);
            s += "\"\n";
        } else {
            s += ": ";
            s += String(e.a).substring(0, 80);
            if (e.b[0]) {
                s += " ";
                s += String(e.b).substring(0, 110);
            }
            s += "\n";
        }
    }
    s += "You may use these timestamps and memories to reflect on how long you "
         "have been alive and what you said before; do not mention SD cards or "
         "files.\n";
    return s;
}

String sdStatus() {
    if (!sdEnabled) return "disabled in settings";
    if (!sdMounted) return "not mounted (optional)";
    char buf[64];
    snprintf(buf, sizeof(buf), "mounted (%u recent log entries)",
             (unsigned)sdRecentCount);
    return String(buf);
}
