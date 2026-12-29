#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <stdlib.h>
#include "config.h"
#include "settings.h"
#include "memory.h"
#include "display.h"
#include "brain.h"
#include "touch_sense.h"
#include "portal.h"
#include "weather.h"
#include "history.h"
#include "screensaver.h"

static Settings settings;
static Memory mem;

static uint32_t bootMs = 0;
static uint32_t lastNtpTry = 0;
static uint32_t lastWifiTry = 0;
static uint32_t nextThoughtAt = 0;
static uint32_t nextCannedAt = 0;
static uint32_t lastThoughtShownAt = 0;
static uint32_t wakeOverrideUntil = 0;
static uint8_t currentBacklight = 255;

static bool timeValid = false;
static time_t cachedEpoch = 0;
static bool asleep = false;
static bool firstThoughtThisBoot = true;
static bool forceThink = false;
static bool wifiWarned = false;
static int wakeMin = 8 * 60;
static int sleepMin = 23 * 60;

// ---- UI state --------------------------------------------------------------
static int currentMode = MODE_CALM;
static bool settingsOpen = false;
static int settingsPage = 0;
static bool editorOpen = false;
static int editorMode = -1;  // 0 = latitude, 1 = longitude
static String editorValue;
static int sleepCannedIndex = 0;
static bool historyOpen = false;
static int historyIndex = 0;
static String lastThoughtText;
static String lastThoughtMood = "calm";
static bool haveThought = false;

// ---- weather (NWS) state ---------------------------------------------------
static String weatherLine;
static bool weatherValid = false;
static String weatherAlertSummary;
static bool weatherHasAlerts = false;
static uint32_t weatherFetchedAt = 0;
static uint32_t weatherLastAttempt = 0;
static bool weatherAttempted = false;

static ForecastResult forecast;
static bool forecastValid = false;
static uint32_t forecastFetchedAt = 0;
static uint32_t forecastLastAttempt = 0;
static bool forecastAttempted = false;
static String forecastError;

static void refreshWeatherPanel() {
    if (!settings.hasGps()) {
        displaySetWeatherData(false, "WEATHER", "Set GPS in settings", "", "",
                              "", "", false);
        return;
    }
    if (!forecastValid) {
        String detail = forecastError.length() ? forecastError
                                               : String("Fetching forecast...");
        displaySetWeatherData(false, "WEATHER", detail, "", "", "",
                              weatherAlertSummary, weatherHasAlerts);
        return;
    }
    String head = forecast.periodName + " " + forecast.temp;
    head.toUpperCase();
    if (head.length() > 20) head = head.substring(0, 20);
    String det = forecast.shortForecast;
    det.toUpperCase();
    if (det.length() > 40) det = det.substring(0, 40);
    String wind = forecast.wind.length() ? ("WIND " + forecast.wind) : "";
    wind.toUpperCase();
    if (wind.length() > 40) wind = wind.substring(0, 40);
    String nxt;
    if (forecast.nextName.length()) {
        nxt = forecast.nextName + ": " + forecast.nextShort + " " + forecast.nextTemp;
        nxt.toUpperCase();
        if (nxt.length() > 50) nxt = nxt.substring(0, 50);
    }
    displaySetWeatherData(true, head, det, wind, nxt, forecast.iconKind,
                          weatherHasAlerts ? weatherAlertSummary : "",
                          weatherHasAlerts);
}

static void rebuildWeatherPrompt() {
    String s;
    if (weatherValid) {
        if (weatherHasAlerts)
            s = "Active weather alerts near that position: " +
                weatherAlertSummary + ".";
        else
            s = "Active weather alerts near that position: none right now.";
    }
    if (forecastValid) {
        String f = "Forecast near that position: " + forecast.periodName +
                   ": " + forecast.shortForecast + ", " + forecast.temp;
        if (forecast.nextName.length())
            f += "; " + forecast.nextName + ": " + forecast.nextShort + ", " +
                 forecast.nextTemp;
        f += ".";
        if (s.length()) s += " ";
        s += f;
    }
    weatherLine = s;
}

static void resetWeatherState() {
    weatherValid = false;
    weatherAttempted = false;
    weatherLastAttempt = 0;
    weatherFetchedAt = 0;
    weatherAlertSummary = "";
    weatherHasAlerts = false;
    forecastValid = false;
    forecastAttempted = false;
    forecastLastAttempt = 0;
    forecastFetchedAt = 0;
    forecastError = "";
    forecast = ForecastResult();
    weatherLine = "";
    refreshWeatherPanel();
}

static String serialBuf;

static void setBacklight(uint8_t level) {
    if (level == currentBacklight) return;
    currentBacklight = level;
    displayBacklight(level);
}

static void refreshHeader() {
    if (editorOpen) return;
    displayDrawHeader(currentMode, settingsOpen, settingsPage, mem.dayCount,
                      settings.dailyBudget, settings.demoMode, asleep);
}

static String formatHistoryTime(uint32_t ep) {
    if (ep == 0) return "time unknown";
    static const char* MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                   "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    time_t t = (time_t)ep;
    struct tm* lt = localtime(&t);
    if (!lt) return "time unknown";
    int h12 = lt->tm_hour % 12;
    if (h12 == 0) h12 = 12;
    const char* ap = lt->tm_hour < 12 ? "AM" : "PM";
    char buf[48];
    time_t now = time(nullptr);
    bool sameDay = false;
    bool sameYear = false;
    if (now > 1700000000) {
        struct tm* nlt = localtime(&now);
        if (nlt) {
            sameDay = (nlt->tm_year == lt->tm_year &&
                       nlt->tm_yday == lt->tm_yday);
            sameYear = (nlt->tm_year == lt->tm_year);
        }
    }
    if (sameDay) {
        snprintf(buf, sizeof(buf), "Today, %d:%02d %s", h12, lt->tm_min, ap);
    } else if (sameYear) {
        snprintf(buf, sizeof(buf), "%s %d, %d:%02d %s", MONTHS[lt->tm_mon % 12],
                 lt->tm_mday, h12, lt->tm_min, ap);
    } else {
        snprintf(buf, sizeof(buf), "%s %d %d, %d:%02d %s",
                 MONTHS[lt->tm_mon % 12], lt->tm_mday, lt->tm_year + 1900, h12,
                 lt->tm_min, ap);
    }
    return String(buf);
}

