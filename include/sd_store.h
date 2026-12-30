#pragma once
#include <Arduino.h>

// Optional SD card life log. If the card is absent or removed, all operations
// become safe no-ops and the rest of the device keeps using NVS.
void sdInit();
void sdSetEnabled(bool on);
void sdTick();
bool sdReady();
bool sdLogEvent(const char* type, const String& field1, const String& field2,
                uint32_t epoch = 0);
String sdLifeContext();
String sdStatus();
