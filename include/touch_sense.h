#pragma once
#include <Arduino.h>

struct TouchEvents {
    uint8_t taps = 0;      // completed short touches
    bool longHold = false; // finger held ~3s (open setup)
    int x = -1;            // mapped screen coordinate of the touch
    int y = -1;
    int rawX = 0;
    int rawY = 0;
};

void touchBegin();
TouchEvents touchPoll(uint32_t now);