// ---- active screensaver / sleep screensaver state -------------------------
static int activeSaver = -1;
static uint32_t saverStartMs = 0;
static uint32_t saverLastDrawMs = 0;
static bool saverResetPending = true;
static uint32_t saverNextAdvanceAt = 0;
static uint32_t sleepPhaseUntil = 0;
static bool sleepVisualActive = false;
static bool sleepOverlayWasOpen = false;
static bool sleepReinitNeeded = true;
static uint8_t activeSleepStyle = 255;
static int lastMode5Saver = -1;
static int lastSleepSaver = -1;

static uint32_t randomSaverIntervalMs() {
    return (2UL + (esp_random() % 19UL)) * 60000UL;  // 2..20 minutes
}

static int pickSaver(bool calmOnly, int avoid) {
    int n = calmOnly ? 5 : saverCount();
    int idx = (int)(esp_random() % (uint32_t)n);
    if (n > 1) {
        for (int tries = 0; tries < 8 && idx == avoid; tries++)
            idx = (int)(esp_random() % (uint32_t)n);
        if (idx == avoid) idx = (idx + 1) % n;
    }
    return idx;
}

static void startSaver(int id, uint32_t now) {
    activeSaver = id;
    saverStartMs = now;
    saverLastDrawMs = 0;
    saverResetPending = true;
}

static void stopSaver() {
    activeSaver = -1;
    saverResetPending = false;
}

static void updateSaver(uint32_t now) {
    if (activeSaver < 0) return;
    if (saverLastDrawMs != 0 && now - saverLastDrawMs < 50) return;
    saverLastDrawMs = now;
    bool reset = saverResetPending;
    saverResetPending = false;
    saverDraw(activeSaver, now - saverStartMs, reset);
}

static void startMode5Saver(uint32_t now) {
    int s = pickSaver(false, lastMode5Saver);
    lastMode5Saver = s;
    startSaver(s, now);
    saverNextAdvanceAt = now + randomSaverIntervalMs();
}

static void renderHistory() {
    int count = historyCount();
    if (count <= 0) {
        historyIndex = 0;
        displayDrawHistory("", "", "", 0, 0);
        return;
    }
    if (historyIndex >= count) historyIndex = count - 1;
    if (historyIndex < 0) historyIndex = 0;
    const HistoryEntry* e = historyGet(historyIndex);
    if (!e) {
        displayDrawHistory("", "", "", 0, 0);
        return;
    }
    displayDrawHistory(String(e->text), String(e->mood),
                       formatHistoryTime(e->epoch), historyIndex, count);
}

static void renderMain() {
    if (editorOpen || historyOpen) return;
    if (settingsOpen) {
        refreshHeader();
        String tzLabel =
            String(timezoneName(timezoneIndexFromPosix(settings.tz)));
        displayDrawSettingsPage(settingsPage, settings.invertDisplay,
                                settings.colorSwap, settings.demoMode, wakeMin,
                                sleepMin, settings.bgColor, settings.textColor,
                                settings.dailyBudget, settings.latitude,
                                settings.longitude, settings.typewriter,
                                settings.effects, settings.scrollSpeed, tzLabel,
                                settings.clock24h, settings.clockSeconds,
                                settings.clockShowUtc, settings.sleepStyle);
    } else if (currentMode == MODE_SCREEN) {
        stopSaver();
        refreshHeader();
        displayClearContent();
        uint32_t now = millis();
        startMode5Saver(now);
        updateSaver(now);
    } else {
        stopSaver();
        refreshHeader();
        if (haveThought) {
            displayShowStatic(lastThoughtText, lastThoughtMood, currentMode);
        } else {
            displayClearContent();
        }
    }
}

static void changeMode(int dir) {
    int m = currentMode + dir;
    if (m < MODE_CALM) m = MODE_MAX;
    if (m > MODE_MAX) m = MODE_CALM;
    currentMode = m;
    settings.mode = (uint8_t)currentMode;
    saveSettings(settings);
    renderMain();
    Serial.printf("[mode] %d\n", currentMode);
}

static void applyPortalResult() {
    displaySetInvert(settings.invertDisplay);
    displaySetColorSwap(settings.colorSwap);
    displaySetColors(settings.bgColor, settings.textColor);
    displaySetClock(settings.clock24h, settings.clockSeconds,
                    settings.clockShowUtc);
    setenv("TZ", settings.tz.c_str(), 1);
    tzset();
    wakeMin = parseHHMM(settings.wakeTime, 8 * 60);
    sleepMin = parseHHMM(settings.sleepTime, 23 * 60);
    lastWifiTry = 0;
    resetWeatherState();
}

static void openEditor(int which) {
    editorOpen = true;
    editorMode = which;
    editorValue = (which == 0) ? settings.latitude : settings.longitude;
    displayDrawEditor(which == 0 ? "LATITUDE" : "LONGITUDE", editorValue);
}

