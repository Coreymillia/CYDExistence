#pragma once
#include <Arduino.h>

class Arduino_GFX;
Arduino_GFX* displayGetGfx();
const char* displaySleepStyleName(uint8_t idx);

void displayBegin(bool invert, bool colorSwap);
void displaySetInvert(bool invert);
void displaySetColorSwap(bool swap);
void displaySetColors(uint8_t bgIndex, uint8_t textIndex);
void displaySetOptions(bool typewriter, bool effects, uint8_t scrollSpeed);
void displaySetClock(bool use24h, bool showSeconds, bool showUtc);
void displaySetWeatherData(bool valid, const String& headline,
                           const String& detail, const String& wind,
                           const String& nextLine, const String& iconKind,
                           const String& alertText, bool hasAlert);
const char* displayScrollSpeedName(uint8_t idx);
const char* displayBgName(uint8_t idx);
const char* displayTextName(uint8_t idx);
uint8_t displayBgCount();
uint8_t displayTextCount();

void displayBacklight(uint8_t level);   // 0..255
// Release optional off-screen canvases to free heap for BLE-only memory
// pressure (used by the PixelJoy proof of concept; reboot restores them).
void displayReleaseCanvases();
void displayAllocateCanvases();
// Fast single-window RGB565 blit from a row-major RAM buffer.
void displayBlitRGB565(int16_t x, int16_t y, const uint16_t* pixels,
                       int16_t w, int16_t h);
void displayLedOff();
void displayMoodLed(const String& mood);

// Full-screen boot/setup/status screens
void displayShowMessage(const String& line1, const String& line2,
                        uint16_t color565);
void displayShowSetup(const String& ssid, const String& ip, bool invertOn);

// Main app chrome
void displayDrawHeader(int mode, bool settingsActive, int settingsPage,
                       uint16_t used, uint16_t budget, const String& quotaTag,
                       bool demoMode, bool sleeping, bool alertActive,
                       bool questionPending);
void displayClearContent();
void displayStop();
void displayClearAll(int mode);
void displayDrawSettingsPage(int page, bool invertOn, bool colorSwapOn,
                             bool demoOn, int wakeMin, int sleepMin,
                             uint8_t bgIdx, uint8_t textIdx, uint16_t budget,
                             const String& lat, const String& lon,
                             bool typewriterOn, bool effectsOn,
                             uint8_t scrollSpeed, const String& tzLabel,
                             bool clock24h, bool clockSeconds,
                             bool clockShowUtc, uint8_t sleepStyle,
                             bool clockChimeOn, bool pauseGroqOn,
                             bool playbackOn, const String& contentSource,
                             uint8_t nwsMixPerDay, bool sdEnabledOn,
                             const String& modelLabel,
                             uint8_t modelSoftLimit,
                             const String& providerLabel,
                             bool deepseekKeySet,
                             bool deepseekPeakSaver,
                             bool pjEnabled,
                             const String& pjColorName,
                             const String& pjSpeedName,
                             uint8_t mixMask);
void displayDrawEditor(const String& title, const String& value);
const char* displayEditorKeyLabel(int idx);  // 0..15, row-major
void displayDrawHistory(const String& text, const String& mood,
                        const String& timeStr, int index, int count);
void displayShowNotice(const String& headline, const String& body,
                       const String& sub1, const String& sub2,
                       const String& sub3, uint16_t accent, bool alerting);
void displayShowQuestion(const String& question, const String& optA,
                         const String& optB);
void displayShowCheckIn(const String& question);
struct TriviaState;
void displayDrawTrivia(const TriviaState& t, const String& status,
                       bool waiting);
void displayDrawChat(const String& input, const String& reply,
                     const String& status, bool waiting, bool shift, bool sym);
String displayChatKeyAt(int x, int y, bool shift, bool sym);
void displaySetNextThoughtText(const String& text);

// Thought views (draw inside the content area, below the header)
void displayStartTyping(const String& text, const String& mood, uint32_t now,
                        int mode);
void displayShowStatic(const String& text, const String& mood, int mode);
// Dedicated canned sleep screen: canned text (top), clock, weather + alert.
void displayStartSleepCanned(const String& text, const String& mood,
                             uint32_t now);
void displayUpdate(uint32_t now);

// Playback mode: when on, modes signal once after a message's display cycle
// instead of looping the same text; main advances to the next older memory.
void displaySetPlayback(bool on);
bool displayTakePlaybackDue();

// Brief subtle header dot marking a newly arrived live thought.
void displayNewThoughtHint(const String& mood);
// Show Mote's antenna radio-wave animation while CSI sensing is running.
void displaySetPresenceSignal(bool on);

bool displayTypingActive();
bool displayCursorBlinking();
uint16_t displayMoodColor(const String& mood);
