#pragma once
#include <Arduino.h>
#include "settings.h"

// PixelJoy BLE LED panel support.
void pixelJoyScan();
// Connect (saved panel or scan if allowScan), upload the full message in
// panel-sized chunks, and send SHOW_TEXT. Updates settings.pjAddress/pjModel
// when discovered by a scan.
bool pixelJoySendMessage(Settings& s, const String& text, bool allowScan);
bool pixelJoyBleActive();
uint8_t pixelJoyColorCount();
const char* pixelJoyColorName(uint8_t idx);
const char* pixelJoySpeedName(uint8_t idx);
