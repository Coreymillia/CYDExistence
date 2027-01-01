#include "settings.h"
#include "config.h"
#include <Preferences.h>
#include <stdlib.h>
#include <math.h>

Settings loadSettings() {
    Settings s;
    s.wakeTime = DEF_WAKE;
    s.sleepTime = DEF_SLEEP;
    s.tz = DEF_TZ;
    s.dailyBudget = DEF_BUDGET;

    Preferences p;
    p.begin(NVS_CFG, true);
    s.wifiSsid = p.getString("ssid", "");
    s.wifiPass = p.getString("pass", "");
    s.groqKey = p.getString("key", "");
    s.deepseekKey = p.getString("dskey", "");
    s.provider = p.getUChar("prov", PROVIDER_GROQ);
    s.deepseekPeakSaver = p.getBool("dssave", false);
    s.wakeTime = p.getString("wake", DEF_WAKE);
    s.sleepTime = p.getString("sleep", DEF_SLEEP);
    s.tz = p.getString("tz", DEF_TZ);
    s.dailyBudget = p.getUShort("budget", DEF_BUDGET);
    uint8_t budgetRev = p.getUChar("brev", 0);
    s.demoMode = p.getBool("demo", false);
    s.invertDisplay = p.getBool("invert", false);
    s.colorSwap = p.getBool("rgbswap", false);
    s.mode = p.getUChar("mode", MODE_CALM);
    s.bgColor = p.getUChar("bg", DEF_BG_COLOR);
    s.textColor = p.getUChar("txt", DEF_TEXT_COLOR);
    s.typewriter = p.getBool("typew", true);
    s.effects = p.getBool("fx", true);
    s.scrollSpeed = p.getUChar("scroll", 1);
    s.clock24h = p.getBool("clk24", false);
    s.clockSeconds = p.getBool("clksec", true);
    s.clockShowUtc = p.getBool("clkutc", true);
    s.sleepStyle = p.getUChar("sleepst", 2);
    s.clockChime = p.getBool("chime", true);
    s.pauseGroq = p.getBool("pauseG", false);
    s.playback = p.getBool("play", true);
    s.contentSource = p.getUChar("src", CONTENT_CHATBOT);
    s.nwsMixPerDay = p.getUChar("nws", DEF_NWS_MIX_PER_DAY);
    s.mixMask = p.getUChar("mixm", DEF_MIX_MASK);
    s.sdEnabled = p.getBool("sd", true);
    s.model = p.getUChar("mdl", 0);
    s.modelSoftLimit = p.getUChar("mcap", DEF_MODEL_SOFT_LIMIT);
    s.pjEnabled = p.getBool("pjen", false);
    s.pjAddress = p.getString("pjaddr", "");
    s.pjModel = p.getString("pjmdl", "");
    s.pjColor = p.getUChar("pjcol", 0);
    s.pjSpeed = p.getUChar("pjspd", 2);
    s.latitude = p.getString("lat", "");
    s.longitude = p.getString("lon", "");
    p.end();

    if (s.mode < MODE_CALM || s.mode > MODE_MAX) s.mode = MODE_CALM;
    if (s.bgColor >= 6) s.bgColor = DEF_BG_COLOR;
    if (s.textColor >= 8) s.textColor = DEF_TEXT_COLOR;
    if (s.scrollSpeed > 2) s.scrollSpeed = 1;
    if (s.sleepStyle > 2) s.sleepStyle = 2;
    if (s.contentSource >= CONTENT_SOURCE_COUNT) s.contentSource = CONTENT_CHATBOT;
    if (s.nwsMixPerDay > MAX_NWS_MIX_PER_DAY)
        s.nwsMixPerDay = DEF_NWS_MIX_PER_DAY;
    s.mixMask &= 0x0F;
    if (s.provider >= PROVIDER_COUNT) s.provider = PROVIDER_GROQ;
    if (s.model >= GROQ_MODEL_COUNT) s.model = 0;
    if (s.modelSoftLimit < MIN_MODEL_SOFT_LIMIT ||
        s.modelSoftLimit > MAX_MODEL_SOFT_LIMIT)
        s.modelSoftLimit = DEF_MODEL_SOFT_LIMIT;
    if (s.pjColor > 7) s.pjColor = 0;
    if (s.pjSpeed > 2) s.pjSpeed = 2;
    s.pjAddress.trim();
    s.pjModel.trim();
    s.pjModel.toUpperCase();
    bool budgetMigrated = false;
    if (budgetRev < 2) {
        // Version 1 raised the software cap from 75 to 100 (one model).
        // Version 2 uses three free models (100 each) -> 300/day software cap.
        if (budgetRev < 1 && s.dailyBudget == 75) s.dailyBudget = 100;
        if (s.dailyBudget == 100) s.dailyBudget = DEF_BUDGET;
        budgetMigrated = true;
    }
    if (s.dailyBudget < 1) s.dailyBudget = 1;
    if (s.dailyBudget > MAX_BUDGET) s.dailyBudget = MAX_BUDGET;
    if (parseHHMM(s.wakeTime, -1) < 0) s.wakeTime = DEF_WAKE;
    if (parseHHMM(s.sleepTime, -1) < 0) s.sleepTime = DEF_SLEEP;
    if (s.tz.length() == 0) s.tz = DEF_TZ;
    float tmp;
    if (s.latitude.length() && !parseCoord(s.latitude, -90.0f, 90.0f, tmp))
        s.latitude = "";
    if (s.longitude.length() && !parseCoord(s.longitude, -180.0f, 180.0f, tmp))
        s.longitude = "";
    if (budgetMigrated) saveSettings(s);
    return s;
}

