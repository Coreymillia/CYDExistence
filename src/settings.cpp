#include "settings.h"
#include "config.h"
#include <Preferences.h>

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
    s.wakeTime = p.getString("wake", DEF_WAKE);
    s.sleepTime = p.getString("sleep", DEF_SLEEP);
    s.tz = p.getString("tz", DEF_TZ);
    s.dailyBudget = p.getUShort("budget", DEF_BUDGET);
    s.demoMode = p.getBool("demo", false);
    s.invertDisplay = p.getBool("invert", false);
    s.colorSwap = p.getBool("rgbswap", false);
    s.mode = p.getUChar("mode", MODE_CALM);
    p.end();

    if (s.mode < MODE_CALM || s.mode > MODE_MAX) s.mode = MODE_CALM;
    if (s.dailyBudget < 1) s.dailyBudget = 1;
    if (s.dailyBudget > MAX_BUDGET) s.dailyBudget = MAX_BUDGET;
    // Reject malformed times early so the schedule always has usable values.
    if (parseHHMM(s.wakeTime, -1) < 0) s.wakeTime = DEF_WAKE;
    if (parseHHMM(s.sleepTime, -1) < 0) s.sleepTime = DEF_SLEEP;
    if (s.tz.length() == 0) s.tz = DEF_TZ;
    return s;
}

void saveSettings(const Settings& s) {
    Preferences p;
    p.begin(NVS_CFG, false);
    p.putString("ssid", s.wifiSsid);
    p.putString("pass", s.wifiPass);
    p.putString("key", s.groqKey);
    p.putString("wake", s.wakeTime);
    p.putString("sleep", s.sleepTime);
    p.putString("tz", s.tz);
    p.putUShort("budget", s.dailyBudget);
    p.putBool("demo", s.demoMode);
    p.putBool("invert", s.invertDisplay);
    p.putBool("rgbswap", s.colorSwap);
    p.putUChar("mode", s.mode);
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

uint32_t dayKeyFor(time_t now) {
    struct tm tmv;
    struct tm* lt = localtime(&now);
    if (!lt) return 0;
    tmv = *lt;
    return (uint32_t)(tmv.tm_year + 1900) * 10000UL +
           (uint32_t)(tmv.tm_mon + 1) * 100UL + (uint32_t)tmv.tm_mday;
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
    char buf[80];
    snprintf(buf, sizeof(buf), "%d:%02d %s, %s %s %d", hour12, lt->tm_min,
             ampm, DAYS[lt->tm_wday % 7], MONTHS[lt->tm_mon % 12],
             lt->tm_mday);
    return String(buf);
}