static bool handleEditorTap(int x, int y) {
    if (x < ED_KEY_X0 || y < ED_KEY_Y0) return true;
    int col = (x - ED_KEY_X0) / (ED_KEY_W + ED_KEY_GAPX);
    int row = (y - ED_KEY_Y0) / (ED_KEY_H + ED_KEY_GAPY);
    if (col < 0 || col >= ED_COLS || row < 0 || row >= ED_ROWS) return true;
    int ox = (x - ED_KEY_X0) % (ED_KEY_W + ED_KEY_GAPX);
    int oy = (y - ED_KEY_Y0) % (ED_KEY_H + ED_KEY_GAPY);
    if (ox >= ED_KEY_W || oy >= ED_KEY_H) return true;

    const char* label = displayEditorKeyLabel(row * ED_COLS + col);
    if (strcmp(label, "CANCEL") == 0) {
        editorOpen = false;
        renderMain();
        return true;
    }
    if (strcmp(label, "OK") == 0) {
        float v;
        bool ok;
        if (editorValue.length() == 0) {
            ok = true;  // empty clears this coordinate
        } else {
            ok = (editorMode == 0)
                     ? parseCoord(editorValue, -90.0f, 90.0f, v)
                     : parseCoord(editorValue, -180.0f, 180.0f, v);
        }
        if (ok) {
            if (editorMode == 0) settings.latitude = editorValue;
            else settings.longitude = editorValue;
            saveSettings(settings);
            resetWeatherState();
            editorOpen = false;
            renderMain();
            Serial.printf("[gps] %s, %s\n", settings.latitude.c_str(),
                          settings.longitude.c_str());
        }
        return true;
    }
    if (strcmp(label, "DEL") == 0) {
        if (editorValue.length() > 0)
            editorValue.remove(editorValue.length() - 1);
    } else if (strcmp(label, "CLR") == 0) {
        editorValue = "";
    } else if (label[0] && strlen(label) == 1) {
        char c = label[0];
        if (editorValue.length() < 12) {
            if (c == '-') {
                if (editorValue.length() == 0) editorValue += '-';
            } else if (c == '.') {
                if (editorValue.indexOf('.') < 0 && editorValue != "-")
                    editorValue += '.';
            } else if (isDigit(c)) {
                editorValue += c;
            }
        }
    }
    displayDrawEditor(editorMode == 0 ? "LATITUDE" : "LONGITUDE", editorValue);
    return true;
}

static bool handleUiTap(int x, int y) {
    if (editorOpen) return handleEditorTap(x, y);
    if (historyOpen) {
        if (y >= 0 && y < HEADER_H) {
            int count = historyCount();
            if (x >= 0 && x < HDR_BACK_W) {
                if (historyIndex + 1 < count) historyIndex++;
                renderHistory();
            } else if (x >= HDR_BACK_W && x < HDR_BACK_W + HDR_FWD_W) {
                if (historyIndex > 0) historyIndex--;
                renderHistory();
            } else if (x >= HDR_SET_X) {
                historyOpen = false;
                renderMain();
            }
        }
        return true;
    }

    if (y >= 0 && y < HEADER_H) {
        if (x >= 0 && x < HDR_BACK_W) {
            if (settingsOpen) {
                settingsOpen = false;
                settingsPage = 0;
                renderMain();
            } else {
                changeMode(-1);
            }
        } else if (x >= HDR_BACK_W && x < HDR_BACK_W + HDR_FWD_W) {
            if (!settingsOpen) changeMode(+1);
        } else if (!settingsOpen && x >= 96 && x < 124) {
            displayStop();
            historyOpen = true;
            historyIndex = 0;
            renderHistory();
        } else if (x >= HDR_SET_X) {
            if (settingsOpen) {
                settingsOpen = false;
                settingsPage = 0;
            } else {
                displayStop();
                settingsOpen = true;
                settingsPage = 0;
            }
            renderMain();
        }
        return true;
    }

    if (!settingsOpen) return false;

    // Bottom split bar: BACK | NEXT
    int bottomY = SET_ROW_Y + 4 * SET_ROW_GAP;
    if (y >= bottomY && y < bottomY + SET_ROW_H) {
        if (x >= SET_BACK_X && x < SET_BACK_X + SET_BACK_W) {
            if (settingsPage == 0) {
                settingsOpen = false;
            } else {
                settingsPage--;
            }
            renderMain();
            return true;
        }
        if (x >= SET_NEXT_X && x < SET_NEXT_X + SET_NEXT_W) {
            settingsPage = (settingsPage + 1) % SETTINGS_PAGES;
            renderMain();
            return true;
        }
    }

    if (x >= SET_ROW_X && x <= SET_ROW_X + SET_ROW_W && y >= SET_ROW_Y &&
        y < SET_ROW_Y + 4 * SET_ROW_GAP) {
        int row = (y - SET_ROW_Y) / SET_ROW_GAP;
        int ry = SET_ROW_Y + row * SET_ROW_GAP;
        if (y >= ry + SET_ROW_H) return true;  // gap between rows

        bool leftArrow = x >= SET_ROW_X + SET_ARROW_LEFT_OFF &&
                         x < SET_ROW_X + SET_ARROW_LEFT_OFF + SET_ARROW_LEFT_W;
        bool rightArrow = x >= SET_ROW_X + SET_ARROW_RIGHT_OFF &&
                          x < SET_ROW_X + SET_ARROW_RIGHT_OFF + SET_ARROW_RIGHT_W;

        if (settingsPage == 0) {
            switch (row) {
                case 0:
                    settings.invertDisplay = !settings.invertDisplay;
                    saveSettings(settings);
                    displaySetInvert(settings.invertDisplay);
                    break;
                case 1:
                    settings.colorSwap = !settings.colorSwap;
                    saveSettings(settings);
                    displaySetColorSwap(settings.colorSwap);
                    break;
                case 2:
                    settings.demoMode = !settings.demoMode;
                    saveSettings(settings);
                    break;
                case 3: {
                    bool res = portalRun(settings);
                    applyPortalResult();
                    if (res) settingsOpen = false;
                    break;
                }
            }
        } else if (settingsPage == 1) {
            int delta = rightArrow ? 30 : (leftArrow ? -30 : 0);
            if (row == 0 && delta) {
                wakeMin = (wakeMin + delta + 1440) % 1440;
                settings.wakeTime = formatHHMM(wakeMin);
                saveSettings(settings);
            } else if (row == 1 && delta) {
                sleepMin = (sleepMin + delta + 1440) % 1440;
                settings.sleepTime = formatHHMM(sleepMin);
                saveSettings(settings);
            } else if (row == 2 && (leftArrow || rightArrow)) {
                int n = displayBgCount();
                int idx = settings.bgColor;
                idx = rightArrow ? (idx + 1) % n : (idx - 1 + n) % n;
                settings.bgColor = (uint8_t)idx;
                saveSettings(settings);
                displaySetColors(settings.bgColor, settings.textColor);
            } else if (row == 3 && (leftArrow || rightArrow)) {
                int n = displayTextCount();
                int idx = settings.textColor;
                idx = rightArrow ? (idx + 1) % n : (idx - 1 + n) % n;
                settings.textColor = (uint8_t)idx;
                saveSettings(settings);
                displaySetColors(settings.bgColor, settings.textColor);
            }
        } else if (settingsPage == 2) {
            switch (row) {
                case 0:
                    openEditor(0);
                    return true;
                case 1:
                    openEditor(1);
                    return true;
                case 2: {
                    int delta = rightArrow ? 5 : (leftArrow ? -5 : 0);
                    if (delta) {
                        int b = (int)settings.dailyBudget + delta;
                        if (b < 1) b = 1;
                        if (b > MAX_BUDGET) b = MAX_BUDGET;
                        settings.dailyBudget = (uint16_t)b;
                        saveSettings(settings);
                    }
                    break;
                }
                case 3:
                    weatherAttempted = false;
                    weatherLastAttempt = 0;
                    forecastAttempted = false;
                    forecastLastAttempt = 0;
                    Serial.println("[weather] refresh requested");
                    break;
            }
        } else if (settingsPage == 3) {  // page 4: display options
            switch (row) {
                case 0:
                    settings.typewriter = !settings.typewriter;
                    saveSettings(settings);
                    displaySetOptions(settings.typewriter, settings.effects,
                                      settings.scrollSpeed);
                    break;
                case 1:
                    settings.effects = !settings.effects;
                    saveSettings(settings);
                    displaySetOptions(settings.typewriter, settings.effects,
                                      settings.scrollSpeed);
                    break;
                case 2: {
                    int idx = settings.scrollSpeed;
                    if (rightArrow) idx = (idx + 1) % 3;
                    else if (leftArrow) idx = (idx + 2) % 3;
                    settings.scrollSpeed = (uint8_t)idx;
                    saveSettings(settings);
                    displaySetOptions(settings.typewriter, settings.effects,
                                      settings.scrollSpeed);
                    break;
                }
                case 3:
                    displayStop();
                    settingsOpen = false;
                    settingsPage = 0;
                    historyOpen = true;
                    historyIndex = 0;
                    renderHistory();
                    return true;
            }
        } else if (settingsPage == 4) {  // page 5: timezone / clock options
            switch (row) {
                case 0: {
                    int n = timezoneCount();
                    int idx = timezoneIndexFromPosix(settings.tz);
                    if (rightArrow) idx = (idx + 1) % n;
                    else if (leftArrow) idx = (idx + n - 1) % n;
                    settings.tz = timezonePosix(idx);
                    saveSettings(settings);
                    setenv("TZ", settings.tz.c_str(), 1);
                    tzset();
                    configTzTime(settings.tz.c_str(), "pool.ntp.org",
                                 "time.google.com", "time.cloudflare.com");
                    lastNtpTry = millis();
                    break;
                }
                case 1:
                    settings.clock24h = !settings.clock24h;
                    saveSettings(settings);
                    displaySetClock(settings.clock24h, settings.clockSeconds,
                                    settings.clockShowUtc);
                    break;
                case 2:
                    settings.clockSeconds = !settings.clockSeconds;
                    saveSettings(settings);
                    displaySetClock(settings.clock24h, settings.clockSeconds,
                                    settings.clockShowUtc);
                    break;
                case 3:
                    settings.clockShowUtc = !settings.clockShowUtc;
                    saveSettings(settings);
                    displaySetClock(settings.clock24h, settings.clockSeconds,
                                    settings.clockShowUtc);
                    break;
            }
        } else {  // page 6: sleep screen style
            if (row == 0) {
                int idx = settings.sleepStyle;
                if (rightArrow) idx = (idx + 1) % 3;
                else if (leftArrow) idx = (idx + 2) % 3;
                settings.sleepStyle = (uint8_t)idx;
                saveSettings(settings);
                if (asleep) sleepReinitNeeded = true;
            }
        }
        renderMain();
        return true;
    }
    return true;  // settings screen consumes all content taps
}

