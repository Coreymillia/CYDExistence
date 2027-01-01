#pragma once
#include <Arduino.h>
#include <time.h>
#include "config.h"

struct Settings {
    String wifiSsid;
    String wifiPass;
    String groqKey;
    String deepseekKey;        // optional paid provider key (DeepSeek)
    uint8_t provider = PROVIDER_GROQ;  // 0 = Groq, 1 = DeepSeek
    bool deepseekPeakSaver = false;    // use Groq during DeepSeek peak UTC hours
    String wakeTime;
    String sleepTime;
    String tz;
    uint16_t dailyBudget = DEF_BUDGET;
    bool demoMode = false;
    bool invertDisplay = false;
    bool colorSwap = false;    // swap red/blue channel order (RGB <-> BGR)
    uint8_t mode = MODE_CALM;  // 1 = calm text, 2 = robot face
    uint8_t bgColor = DEF_BG_COLOR;
    uint8_t textColor = DEF_TEXT_COLOR;
    bool typewriter = true;
    bool effects = true;
    uint8_t scrollSpeed = 1;   // 0 slow, 1 normal, 2 fast
    bool clock24h = false;
    bool clockSeconds = true;
    bool clockShowUtc = true;
    uint8_t sleepStyle = 2;    // 0 canned, 1 visual, 2 mix
    bool clockChime = true;    // local hourly clock chime
    bool pauseGroq = false;    // manual pause of Groq requests
    bool playback = true;      // replay older history while waiting
    uint8_t contentSource = CONTENT_CHATBOT;  // chatbot/wiki/jokes/quotes/mix/nws
    uint8_t nwsMixPerDay = DEF_NWS_MIX_PER_DAY;  // NWS uses per day in MIX
    uint8_t mixMask = DEF_MIX_MASK;  // enabled CHATBOT/WIKI/JOKES/QUOTES kinds in MIX
    bool sdEnabled = true;     // optional SD life log
    uint8_t model = 0;         // preferred Groq model index (0..GROQ_MODEL_COUNT-1)
    uint8_t modelSoftLimit = DEF_MODEL_SOFT_LIMIT;  // switch models before 429
    bool pjEnabled = false;    // PixelJoy BLE live mirror (new thoughts/chat)
    String pjAddress;          // saved PixelJoy BLE address (aa:bb:cc:dd:ee:ff)
    String pjModel;            // saved PixelJoy PID (e.g. P0AD)
    uint8_t pjColor = 0;       // 0 white,1 red,2 green,3 blue,4 cyan,5 yellow,6 orange,7 purple
    uint8_t pjSpeed = 2;       // 0 slow(12),1 normal(25),2 fast(50)
    String latitude;           // decimal degrees, empty = not set
    String longitude;

    bool configured() const {
        return wifiSsid.length() > 0 || demoMode;
    }
    bool hasGps() const {
        return latitude.length() > 0 && longitude.length() > 0;
    }
};

Settings loadSettings();
void saveSettings(const Settings& s);

// ---- time / schedule helpers ---------------------------------------------
int parseHHMM(const String& s, int defMinutes);
String formatHHMM(int minutes);
bool isAwakeAt(time_t now, int wakeMin, int sleepMin);
int secondsUntilSleep(time_t now, int wakeMin, int sleepMin);
uint32_t awakeSecondsBetween(time_t start, time_t end, int wakeMin, int sleepMin);

// Quota days are UTC days, regardless of the local timezone/schedule.
uint32_t utcDayKey(time_t now);
time_t nextUtcMidnight(time_t now);

String formatLocalTime(time_t now);
String formatUtcTime(time_t now);

// Parses a decimal number and checks range (used for GPS coordinates).
bool parseCoord(const String& s, float minVal, float maxVal, float& out);

// US timezones + UTC for the clock/schedule.
int timezoneCount();
const char* timezoneName(int idx);
const char* timezonePosix(int idx);
int timezoneIndexFromPosix(const String& tz);
