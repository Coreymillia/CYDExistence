#pragma once
#include <Arduino.h>
#include "settings.h"

struct WeatherResult {
    bool ok = false;
    bool hasAlerts = false;
    String summary;   // concise one-line alert summary (empty if none)
    int httpCode = 0;
    String error;
};

// Fetches active NWS alerts for the device's configured latitude/longitude.
// Free, no API key; US locations only. Blocking HTTPS GET (call while idle).
WeatherResult weatherFetch(const Settings& s);