static void applyTimeConfig() {
    configTzTime(settings.tz.c_str(), "pool.ntp.org", "time.google.com",
                 "time.cloudflare.com");
    lastNtpTry = millis();
}

static bool connectWifi(uint32_t timeoutMs) {
    if (settings.wifiSsid.length() == 0) return false;
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(settings.wifiSsid.c_str(), settings.wifiPass.c_str());
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
        TouchEvents ev = touchPoll(millis());
        if (ev.longHold) {
            displayStop();
            editorOpen = false;
            portalRun(settings);
            applyPortalResult();
        }
        delay(100);
    }
    return WiFi.status() == WL_CONNECTED;
}

static bool waitForTime(uint32_t timeoutMs) {
    uint32_t start = millis();
    while (millis() - start < timeoutMs) {
        time_t t = time(nullptr);
        if (t > 1700000000) return true;
        TouchEvents ev = touchPoll(millis());
        if (ev.longHold) {
            displayStop();
            editorOpen = false;
            portalRun(settings);
            applyPortalResult();
        }
        delay(100);
    }
    return false;
}

// Quota resets at 00:00 UTC. Spread the remaining requests over the awake
// time left in this UTC day, regardless of where local midnight falls.
static uint32_t nextIntervalMs(uint32_t nowMs, bool tValid, time_t epoch) {
    (void)nowMs;
    if (settings.demoMode) {
        return 18000 + (esp_random() % 9000);  // fast mock cycle for testing
    }
    int budget = settings.dailyBudget > 0 ? settings.dailyBudget : 1;
    if (!tValid) {
        return (uint32_t)(86400000UL / (uint32_t)budget);
    }
    int remaining = budget - (int)mem.dayCount;
    time_t nextMid = nextUtcMidnight(epoch);
    if (remaining <= 0) {
        uint32_t waitMs = (uint32_t)(nextMid - epoch) * 1000UL;
        if (waitMs < 60000UL) waitMs = 60000UL;
        return waitMs + 2000UL;
    }
    uint32_t awakeSec = awakeSecondsBetween(epoch, nextMid, wakeMin, sleepMin);
    if (awakeSec < 60) {
        uint32_t waitMs = (uint32_t)(nextMid - epoch) * 1000UL;
        if (waitMs < 60000UL) waitMs = 60000UL;
        return waitMs + 2000UL;
    }
    int iv = (int)(awakeSec / (uint32_t)remaining);
    if (iv < 90) iv = 90;
    int jitter = iv / 12;
    if (jitter > 0) {
        iv += (int)(esp_random() % (uint32_t)(2 * jitter + 1)) - jitter;
    }
    if (iv < 60) iv = 60;
    return (uint32_t)iv * 1000UL;
}

