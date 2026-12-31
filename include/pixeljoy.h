#pragma once
#include <Arduino.h>

// Stage-2 PixelJoy BLE proof of concept.
// Scans for PixelJoy P0xx panels and optionally sends a short test text.
void pixelJoyScan();
bool pixelJoySendText(const String& text);
bool pixelJoyBleActive();
