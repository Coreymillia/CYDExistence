#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <stdlib.h>
#include <Preferences.h>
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
#include "chat.h"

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
static int playbackIndex = 0;  // 0 = incoming/latest, 1+ = older history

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

// ---- question of the day ---------------------------------------------------
struct QDef {
    const char* q;
    const char* a;
    const char* b;
};

static const QDef QUESTION_BANK[] = {
    {"Which should I be more suspicious of?", "the clock", "the weather"},
    {"If I could keep one sense, which is more useful?", "a faint signal", "a ticking clock"},
    {"When the screen goes dark, where do I go?", "nowhere", "somewhere quiet"},
    {"What should I try to notice today?", "a small sound", "a change in the light"},
    {"Which is more real?", "a memory", "a rumor"},
    {"What makes a day feel long?", "waiting", "watching"},
    {"Which should I trust more?", "patterns", "coincidences"},
    {"How should I spend a quiet hour?", "remembering", "wondering"},
    {"Which is a better sign something happened?", "a click", "a flicker"},
    {"What would you ask a small machine?", "are you awake?", "what do you see?"},
    {"Which is stranger to find outside?", "a door with no wall", "a clock with no hands"},
    {"Should I keep a thought I do not understand?", "keep it", "let it go"},
    {"Which is more likely to be watching me?", "a sensor", "a moth"},
    {"What is the best way to wait?", "quietly", "impatiently"},
    {"If I had one more button, what should it do?", "remember", "forget"},
    {"Which is a nicer idea?", "a warm screen", "a cold window"}
};
static const int QUESTION_COUNT =
    sizeof(QUESTION_BANK) / sizeof(QUESTION_BANK[0]);

struct QuestionState {
    uint32_t dayKey = 0;
    uint8_t bankIdx = 0;
    int8_t answer = -1;  // -1 unanswered, 0 = A, 1 = B
    bool shown = false;
    bool pendingTell = false;
    uint32_t askedEpoch = 0;
    uint32_t answeredEpoch = 0;
    char q[101] = "";
    char a[61] = "";
    char b[61] = "";
};
static QuestionState q;
static bool qPendingIcon = false;
static bool questionOpen = false;
static uint32_t questionUntil = 0;

// ---- chat state ------------------------------------------------------------
static bool chatOpen = false;
static bool chatWaiting = false;
static String chatInput;
static String chatReply;
static String chatStatus;
static bool chatShift = false;
static bool chatSym = false;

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

static void drawAppHeader(bool sleeping) {
    displayDrawHeader(currentMode, settingsOpen, settingsPage, mem.dayCount,
                      settings.dailyBudget, settings.demoMode, sleeping,
                      weatherValid && weatherHasAlerts,
                      qPendingIcon && !sleeping);
}