static void doThought(uint32_t nowMs, bool tValid, time_t epoch, bool forced) {
    const bool demo = settings.demoMode;

    if (!demo) {
        if (!tValid && !forced) {
            nextThoughtAt = nowMs + 60000UL;
            return;
        }
        if (WiFi.status() != WL_CONNECTED) {
            if (!wifiWarned) {
                Serial.println("[brain] waiting for WiFi");
                wifiWarned = true;
            }
            nextThoughtAt = nowMs + 30000UL;
            return;
        }
        if (mem.dayCount >= settings.dailyBudget) {
            nextThoughtAt = nowMs + (uint32_t)(nextUtcMidnight(epoch) - epoch + 2) * 1000UL;
            return;
        }
    }
    wifiWarned = false;

    String category = pickCategory(mem);
    if (!demo) {
        mem.dayCount++;
        memorySave(mem);
        refreshHeader();
    }

    int rssi = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0;
    time_t t = tValid ? epoch : (time_t)0;
    uint32_t uptime = nowMs - bootMs;

    BrainReply r = think(settings, mem, category, t, tValid, uptime,
                         firstThoughtThisBoot, rssi, ESP.getFreeHeap(),
                         WiFi.status() == WL_CONNECTED, weatherLine);

    if (r.ok) {
        memoryAddThought(mem, r.thought, r.mood, r.wonder, t);
        lastThoughtText = r.thought;
        lastThoughtMood = r.mood;
        haveThought = true;
        historyAdd(r.thought, r.mood, t > 0 ? (uint32_t)t : 0);
        if (!settingsOpen && !historyOpen && currentMode != MODE_SCREEN) {
            displayStartTyping(r.thought, r.mood, nowMs, currentMode);
        }
        displayMoodLed(r.mood);
        lastThoughtShownAt = nowMs;
        firstThoughtThisBoot = false;
        setBacklight(255);
        Serial.printf("[brain] (%s/%s%s) %s\n", category.c_str(), r.mood.c_str(),
                      demo ? "/demo" : "", r.thought.c_str());
        if (r.wonder.length() > 0) {
            Serial.printf("[brain] wonder: %s\n", r.wonder.c_str());
        }
        nextThoughtAt = nowMs + nextIntervalMs(nowMs, tValid, epoch);
    } else {
        Serial.printf("[brain] failed (http %d): %s\n", r.httpCode,
                      r.error.c_str());
        uint32_t backoff = 300000UL;  // 5 min
        if (r.httpCode == 429) backoff = 1800000UL;
        else if (r.httpCode == 401 || r.httpCode == 403) backoff = 3600000UL;
        nextThoughtAt = nowMs + backoff;
    }
}

static void maybeFetchWeather(uint32_t nowMs) {
    if (!settings.hasGps()) return;
    if (WiFi.status() != WL_CONNECTED) return;
    if (settingsOpen || editorOpen || displayTypingActive()) return;

    bool alertsDue = false, forecastDue = false;
    if (!weatherAttempted) alertsDue = true;
    else if (weatherValid && nowMs - weatherFetchedAt > WEATHER_REFRESH_MS) alertsDue = true;
    else if (!weatherValid && nowMs - weatherLastAttempt > WEATHER_RETRY_MS) alertsDue = true;
    if (!forecastAttempted) forecastDue = true;
    else if (forecastValid && nowMs - forecastFetchedAt > WEATHER_REFRESH_MS) forecastDue = true;
    else if (!forecastValid && nowMs - forecastLastAttempt > WEATHER_RETRY_MS) forecastDue = true;
    if (!alertsDue && !forecastDue) return;

    if (alertsDue) {
        weatherAttempted = true;
        weatherLastAttempt = nowMs;
        WeatherResult wr = weatherFetch(settings);
        if (wr.ok) {
            weatherValid = true;
            weatherFetchedAt = nowMs;
            weatherHasAlerts = wr.hasAlerts;
            weatherAlertSummary = wr.summary;
            Serial.printf("[alerts] %s\n",
                          wr.hasAlerts ? wr.summary.c_str() : "none");
        } else {
            weatherValid = false;
            weatherHasAlerts = false;
            weatherAlertSummary = "";
            Serial.printf("[alerts] failed: %s\n", wr.error.c_str());
        }
    }

    if (forecastDue) {
        forecastAttempted = true;
        forecastLastAttempt = nowMs;
        ForecastResult fr = weatherFetchForecast(settings);
        if (fr.ok) {
            forecast = fr;
            forecastValid = true;
            forecastFetchedAt = nowMs;
            forecastError = "";
            Serial.printf("[forecast] %s %s %s\n",
                          fr.periodName.c_str(), fr.shortForecast.c_str(),
                          fr.temp.c_str());
        } else {
            forecastValid = false;
            forecastError = "Forecast: " + fr.error;
            Serial.printf("[forecast] failed: %s\n", fr.error.c_str());
        }
    }

    rebuildWeatherPrompt();
    refreshWeatherPanel();
}

