#pragma once
#include <Arduino.h>

void displayBegin(bool invert);
void displaySetInvert(bool invert);
void displayBacklight(uint8_t level);   // 0..255
void displayLedOff();
void displayMoodLed(const String& mood);

void displayClear();
void displayShowMessage(const String& line1, const String& line2,
                        uint16_t color565);
void displayShowSetup(const String& ssid, const String& ip);

// Starts a thought: clears the screen, pauses with a blinking cursor, then
// reveals the text progressively.
void displayStartTyping(const String& text, const String& mood, uint32_t now);

// Call every loop. Handles reveal timing and the finishing cursor blink.
void displayUpdate(uint32_t now);

bool displayTypingActive();
bool displayCursorBlinking();

uint16_t displayMoodColor(const String& mood);
