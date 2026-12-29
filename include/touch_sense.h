#pragma once
#include <Arduino.h>

struct TouchEvents {
    uint8_t taps = 0;      // completed short touches
    bool longHold = false; // finger held ~3s (open setup)
};

void touchBegin();
TouchEvents touchPoll(uint32_t now);