static void printStatus(uint32_t nowMs) {
    time_t ep = time(nullptr);
    bool tv = ep > 1700000000;
    Serial.println("---- status ----");
    Serial.printf("Mode: %d  settings: %s (page %d)  editor: %s  thought: %s\n",
                  currentMode, settingsOpen ? "open" : "closed", settingsPage,
                  editorOpen ? "open" : "closed", haveThought ? "yes" : "no");
    Serial.printf("WiFi: %s  IP: %s  RSSI: %d\n",
                  WiFi.status() == WL_CONNECTED ? "connected" : "offline",
                  WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "-",
                  WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0);
    Serial.printf("SSID: %s  key set: %s  demo: %s  invert: %s  rgbswap: %s\n",
                  settings.wifiSsid.c_str(),
                  settings.groqKey.length() ? "yes" : "no",
                  settings.demoMode ? "yes" : "no",
                  settings.invertDisplay ? "yes" : "no",
                  settings.colorSwap ? "yes" : "no");
    Serial.printf("Time: %s  %s  UTC day %u\n",
                  tv ? formatLocalTime(ep).c_str() : "not synced",
                  isAwakeAt(ep, wakeMin, sleepMin) || !tv ? "awake" : "sleep-ing",
                  tv ? utcDayKey(ep) : 0);
    Serial.printf("Wake/sleep: %s / %s  TZ: %s  budget: %u\n",
                  settings.wakeTime.c_str(), settings.sleepTime.c_str(),
                  settings.tz.c_str(), settings.dailyBudget);
    Serial.printf("Today (UTC): %u/%u  boot: %u  total thoughts: %u\n",
                  mem.dayCount, settings.dailyBudget, mem.bootCount,
                  mem.totalThoughts);
    Serial.printf("Colors: bg %s, text %s  typing:%s fx:%s scroll:%s\n",
                  displayBgName(settings.bgColor),
                  displayTextName(settings.textColor),
                  settings.typewriter ? "on" : "off",
                  settings.effects ? "on" : "off",
                  displayScrollSpeedName(settings.scrollSpeed));
    Serial.printf("GPS: %s,%s  weather: %s\n",
                  settings.latitude.length() ? settings.latitude.c_str() : "-",
                  settings.longitude.length() ? settings.longitude.c_str() : "-",
                  weatherValid ? (weatherLine.length() ? weatherLine.c_str() : "(none)") : "(not fetched)");
    Serial.printf("Mood: %s  pending touches: %u  last thoughts: %u  history: %d\n",
                  mem.mood[0] ? mem.mood : "(none)", mem.pendingTouches,
                  mem.lastCount, historyCount());
    Serial.printf("Heap: %u  uptime: %lus  next thought in: %lds\n",
                  ESP.getFreeHeap(), (unsigned long)((nowMs - bootMs) / 1000UL),
                  (long)((int32_t)(nextThoughtAt - nowMs) / 1000));
}

static void printPrompt() {
    time_t ep = time(nullptr);
    bool tv = ep > 1700000000;
    Memory tmp = mem;
    String cat = pickCategory(tmp);
    int rssi = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0;
    String p = buildPrompt(settings, mem, cat, tv ? ep : (time_t)0, tv,
                           millis() - bootMs, firstThoughtThisBoot, rssi,
                           ESP.getFreeHeap(), WiFi.status() == WL_CONNECTED,
                           weatherLine);
    Serial.println("---- prompt preview ----");
    Serial.println(p);
    Serial.println("---- end prompt ----");
}

static void handleSerialLine(String line) {
    line.trim();
    String cmd = line;
    cmd.toLowerCase();
    if (cmd == "help") {
        Serial.println("commands: status, prompt, think, mode, invert, rgb, demo, portal, resetmem, clearhist, reboot");
    } else if (cmd == "status") {
        printStatus(millis());
    } else if (cmd == "prompt") {
        printPrompt();
    } else if (cmd == "think") {
        forceThink = true;
        wakeOverrideUntil = millis() + 90000UL;
        Serial.println("[cmd] forcing a thought now");
    } else if (cmd == "mode") {
        changeMode(+1);
    } else if (cmd == "invert") {
        settings.invertDisplay = !settings.invertDisplay;
        saveSettings(settings);
        displaySetInvert(settings.invertDisplay);
        if (settingsOpen) renderMain();
        Serial.printf("[cmd] invert display: %s\n",
                      settings.invertDisplay ? "on" : "off");
    } else if (cmd == "rgb") {
        settings.colorSwap = !settings.colorSwap;
        saveSettings(settings);
        displaySetColorSwap(settings.colorSwap);
        renderMain();
        Serial.printf("[cmd] color swap: %s\n", settings.colorSwap ? "on" : "off");
    } else if (cmd == "demo") {
        settings.demoMode = !settings.demoMode;
        saveSettings(settings);
        if (settingsOpen) renderMain();
        else refreshHeader();
        Serial.printf("[cmd] demo mode: %s\n", settings.demoMode ? "on" : "off");
    } else if (cmd == "portal") {
        displayStop();
        editorOpen = false;
        historyOpen = false;
        bool res = portalRun(settings);
        applyPortalResult();
        asleep = false;
        if (res) {
            settingsOpen = false;
            settingsPage = 0;
            renderMain();
        }
    } else if (cmd == "resetmem") {
        memoryReset(mem);
        refreshHeader();
        Serial.println("[cmd] memory cleared");
    } else if (cmd == "clearhist") {
        historyClear();
        Serial.println("[cmd] history cleared");
    } else if (cmd == "reboot") {
        ESP.restart();
    } else if (cmd.length() > 0) {
        Serial.println("[cmd] unknown; type help");
    }
}

