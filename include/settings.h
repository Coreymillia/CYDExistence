#pragma once
#include <Arduino.h>
#include <time.h>
#include "config.h"

struct Settings {
    String wifiSsid;
    String wifiPass;
    String groqKey;
    String wakeTime;
    String sleepTime;
    String tz;
    uint16_t dailyBudget = DEF_BUDGET;
    bool demoMode = false;
    bool invertDisplay = false;

    bool configured() const {
        return wifiSsid.length() > 0 || demoMode;
    }
};

Settings loadSettings();
void saveSettings(const Settings& s);

// ---- time / schedule helpers ---------------------------------------------
int parseHHMM(const String& s, int defMinutes);
bool isAwakeAt(time_t now, int wakeMin, int sleepMin);
int secondsUntilSleep(time_t now, int wakeMin, int sleepMin);
uint32_t dayKeyFor(time_t now);
String formatLocalTime(time_t now);
