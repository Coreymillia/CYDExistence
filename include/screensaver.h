#pragma once
#include <Arduino.h>

enum SaverId {
    SAVER_DEEPSTARS = 0,
    SAVER_GALAXY,
    SAVER_SONAR,
    SAVER_SPOTLIGHT,
    SAVER_GEARS,
    SAVER_WORMHOLE,
    SAVER_TOASTERS,
    SAVER_COUNT
};

int saverCount();
const char* saverName(int id);
bool saverIsCalm(int id);   // calm set allowed in sleep screensaver

// Draws the saver into the content area below the header (320x212).
// elapsedMs = milliseconds since this saver started; reset = first frame.
void saverDraw(int id, uint32_t elapsedMs, bool reset);

// When enabled, the saver draws only outside the given rectangle (used for
// the centered Mode 5 text window). Disable for full-screen savers.
void saverSetHole(bool enabled, int x = 0, int y = 0, int w = 0, int h = 0);
