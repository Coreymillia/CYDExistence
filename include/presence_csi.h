#pragma once
#include <Arduino.h>

// Diagnostic WiFi-CSI presence probe (router ping + CSI motion model).
// Runs on the existing station connection without disconnecting from WiFi.
void presenceCsiStart();
void presenceCsiStop();
void presenceCsiTick();
void presenceCsiCommand(const String& cmd);
bool presenceCsiRunning();
void presenceCsiSetVerbose(bool on);
bool presenceCsiTakeEvent();
bool presenceCsiPresent();
