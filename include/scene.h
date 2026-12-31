#pragma once
#include <Arduino.h>

// Mode 6 "Window at Night" scene: room, animated Mote character, and a
// speech bubble. Everything is drawn locally with no extra Groq requests.
void sceneStart(const String& text, const String& mood, uint32_t now,
                bool animate, bool typewriter);
void sceneUpdate(uint32_t now);
void sceneStop();
void sceneReleaseCanvas();
bool sceneTypingActive();
void sceneSetOneShot(bool on);
bool sceneTakePlaybackDue();
void sceneSetWeather(bool valid, const String& kind);
void sceneSetPresenceSignal(bool on);
void sceneSetNextThoughtText(const String& text);