void saveSettings(const Settings& s) {
    Preferences p;
    p.begin(NVS_CFG, false);
    p.putString("ssid", s.wifiSsid);
    p.putString("pass", s.wifiPass);
    p.putString("key", s.groqKey);
    p.putString("dskey", s.deepseekKey);
    p.putUChar("prov", s.provider);
    p.putBool("dssave", s.deepseekPeakSaver);
    p.putString("wake", s.wakeTime);
    p.putString("sleep", s.sleepTime);
    p.putString("tz", s.tz);
    p.putUShort("budget", s.dailyBudget);
    p.putUChar("brev", 2);
    p.putBool("demo", s.demoMode);
    p.putBool("invert", s.invertDisplay);
    p.putBool("rgbswap", s.colorSwap);
    p.putUChar("mode", s.mode);
    p.putUChar("bg", s.bgColor);
    p.putUChar("txt", s.textColor);
    p.putBool("typew", s.typewriter);
    p.putBool("fx", s.effects);
    p.putUChar("scroll", s.scrollSpeed);
    p.putBool("clk24", s.clock24h);
    p.putBool("clksec", s.clockSeconds);
    p.putBool("clkutc", s.clockShowUtc);
    p.putUChar("sleepst", s.sleepStyle);
    p.putBool("chime", s.clockChime);
    p.putBool("pauseG", s.pauseGroq);
    p.putBool("play", s.playback);
    p.putUChar("src", s.contentSource);
    p.putUChar("nws", s.nwsMixPerDay);
    p.putUChar("mixm", s.mixMask);
    p.putBool("sd", s.sdEnabled);
    p.putUChar("mdl", s.model);
    p.putUChar("mcap", s.modelSoftLimit);
    p.putBool("pjen", s.pjEnabled);
    p.putString("pjaddr", s.pjAddress);
    p.putString("pjmdl", s.pjModel);
    p.putUChar("pjcol", s.pjColor);
    p.putUChar("pjspd", s.pjSpeed);
    p.putString("lat", s.latitude);
    p.putString("lon", s.longitude);
    p.end();
}

int parseHHMM(const String& s, int defMinutes) {
    int colon = s.indexOf(':');
    if (colon <= 0) return defMinutes;
    String hs = s.substring(0, colon);
    String ms = s.substring(colon + 1);
    hs.trim();
    ms.trim();
    if (hs.length() == 0 || ms.length() == 0) return defMinutes;
    for (unsigned i = 0; i < hs.length(); i++)
        if (!isDigit(hs[i])) return defMinutes;
    for (unsigned i = 0; i < ms.length(); i++)
        if (!isDigit(ms[i])) return defMinutes;
    int h = hs.toInt();
    int m = ms.toInt();
    if (h < 0 || h > 23 || m < 0 || m > 59) return defMinutes;
    return h * 60 + m;
}

String formatHHMM(int minutes) {
    minutes %= 1440;
    if (minutes < 0) minutes += 1440;
    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", minutes / 60, minutes % 60);
    return String(buf);
}

static int minuteOfDay(time_t now, int* secOut = nullptr) {
    struct tm* lt = localtime(&now);
    if (!lt) return 0;
    if (secOut) *secOut = lt->tm_sec;
    return lt->tm_hour * 60 + lt->tm_min;
}

bool isAwakeAt(time_t now, int wakeMin, int sleepMin) {
    if (wakeMin == sleepMin) return true;  // same time = always awake
    int m = minuteOfDay(now);
    if (wakeMin < sleepMin) return m >= wakeMin && m < sleepMin;
    return m >= wakeMin || m < sleepMin;   // window crosses midnight
}