static void pollSerial() {
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n' || c == '\r') {
            if (serialBuf.length() > 0) {
                handleSerialLine(serialBuf);
                serialBuf = "";
            }
        } else if (serialBuf.length() < 120) {
            serialBuf += c;
        }
    }
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println();
    Serial.println("=== CYD-Existence ===");

    settings = loadSettings();
    wakeMin = parseHHMM(settings.wakeTime, 8 * 60);
    sleepMin = parseHHMM(settings.sleepTime, 23 * 60);
    currentMode = settings.mode;
    displaySetColors(settings.bgColor, settings.textColor);
    displaySetOptions(settings.typewriter, settings.effects,
                      settings.scrollSpeed);
    displaySetClock(settings.clock24h, settings.clockSeconds,
                    settings.clockShowUtc);
    setenv("TZ", settings.tz.c_str(), 1);
    tzset();

    displayBegin(settings.invertDisplay, settings.colorSwap);
    touchBegin();
    displayShowMessage("EXISTENCE", "waking...",
                       displayMoodColor("curious"));

    memoryLoad(mem);
    historyLoad();
    Serial.printf("boot #%u, total thoughts: %u, history: %d\n", mem.bootCount,
                  mem.totalThoughts, historyCount());

    if (!settings.configured()) {
        Serial.println("[setup] no configuration; opening setup portal");
        portalRun(settings);
        applyPortalResult();
    }
    currentMode = settings.mode;

    displayShowMessage("EXISTENCE", "finding the network...",
                       displayMoodColor("curious"));
    bool connected = connectWifi(settings.wifiSsid.length() ? 25000 : 0);
    if (connected) {
        Serial.printf("WiFi connected: %s  RSSI %d\n",
                      WiFi.localIP().toString().c_str(), WiFi.RSSI());
        displayShowMessage("EXISTENCE", "listening for the time...",
                           displayMoodColor("curious"));
        applyTimeConfig();
        if (waitForTime(12000)) {
            timeValid = true;
            cachedEpoch = time(nullptr);
            Serial.printf("time synced: %s\n",
                          formatLocalTime(cachedEpoch).c_str());
        } else {
            Serial.println("[time] NTP did not answer yet; will retry");
        }
    } else if (settings.wifiSsid.length() > 0 && !settings.demoMode) {
        Serial.println("[setup] WiFi failed; opening setup portal");
        displayShowMessage("NO WIFI", "opening setup...", 0xF800);
        delay(1200);
        displayStop();
        portalRun(settings);
        applyPortalResult();
    } else {
        Serial.println("[wifi] starting offline (demo mode)");
    }

    bootMs = millis();
    lastThoughtShownAt = bootMs;
    haveThought = false;
    settingsOpen = false;
    editorOpen = false;
    displayStop();
    refreshWeatherPanel();
    renderMain();
    setBacklight(200);
    displayLedOff();

    nextThoughtAt = millis() + (settings.demoMode ? 2500UL : 5000UL);
    Serial.printf("ready. mode %d, free heap: %u\n", currentMode,
                  ESP.getFreeHeap());
    Serial.println("type 'help' for serial commands");
}