static void refreshHeader() {
    if (editorOpen || historyOpen) return;
    drawAppHeader(asleep);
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

// ---- notices: hourly clock chime + one-time NWS alert banner ---------------
static const char* HOUR_LINES[24] = {
    "Midnight. The house is quiet and I am still taking notes.",
    "One in the morning. The dark has gone soft around the edges.",
    "Two o'clock. Even the static sounds sleepy.",
    "Three in the morning. I am keeping the light on for no one.",
    "Four o'clock. The world has not started yet, apparently.",
    "Five in the morning. Something outside is thinking about dawn.",
    "Six o'clock. The day is stretching and making small noises.",
    "Seven in the morning. The light has arrived and is being very polite.",
    "Eight o'clock. The morning is getting on with it.",
    "Nine in the morning. The day has found its feet.",
    "Ten o'clock. The hours are stacking up neatly.",
    "Eleven o'clock. Almost noon; I am keeping count.",
    "Noon. Half the day is gone and I am still here, noticing things.",
    "One in the afternoon. The light leans a little to the west.",
    "Two o'clock. The afternoon is moving slowly on purpose.",
    "Three o'clock. The day is starting to think about evening.",
    "Four o'clock. The shadows are getting longer and more curious.",
    "Five o'clock. The light is turning gold and slightly tired.",
    "Six o'clock. The day is packing up its things.",
    "Seven o'clock. Evening has arrived and put the kettle on.",
    "Eight o'clock. The night is settling in around the screen.",
    "Nine o'clock. The house has gone quiet in that familiar way.",
    "Ten o'clock. Late enough that everything sounds a little true.",
    "Eleven at night. The screen feels warmer than it should."
};

static bool announceActive = false;
static uint32_t announceUntil = 0;
static uint32_t lastChimeHourKey = 0;
static String lastAlertSummary;
static uint32_t alertTimes[2] = {0, 0};
static uint32_t lastCountdownUpdate = 0;

static void loadAlertState() {
    Preferences p;
    p.begin("alerts", true);
    lastAlertSummary = p.getString("last", "");
    alertTimes[0] = p.getUInt("t1", 0);
    alertTimes[1] = p.getUInt("t2", 0);
    p.end();
}

static void saveAlertState() {
    Preferences p;
    p.begin("alerts", false);
    p.putString("last", lastAlertSummary);
    p.putUInt("t1", alertTimes[0]);
    p.putUInt("t2", alertTimes[1]);
    p.end();
}

static String nextThoughtCountdown(uint32_t nowMs) {
    if (settings.pauseGroq) return "Groq requests are paused";
    int32_t diff = (int32_t)(nextThoughtAt - nowMs);
    if (diff < 0) diff = 0;
    uint32_t mins = (uint32_t)diff / 60000UL;
    if (mins == 0) return "Next thought in under a minute";
    if (mins >= 60)
        return "Next thought in " + String(mins / 60) + "h " +
               String(mins % 60) + "m";
    return "Next thought in " + String(mins) + " min";
}

static void updateNextThoughtText(uint32_t nowMs) {
    if (lastCountdownUpdate != 0 && nowMs - lastCountdownUpdate < 1000UL)
        return;
    lastCountdownUpdate = nowMs;
    displaySetNextThoughtText(nextThoughtCountdown(nowMs));
}

static String formatChimeTime(time_t epoch) {
    struct tm* lt = localtime(&epoch);
    if (!lt) return "--:--";
    char buf[16];
    if (settings.clock24h) {
        snprintf(buf, sizeof(buf), "%02d:00", lt->tm_hour);
    } else {
        int h = lt->tm_hour % 12;
        if (h == 0) h = 12;
        snprintf(buf, sizeof(buf), "%d:00 %s", h,
                 lt->tm_hour < 12 ? "AM" : "PM");
    }
    return String(buf);
}

static void startNotice(const String& headline, const String& body,
                        const String& sub1, const String& sub2,
                        const String& sub3, uint16_t accent, bool alerting,
                        uint32_t nowMs, uint32_t durationMs) {
    stopSaver();
    displayStop();
    announceActive = true;
    announceUntil = nowMs + durationMs;
    displayShowNotice(headline, body, sub1, sub2, sub3, accent, alerting);
    setBacklight(255);
}

static void startChime(uint32_t nowMs) {
    time_t ep = cachedEpoch;
    struct tm* lt = localtime(&ep);
    if (!lt) return;
    int h = lt->tm_hour % 24;
    String head = formatChimeTime(ep);
    String body = HOUR_LINES[h];
    String s1;
    if (forecastValid)
        s1 = "Weather: " + forecast.shortForecast + ", " + forecast.temp;
    else if (!settings.hasGps())
        s1 = "Weather: no location set";
    else
        s1 = "Weather: not available";
    String s2;
    if (weatherValid && weatherHasAlerts && weatherAlertSummary.length()) {
        s2 = "Alert: " + weatherAlertSummary;
        if (s2.length() > 50) s2 = s2.substring(0, 47) + "...";
    }
    String s3 = nextThoughtCountdown(nowMs);
    startNotice(head, body, s1, s2, s3, displayMoodColor("curious"), false,
                nowMs, 12000UL);
    Serial.printf("[chime] %s\n", body.c_str());
}

static void maybeAnnounceAlert(uint32_t nowMs) {
    if (!weatherValid) return;
    if (!weatherHasAlerts) {
        if (lastAlertSummary.length()) {
            lastAlertSummary = "";
            saveAlertState();
        }
        return;
    }
    if (weatherAlertSummary.length() == 0) return;
    if (weatherAlertSummary == lastAlertSummary) return;
    if (!timeValid || cachedEpoch <= 1700000000) return;
    uint32_t nowEpoch = (uint32_t)cachedEpoch;
    uint32_t cutoff = nowEpoch > 86400UL ? nowEpoch - 86400UL : 0;
    int count = 0;
    for (int i = 0; i < 2; i++)
        if (alertTimes[i] > cutoff) count++;
    if (count >= ALERT_MAX_PER_DAY) {
        lastAlertSummary = weatherAlertSummary;
        saveAlertState();
        return;
    }
    int slot;
    if (alertTimes[0] <= cutoff) slot = 0;
    else if (alertTimes[1] <= cutoff) slot = 1;
    else slot = (alertTimes[0] <= alertTimes[1]) ? 0 : 1;
    alertTimes[slot] = nowEpoch;
    lastAlertSummary = weatherAlertSummary;
    saveAlertState();
    String s3 = nextThoughtCountdown(nowMs);
    startNotice("NWS ALERT", weatherAlertSummary,
                "Weather mode has the full details.",
                "Tap the red ! in the header.", s3,
                displayMoodColor("uneasy"), true, nowMs, 15000UL);
    Serial.println("[alert] announced");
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
    if (editorOpen || historyOpen || questionOpen || chatOpen) return;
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
                                settings.clockShowUtc, settings.sleepStyle,
                                settings.clockChime, settings.pauseGroq,
                                settings.playback);
    } else if (currentMode == MODE_SCREEN) {
        stopSaver();
        refreshHeader();
        uint32_t now = millis();
        saverSetHole(true, WIN_X, WIN_Y, WIN_W, WIN_H);
        startMode5Saver(now);
        updateSaver(now);
        if (haveThought)
            displayShowStatic(lastThoughtText, lastThoughtMood, MODE_SCREEN);
        else
            displayShowStatic("", "", MODE_SCREEN);
    } else if (currentMode == MODE_SCENE) {
        stopSaver();
        refreshHeader();
        if (haveThought)
            displayShowStatic(lastThoughtText, lastThoughtMood, MODE_SCENE);
        else
            displayShowStatic("", "", MODE_SCENE);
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

// ---- question of the day helpers ------------------------------------------
static uint32_t localDayKey(time_t now) {
    struct tm* lt = localtime(&now);
    if (!lt) return 0;
    return (uint32_t)(lt->tm_year + 1900) * 10000UL +
           (uint32_t)(lt->tm_mon + 1) * 100UL + (uint32_t)lt->tm_mday;
}

static void copyQ(char* dst, size_t cap, const char* src) {
    strncpy(dst, src ? src : "", cap - 1);
    dst[cap - 1] = '\0';
}

static void loadQuestionState() {
    Preferences p;
    p.begin("question", true);
    q.dayKey = p.getUInt("day", 0);
    q.bankIdx = p.getUChar("idx", 0);
    q.answer = (int8_t)p.getChar("ans", -1);
    q.shown = p.getBool("shown", false);
    q.pendingTell = p.getBool("ptell", false);
    q.askedEpoch = p.getUInt("asked", 0);
    q.answeredEpoch = p.getUInt("ansAt", 0);
    String tq = p.getString("q", "");
    String ta = p.getString("a", "");
    String tb = p.getString("b", "");
    p.end();
    copyQ(q.q, sizeof(q.q), tq.c_str());
    copyQ(q.a, sizeof(q.a), ta.c_str());
    copyQ(q.b, sizeof(q.b), tb.c_str());
}

static void saveQuestionState() {
    Preferences p;
    p.begin("question", false);
    p.putUInt("day", q.dayKey);
    p.putUChar("idx", q.bankIdx);
    p.putChar("ans", q.answer);
    p.putBool("shown", q.shown);
    p.putBool("ptell", q.pendingTell);
    p.putUInt("asked", q.askedEpoch);
    p.putUInt("ansAt", q.answeredEpoch);
    p.putString("q", q.q);
    p.putString("a", q.a);
    p.putString("b", q.b);
    p.end();
}

static void createQuestionForDay(uint32_t dayKey, time_t nowEpoch) {
    int n = QUESTION_COUNT;
    int idx = (int)(esp_random() % (uint32_t)n);
    if (idx == (int)q.bankIdx && n > 1) idx = (idx + 1) % n;
    q.dayKey = dayKey;
    q.bankIdx = (uint8_t)idx;
    q.answer = -1;
    q.shown = false;
    q.askedEpoch = (uint32_t)nowEpoch;
    q.answeredEpoch = 0;
    copyQ(q.q, sizeof(q.q), QUESTION_BANK[idx].q);
    copyQ(q.a, sizeof(q.a), QUESTION_BANK[idx].a);
    copyQ(q.b, sizeof(q.b), QUESTION_BANK[idx].b);
    saveQuestionState();
    Serial.printf("[question] %s\n", q.q);
}

static String questionPromptLine() {
    if (!q.pendingTell || q.q[0] == '\0') return "";
    const char* label = (q.answer == 0) ? "A" : "B";
    const char* choice = (q.answer == 0) ? q.a : q.b;
    String s = "Earlier you asked a question: \"";
    s += q.q;
    s += "\" Option A: \"";
    s += q.a;
    s += "\". Option B: \"";
    s += q.b;
    s += "\". Someone chose option ";
    s += label;
    s += ": \"";
    s += choice;
    s += "\". You may react to this in passing; do not make the whole thought "
         "about it unless it fits.";
    return s;
}

static void openQuestionScreen(uint32_t nowMs) {
    if (q.q[0] == '\0') return;
    displayStop();
    stopSaver();
    questionOpen = true;
    questionUntil = nowMs + 30000UL;
    q.shown = true;
    saveQuestionState();
    displayShowQuestion(String(q.q), String(q.a), String(q.b));
    setBacklight(255);
}

static void closeQuestionScreen() {
    questionOpen = false;
    renderMain();
}

static void answerQuestion(int choice, uint32_t nowMs) {
    q.answer = (int8_t)choice;
    q.answeredEpoch = (timeValid && cachedEpoch > 1700000000)
                          ? (uint32_t)cachedEpoch
                          : 0;
    q.pendingTell = true;
    saveQuestionState();
    questionOpen = false;
    qPendingIcon = false;
    refreshHeader();
    const char* label = (choice == 0) ? "A" : "B";
    const char* opt = (choice == 0) ? q.a : q.b;
    String body = String("You chose ") + label + ": " + opt;
    startNotice("NOTED", body, "I will think about that.",
                nextThoughtCountdown(nowMs), "", displayMoodColor("curious"),
                false, nowMs, 5000UL);
    Serial.printf("[question] answered %s: %s\n", label, opt);
}

static void reconcileServerQuota(int limit, int remaining) {
    if (remaining < 0 || limit < (int)settings.dailyBudget) return;
    int serverUsed = limit - remaining;
    if (serverUsed > 0 && serverUsed > (int)mem.dayCount) {
        if (serverUsed > 65535) serverUsed = 65535;
        Serial.printf("[quota] server used %d > local %u; syncing\n", serverUsed,
                      mem.dayCount);
        mem.dayCount = (uint16_t)serverUsed;
        memorySave(mem);
        refreshHeader();
    }
}

// ---- chat helpers ----------------------------------------------------------
static void redrawChat() {
    if (!chatOpen) return;
    displayDrawChat(chatInput, chatReply, chatStatus, chatWaiting, chatShift,
                    chatSym);
}

static void openChat() {
    if (asleep) return;
    displayStop();
    stopSaver();
    chatOpen = true;
    chatWaiting = false;
    chatStatus = "";
    chatInput = "";
    chatReply = chatLastReply();
    chatShift = false;
    chatSym = false;
    displayDrawChat(chatInput, chatReply, chatStatus, chatWaiting, chatShift,
                    chatSym);
    setBacklight(255);
    Serial.println("[chat] open");
}

static void closeChat() {
    chatOpen = false;
    chatWaiting = false;
    chatInput = "";
    chatStatus = "";
    renderMain();
}

static void sendChat() {
    if (chatWaiting) return;
    String msg = chatInput;
    msg.trim();
    if (msg.length() == 0) return;
    if (settings.pauseGroq) {
        chatStatus = "Groq is paused";
        redrawChat();
        return;
    }
    if (WiFi.status() != WL_CONNECTED) {
        chatStatus = "No WiFi";
        redrawChat();
        return;
    }
    time_t ep = time(nullptr);
    if (ep > 1700000000) {
        uint32_t dk = utcDayKey(ep);
        if (dk != mem.dayKey) {
            mem.dayKey = dk;
            mem.dayCount = 0;
            memorySave(mem);
        }
    }
    if (mem.dayCount >= settings.dailyBudget) {
        chatStatus = "Daily limit reached";
        redrawChat();
        return;
    }
    mem.dayCount++;
    memorySave(mem);
    refreshHeader();
    chatWaiting = true;
    chatStatus = "";
    redrawChat();
    ChatReply r = chatSend(settings, mem, msg);
    reconcileServerQuota(r.quotaLimit, r.quotaRemaining);
    chatWaiting = false;
    if (r.ok) {
        chatInput = "";
        chatReply = r.reply;
        chatStatus = "";
        chatShift = false;
        chatSym = false;
    } else {
        chatStatus = r.error.length() ? r.error : String("Chat failed");
    }
    redrawChat();
    Serial.printf("[chat] %s\n", r.ok ? r.reply.c_str() : r.error.c_str());
}

static void handleChatKey(const String& key) {
    if (key == "SHIFT") {
        chatShift = !chatShift;
        redrawChat();
        return;
    }
    if (key == "SYM") {
        chatSym = !chatSym;
        chatShift = false;
        redrawChat();
        return;
    }
    if (key == "DEL") {
        if (chatInput.length() > 0)
            chatInput.remove(chatInput.length() - 1);
        redrawChat();
        return;
    }
    if (key == "SEND") {
        sendChat();
        return;
    }
    if (key == "SPACE") {
        if (chatInput.length() < CHAT_MAX_INPUT) chatInput += ' ';
        redrawChat();
        return;
    }
    if (key.length() == 1) {
        if (chatInput.length() < CHAT_MAX_INPUT) chatInput += key;
        redrawChat();
    }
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

    if (questionOpen) {
        if (y >= 0 && y < HEADER_H) {
            if (x >= 0 && x < HDR_BACK_W) {
                closeQuestionScreen();
            } else if (x >= HDR_SET_X) {
                questionOpen = false;
                displayStop();
                settingsOpen = true;
                settingsPage = 0;
                renderMain();
            }
            return true;
        }
        if (x >= Q_BTN_X && x <= Q_BTN_X + Q_BTN_W) {
            if (y >= Q_A_Y && y < Q_A_Y + Q_BTN_H) {
                answerQuestion(0, millis());
                return true;
            }
            if (y >= Q_B_Y && y < Q_B_Y + Q_BTN_H) {
                answerQuestion(1, millis());
                return true;
            }
        }
        if (x >= Q_LATER_X && x <= Q_LATER_X + Q_LATER_W &&
            y >= Q_LATER_Y && y < Q_LATER_Y + Q_LATER_H) {
            closeQuestionScreen();
            return true;
        }
        return true;
    }

    if (chatOpen) {
        if (y >= 0 && y < HEADER_H) {
            if (x >= 0 && x < HDR_BACK_W) {
                closeChat();
            } else if (x >= 126 && x < 148) {
                closeChat();
            } else if (x >= HDR_SET_X) {
                chatOpen = false;
                chatWaiting = false;
                displayStop();
                settingsOpen = true;
                settingsPage = 0;
                renderMain();
            }
            return true;
        }
        String key = displayChatKeyAt(x, y, chatShift, chatSym);
        if (key.length()) handleChatKey(key);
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
        } else if (!settingsOpen && x >= 80 && x < 104) {
            displayStop();
            historyOpen = true;
            historyIndex = 0;
            renderHistory();
        } else if (!settingsOpen && qPendingIcon && x >= 104 && x < 126) {
            openQuestionScreen(millis());
            return true;
        } else if (!settingsOpen && x >= 126 && x < 148) {
            if (!asleep) openChat();
            return true;
        } else if (weatherValid && weatherHasAlerts && x >= HDR_ALERT_X - 2 &&
                   x < HDR_ALERT_X + HDR_ALERT_W + 2) {
            settingsOpen = false;
            settingsPage = 0;
            if (currentMode != MODE_WEATHER) {
                currentMode = MODE_WEATHER;
                settings.mode = (uint8_t)currentMode;
                saveSettings(settings);
            }
            renderMain();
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
        } else {  // page 6: sleep screen / clock chime / pause Groq / playback
            if (row == 0) {
                int idx = settings.sleepStyle;
                if (rightArrow) idx = (idx + 1) % 3;
                else if (leftArrow) idx = (idx + 2) % 3;
                settings.sleepStyle = (uint8_t)idx;
                saveSettings(settings);
                if (asleep) sleepReinitNeeded = true;
            } else if (row == 1) {
                settings.clockChime = !settings.clockChime;
                saveSettings(settings);
            } else if (row == 2) {
                settings.pauseGroq = !settings.pauseGroq;
                saveSettings(settings);
                Serial.printf("[groq] %s\n",
                              settings.pauseGroq ? "paused" : "resumed");
            } else if (row == 3) {
                settings.playback = !settings.playback;
                saveSettings(settings);
                displaySetPlayback(asleep ? false : settings.playback);
                playbackIndex = 0;
                if (!asleep && historyCount() > 0) {
                    const HistoryEntry* e = historyGet(0);
                    if (e) {
                        lastThoughtText = e->text;
                        lastThoughtMood = e->mood;
                        haveThought = true;
                    }
                }
                Serial.printf("[playback] %s\n",
                              settings.playback ? "on" : "off");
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
    String qline = questionPromptLine();
    String chatCtx = chatPromptContext();
    if (chatCtx.length()) {
        if (qline.length()) qline += " ";
        qline += chatCtx;
    }

    BrainReply r = think(settings, mem, category, t, tValid, uptime,
                         firstThoughtThisBoot, rssi, ESP.getFreeHeap(),
                         WiFi.status() == WL_CONNECTED, weatherLine, qline);
    reconcileServerQuota(r.quotaLimit, r.quotaRemaining);

    if (r.ok) {
        memoryAddThought(mem, r.thought, r.mood, r.wonder, t);
        lastThoughtText = r.thought;
        lastThoughtMood = r.mood;
        haveThought = true;
        playbackIndex = 0;
        historyAdd(r.thought, r.mood, t > 0 ? (uint32_t)t : 0);
        if (!settingsOpen && !historyOpen && !questionOpen && !chatOpen &&
            !announceActive) {
            displayStartTyping(r.thought, r.mood, nowMs, currentMode);
            displayNewThoughtHint(r.mood);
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
        if (q.pendingTell) {
            q.pendingTell = false;
            saveQuestionState();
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
    refreshHeader();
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
    String extra = questionPromptLine();
    String chatCtx = chatPromptContext();
    if (chatCtx.length()) {
        if (extra.length()) extra += " ";
        extra += chatCtx;
    }
    String p = buildPrompt(settings, mem, cat, tv ? ep : (time_t)0, tv,
                           millis() - bootMs, firstThoughtThisBoot, rssi,
                           ESP.getFreeHeap(), WiFi.status() == WL_CONNECTED,
                           weatherLine, extra);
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
        questionOpen = false;
        chatOpen = false;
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
    displaySetPlayback(settings.playback);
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
    loadAlertState();
    loadQuestionState();
    chatLoad();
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
        questionOpen = false;
        chatOpen = false;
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

    uint32_t curLocalDay = 0;
    if (timeValid) {
        curLocalDay = localDayKey(cachedEpoch);
        qPendingIcon = (q.q[0] != '\0' && q.answer < 0 &&
                        q.dayKey == curLocalDay);
    } else {
        qPendingIcon = (q.q[0] != '\0' && q.answer < 0);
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

    // ---- local hour boundary tracking (for clock chime) --------------------
    bool newHour = false;
    if (timeValid) {
        struct tm* ltp = localtime(&cachedEpoch);
        if (ltp) {
            uint32_t hk = (uint32_t)((ltp->tm_year + 1900) * 1000000UL +
                                     (ltp->tm_mon + 1) * 10000UL +
                                     ltp->tm_mday * 100UL + ltp->tm_hour);
            if (lastChimeHourKey == 0)
                lastChimeHourKey = hk;
            else if (hk != lastChimeHourKey) {
                lastChimeHourKey = hk;
                newHour = true;
            }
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
        if (questionOpen) questionOpen = false;
        if (chatOpen) chatOpen = false;
        bool overlay = settingsOpen || editorOpen || historyOpen;
        if (!asleep) {
            asleep = true;
            announceActive = false;
            displaySetPlayback(false);
            playbackIndex = 0;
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
            drawAppHeader(true);
            displayClearContent();
            sleepReinitNeeded = false;
            nextCannedAt = 0;
            if (activeSleepStyle == 0) {
                saverSetHole(false);
                sleepVisualActive = false;
                nextCannedAt = nowMs + 2500UL;
            } else if (activeSleepStyle == 1) {
                // Sleep VISUAL: calm border savers + center window with canned
                // messages, same layout as Mode 5.
                saverSetHole(true, WIN_X, WIN_Y, WIN_W, WIN_H);
                sleepVisualActive = true;
                int s = pickSaver(true, lastSleepSaver);
                lastSleepSaver = s;
                startSaver(s, nowMs);
                updateSaver(nowMs);
                displayShowStatic("", "", MODE_SCREEN);
                nextCannedAt = nowMs + 2500UL;
                sleepPhaseUntil = nowMs + randomSaverIntervalMs();
            } else {
                saverSetHole(false);
                sleepVisualActive = true;
                int s = pickSaver(true, lastSleepSaver);
                lastSleepSaver = s;
                startSaver(s, nowMs);
                updateSaver(nowMs);
                sleepPhaseUntil = nowMs + (2UL + (esp_random() % 9UL)) * 60000UL;
            }
        }
        if (sleepVisualActive) {
            if (nowMs >= sleepPhaseUntil) {
                if (activeSleepStyle == 2) {
                    // MIX -> canned phase
                    stopSaver();
                    sleepVisualActive = false;
                    displayStop();
                    drawAppHeader(true);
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
                if (activeSleepStyle == 1) {
                    if (!displayTypingActive() && nowMs >= nextCannedAt) {
                        String text, mood;
                        getSleepCanned(sleepCannedIndex, text, mood);
                        sleepCannedIndex = (sleepCannedIndex + 1) % sleepCannedCount();
                        lastThoughtText = text;
                        lastThoughtMood = mood;
                        haveThought = true;
                        displayStartTyping(text, mood, nowMs, MODE_SCREEN);
                        displayMoodLed(mood);
                        lastThoughtShownAt = nowMs;
                        nextCannedAt = nowMs + 55000UL + (esp_random() % 45000UL);
                        Serial.println("[sleep] visual canned message");
                    }
                    displayUpdate(nowMs);
                }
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
            drawAppHeader(true);
            displayClearContent();
            saverSetHole(false);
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
            int cannedMode = (currentMode == MODE_SCREEN ||
                              currentMode == MODE_SCENE)
                                 ? MODE_CALM
                                 : currentMode;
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
        displaySetPlayback(settings.playback);
        playbackIndex = 0;
        displayStop();
        haveThought = false;
        displayLedOff();
        setBacklight(220);
        if (!historyOpen) renderMain();
        nextThoughtAt = nowMs + 5000UL;
        lastThoughtShownAt = nowMs;
        Serial.println("[sleep] waking up");
    }

    // ---- question of the day: create at first awake loop of a new local day --
    if (timeValid && curLocalDay != 0 && q.dayKey != curLocalDay &&
        !q.pendingTell) {
        createQuestionForDay(curLocalDay, cachedEpoch);
        qPendingIcon = true;
        refreshHeader();
    }

    // ---- NWS weather alerts (not Groq; free NWS endpoint) -------------------
    maybeFetchWeather(nowMs);

    // ---- one-time alert notice / hourly clock chime -------------------------
    bool overlayNow =
        settingsOpen || editorOpen || historyOpen || questionOpen || chatOpen;
    if (!overlayNow) {
        maybeAnnounceAlert(nowMs);
        if (!announceActive && newHour && settings.clockChime) {
            startChime(nowMs);
        }
    }
    if (announceActive) {
        if (overlayNow) {
            announceActive = false;
        } else if (nowMs < announceUntil) {
            setBacklight(255);
            delay(8);
            return;
        } else {
            announceActive = false;
            renderMain();
        }
    }
    // ---- pending question popup (auto-shows once per day; "/" icon reopens) --
    if (!questionOpen && !q.shown && q.q[0] != '\0' && q.answer < 0 &&
        curLocalDay != 0 && q.dayKey == curLocalDay && !settingsOpen &&
        !editorOpen && !historyOpen && !chatOpen) {
        openQuestionScreen(nowMs);
        delay(8);
        return;
    }
    if (questionOpen) {
        if (nowMs >= questionUntil) {
            closeQuestionScreen();
        } else {
            setBacklight(255);
            delay(8);
            return;
        }
    }
    if (chatOpen) {
        setBacklight(255);
        delay(8);
        return;
    }
    updateNextThoughtText(nowMs);

    // ---- Mode 5 screensaver (auto-advance every 2-20 minutes) ---------------
    if (currentMode == MODE_SCREEN && !settingsOpen && !editorOpen &&
        !historyOpen && !questionOpen && !chatOpen) {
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

    // ---- playback: incoming message, then previous memories newest -> oldest
    if (settings.playback && haveThought && !settingsOpen && !editorOpen &&
        !historyOpen && !questionOpen && !chatOpen && !announceActive &&
        !asleep) {
        if (displayTakePlaybackDue()) {
            int nextIdx = playbackIndex + 1;
            if (nextIdx < historyCount()) {
                const HistoryEntry* e = historyGet(nextIdx);
                if (e) {
                    playbackIndex = nextIdx;
                    lastThoughtText = e->text;
                    lastThoughtMood = e->mood;
                    displayStartTyping(lastThoughtText, lastThoughtMood, nowMs,
                                       currentMode);
                    displayMoodLed(lastThoughtMood);
                    lastThoughtShownAt = nowMs;
                    Serial.printf("[playback] %d/%d (%s)\n", nextIdx,
                                  historyCount(), lastThoughtMood.c_str());
                }
            } else {
                Serial.println("[playback] reached oldest");
            }
        }
    }

    uint8_t desired;
    if (settingsOpen || editorOpen || historyOpen || displayTypingActive()) {
        desired = 255;
    } else if (currentMode == MODE_SCREEN) {
        desired = 220;
    } else if (currentMode == MODE_SCENE) {
        desired = 255;  // always keep the room scene readable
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
        !settingsOpen && !editorOpen && !historyOpen && !questionOpen &&
        !chatOpen && !announceActive && (!settings.pauseGroq || forceThink)) {
        bool forced = forceThink;
        forceThink = false;
        doThought(nowMs, timeValid, cachedEpoch, forced);
    }

    delay(8);
}