int secondsUntilSleep(time_t now, int wakeMin, int sleepMin) {
    if (wakeMin == sleepMin) return 86400;
    int sec = 0;
    int m = minuteOfDay(now, &sec);
    int remainingMin;
    if (wakeMin < sleepMin) {
        if (m < wakeMin || m >= sleepMin) return 0;
        remainingMin = sleepMin - m;
    } else {
        if (m >= sleepMin && m < wakeMin) return 0;
        remainingMin = (m >= wakeMin) ? (1440 - m + sleepMin) : (sleepMin - m);
    }
    int s = remainingMin * 60 - sec;
    return s < 0 ? 0 : s;
}

uint32_t awakeSecondsBetween(time_t start, time_t end, int wakeMin, int sleepMin) {
    if (end <= start) return 0;
    uint32_t total = 0;
    time_t t = start;
    while (t < end) {
        time_t next = t + 60;
        if (next > end) next = end;
        if (isAwakeAt(t, wakeMin, sleepMin)) {
            total += (uint32_t)(next - t);
        }
        t = next;
    }
    return total;
}

uint32_t utcDayKey(time_t now) {
    if (now <= 0) return 0;
    return (uint32_t)(now / 86400);
}

time_t nextUtcMidnight(time_t now) {
    return (time_t)((now / 86400 + 1) * 86400);
}

String formatLocalTime(time_t now) {
    static const char* DAYS[] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                                 "Thursday", "Friday", "Saturday"};
    static const char* MONTHS[] = {"January", "February", "March", "April",
                                   "May", "June", "July", "August",
                                   "September", "October", "November", "December"};
    struct tm* lt = localtime(&now);
    if (!lt) return "";
    int hour12 = lt->tm_hour % 12;
    if (hour12 == 0) hour12 = 12;
    const char* ampm = lt->tm_hour < 12 ? "AM" : "PM";
    char buf[90];
    snprintf(buf, sizeof(buf), "%d:%02d %s, %s, %s %d, %d", hour12, lt->tm_min,
             ampm, DAYS[lt->tm_wday % 7], MONTHS[lt->tm_mon % 12],
             lt->tm_mday, lt->tm_year + 1900);
    return String(buf);
}

String formatUtcTime(time_t now) {
    struct tm* gt = gmtime(&now);
    if (!gt) return "";
    char buf[32];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d UTC",
             gt->tm_year + 1900, gt->tm_mon + 1, gt->tm_mday, gt->tm_hour,
             gt->tm_min);
    return String(buf);
}

struct TzEntry {
    const char* name;
    const char* posix;
};

static const TzEntry TZ_ENTRIES[] = {
    {"EASTERN", "EST5EDT,M3.2.0,M11.1.0"},
    {"CENTRAL", "CST6CDT,M3.2.0,M11.1.0"},
    {"MOUNTAIN", "MST7MDT,M3.2.0,M11.1.0"},
    {"ARIZONA", "MST7"},
    {"PACIFIC", "PST8PDT,M3.2.0,M11.1.0"},
    {"ALASKA", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"HAWAII", "HST10"},
    {"UTC", "UTC0"},
};
static const int TZ_ENTRY_COUNT = sizeof(TZ_ENTRIES) / sizeof(TZ_ENTRIES[0]);

int timezoneCount() { return TZ_ENTRY_COUNT; }

const char* timezoneName(int idx) {
    if (idx < 0 || idx >= TZ_ENTRY_COUNT) idx = 0;
    return TZ_ENTRIES[idx].name;
}

const char* timezonePosix(int idx) {
    if (idx < 0 || idx >= TZ_ENTRY_COUNT) idx = 0;
    return TZ_ENTRIES[idx].posix;
}

int timezoneIndexFromPosix(const String& tz) {
    for (int i = 0; i < TZ_ENTRY_COUNT; i++) {
        if (tz == TZ_ENTRIES[i].posix) return i;
    }
    return 0;
}

bool parseCoord(const String& s, float minVal, float maxVal, float& out) {
    String t = s;
    t.trim();
    if (t.length() == 0 || t.length() > 15) return false;
    bool hasDigit = false;
    for (unsigned i = 0; i < t.length(); i++) {
        char c = t.charAt(i);
        if (isDigit(c)) hasDigit = true;
    }
    if (!hasDigit) return false;
    char* end = nullptr;
    float v = strtof(t.c_str(), &end);
    if (!end || *end != '\0') return false;
    if (!isfinite(v)) return false;
    if (v < minVal || v > maxVal) return false;
    out = v;
    return true;
}