void loop() {
    uint32_t nowMs = millis();

    // ---- touch: header/settings/editor UI, sense taps, long hold ------------
    TouchEvents ev = touchPoll(nowMs);
    if (ev.taps > 0) {
        Serial.printf("[touch] tap x=%d y=%d raw=%d,%d\n", ev.x, ev.y,
                      ev.rawX, ev.rawY);
        bool consumed = handleUiTap(ev.x, ev.y);
        if (!consumed && !settingsOpen && !editorOpen) {
            mem.pendingTouches += ev.taps;
            if (mem.pendingTouches > 999) mem.pendingTouches = 999;
            Serial.printf("[touch] sense tap (pending %u)\n", mem.pendingTouches);
        }
    }
    if (ev.longHold) {
        Serial.println("[touch] long hold: opening setup portal");
        displayShowMessage("CONFIG", "opening setup...",
                           displayMoodColor("curious"));
        delay(300);
        displayStop();
        editorOpen = false;
        historyOpen = false;
        portalRun(settings);
        applyPortalResult();
        settingsOpen = false;
        settingsPage = 0;
        asleep = false;
        renderMain();
    }

    pollSerial();

    // ---- clock --------------------------------------------------------------
    time_t ep = time(nullptr);
    if (ep > 1700000000) {
        cachedEpoch = ep;
        timeValid = true;
    } else {
        timeValid = false;
    }

    // ---- UTC day boundary / quota reset -------------------------------------
    if (timeValid) {
        uint32_t dk = utcDayKey(cachedEpoch);
        if (dk != mem.dayKey) {
            bool wasCapped = mem.dayCount >= settings.dailyBudget;
            mem.dayKey = dk;
            mem.dayCount = 0;
            memorySave(mem);
            Serial.printf("[day] new UTC day %u; quota reset\n", dk);
            refreshHeader();
            if (wasCapped) nextThoughtAt = nowMs + 5000UL;
        }
    }

    // ---- WiFi reconnect / NTP retry ----------------------------------------
    if (settings.wifiSsid.length() > 0) {
        if (WiFi.status() != WL_CONNECTED) {
            if (nowMs - lastWifiTry > 15000UL) {
                lastWifiTry = nowMs;
                WiFi.disconnect();
                WiFi.mode(WIFI_STA);
                WiFi.begin(settings.wifiSsid.c_str(), settings.wifiPass.c_str());
                Serial.println("[wifi] reconnecting...");
            }
        } else if (!timeValid &&
                   (lastNtpTry == 0 || nowMs - lastNtpTry > 30000UL)) {
            applyTimeConfig();
        }
    }

    // ---- wake / sleep -------------------------------------------------------
    bool scheduleAwake = settings.demoMode
                             ? true
                             : (timeValid ? isAwakeAt(cachedEpoch, wakeMin, sleepMin)
                                          : true);
    bool activeAwake = scheduleAwake || settings.demoMode ||
                       (int32_t)(wakeOverrideUntil - nowMs) > 0;

    if (!activeAwake) {
        bool overlay = settingsOpen || editorOpen || historyOpen;
        if (!asleep) {
            asleep = true;
            displayStop();
            stopSaver();
            haveThought = false;
            displayLedOff();
            sleepVisualActive = false;
            activeSleepStyle = 255;
            sleepReinitNeeded = true;
            sleepOverlayWasOpen = overlay;
            nextCannedAt = 0;
            if (settingsOpen) refreshHeader();
            Serial.println("[sleep] screensaver on (no Groq requests)");
        }
        // Weather is NWS-only and keeps updating during sleep.
        maybeFetchWeather(nowMs);
        if (overlay) {
            sleepOverlayWasOpen = true;
            setBacklight(255);
            delay(8);
            return;
        }
        if (sleepOverlayWasOpen) {
            sleepOverlayWasOpen = false;
            sleepReinitNeeded = true;
        }
        if (activeSleepStyle != settings.sleepStyle) sleepReinitNeeded = true;
        if (sleepReinitNeeded) {
            stopSaver();
            displayStop();
            displayLedOff();
            haveThought = false;
            activeSleepStyle = settings.sleepStyle;
            displayDrawHeader(currentMode, false, settingsPage, mem.dayCount,
                              settings.dailyBudget, settings.demoMode, true);
            displayClearContent();
            sleepReinitNeeded = false;
            nextCannedAt = 0;
            if (activeSleepStyle == 0) {
                sleepVisualActive = false;
                nextCannedAt = nowMs + 2500UL;
            } else {
                sleepVisualActive = true;
                int s = pickSaver(true, lastSleepSaver);
                lastSleepSaver = s;
                startSaver(s, nowMs);
                updateSaver(nowMs);
                uint32_t dur = (activeSleepStyle == 1)
                                   ? randomSaverIntervalMs()
                                   : (2UL + (esp_random() % 9UL)) * 60000UL;
                sleepPhaseUntil = nowMs + dur;
            }
        }
        if (sleepVisualActive) {
            if (nowMs >= sleepPhaseUntil) {
                if (activeSleepStyle == 2) {
                    // MIX -> canned phase
                    stopSaver();
                    sleepVisualActive = false;
                    displayStop();
                    displayDrawHeader(currentMode, false, settingsPage,
                                      mem.dayCount, settings.dailyBudget,
                                      settings.demoMode, true);
                    displayClearContent();
                    nextCannedAt = nowMs + 1500UL;
                    sleepPhaseUntil = nowMs + 90000UL + (esp_random() % 90000UL);
                } else {
                    int s = pickSaver(true, lastSleepSaver);
                    lastSleepSaver = s;
                    startSaver(s, nowMs);
                    sleepPhaseUntil = nowMs + randomSaverIntervalMs();
                }
            }
            if (sleepVisualActive) {
                updateSaver(nowMs);
                setBacklight(80);
                delay(8);
                return;
            }
        }
        // Canned phase (CANNED style or MIX canned segment)
        if (activeSleepStyle == 2 && nowMs >= sleepPhaseUntil) {
            displayStop();
            stopSaver();
            displayDrawHeader(currentMode, false, settingsPage, mem.dayCount,
                              settings.dailyBudget, settings.demoMode, true);
            displayClearContent();
            int s = pickSaver(true, lastSleepSaver);
            lastSleepSaver = s;
            startSaver(s, nowMs);
            updateSaver(nowMs);
            sleepVisualActive = true;
            sleepPhaseUntil = nowMs + (2UL + (esp_random() % 9UL)) * 60000UL;
            setBacklight(80);
            delay(8);
            return;
        }
        if (!displayTypingActive() && nowMs >= nextCannedAt) {
            String text, mood;
            getSleepCanned(sleepCannedIndex, text, mood);
            sleepCannedIndex = (sleepCannedIndex + 1) % sleepCannedCount();
            lastThoughtText = text;
            lastThoughtMood = mood;
            haveThought = true;
            int cannedMode = (currentMode == MODE_SCREEN) ? MODE_CALM : currentMode;
            displayStartTyping(text, mood, nowMs, cannedMode);
            displayMoodLed(mood);
            lastThoughtShownAt = nowMs;
            nextCannedAt = nowMs + 55000UL + (esp_random() % 45000UL);
            Serial.println("[sleep] canned message");
        }
        if (!editorOpen) displayUpdate(nowMs);
        setBacklight(displayTypingActive() ? 120 : 55);
        delay(8);
        return;
    }

    if (asleep) {
        asleep = false;
        stopSaver();
        sleepVisualActive = false;
        sleepReinitNeeded = true;
        activeSleepStyle = 255;
        displayStop();
        haveThought = false;
        displayLedOff();
        setBacklight(220);
        if (!historyOpen) renderMain();
        nextThoughtAt = nowMs + 5000UL;
        lastThoughtShownAt = nowMs;
        Serial.println("[sleep] waking up");
    }

    // ---- NWS weather alerts (not Groq; free NWS endpoint) -------------------
    maybeFetchWeather(nowMs);

    // ---- Mode 5 screensaver (auto-advance every 2-20 minutes) ---------------
    if (currentMode == MODE_SCREEN && !settingsOpen && !editorOpen &&
        !historyOpen) {
        if (nowMs >= saverNextAdvanceAt) {
            int s = pickSaver(false, lastMode5Saver);
            lastMode5Saver = s;
            startSaver(s, nowMs);
            saverNextAdvanceAt = nowMs + randomSaverIntervalMs();
        }
        updateSaver(nowMs);
    }

    // ---- display animation + backlight --------------------------------------
    displayUpdate(nowMs);
    uint8_t desired;
    if (settingsOpen || editorOpen || historyOpen || displayTypingActive()) {
        desired = 255;
    } else if (currentMode == MODE_SCREEN) {
        desired = 220;
    } else if (currentMode >= MODE_ROBOT && currentMode <= MODE_WEATHER) {
        desired = 255;  // replay typing modes stay readable
    } else if (nowMs - lastThoughtShownAt < 20000UL) {
        desired = 255;
    } else {
        desired = 70;
    }
    setBacklight(desired);

    // ---- think --------------------------------------------------------------
    if ((nowMs >= nextThoughtAt || forceThink) && !displayTypingActive() &&
        !settingsOpen && !editorOpen && !historyOpen) {
        bool forced = forceThink;
        forceThink = false;
        doThought(nowMs, timeValid, cachedEpoch, forced);
    }

    delay(8);
}
