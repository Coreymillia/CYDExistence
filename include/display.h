#pragma once
#include <Arduino.h>

void displayBegin(bool invert, bool colorSwap);
void displaySetInvert(bool invert);
void displaySetColorSwap(bool swap);
void displayBacklight(uint8_t level);   // 0..255
void displayLedOff();
void displayMoodLed(const String& mood);

// Full-screen boot/setup/status screens
void displayShowMessage(const String& line1, const String& line2,
                        uint16_t color565);
void displayShowSetup(const String& ssid, const String& ip, bool invertOn);

// Main app chrome
void displayDrawHeader(int mode, bool settingsActive);
void displayClearContent();
void displayStop();
void displayDrawSettings(bool invertOn, bool colorSwapOn, bool demoOn);

// Thought views (draw inside the content area, below the header)
void displayStartTyping(const String& text, const String& mood, uint32_t now,
                        int mode);
void displayShowStatic(const String& text, const String& mood, int mode);
void displayUpdate(uint32_t now);

bool displayTypingActive();
bool displayCursorBlinking();
uint16_t displayMoodColor(const String& mood);
