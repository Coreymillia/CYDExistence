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

struct ForecastResult {
    bool ok = false;
    String periodName;    // e.g. Today
    String shortForecast; // e.g. Mostly Sunny
    String temp;          // e.g. 72F
    String wind;          // e.g. SW 8 mph
    String iconKind;      // sun/partly/cloud/rain/snow/storm/fog/wind/moon
    String nextName;
    String nextShort;
    String nextTemp;
    int httpCode = 0;
    String error;
};

ForecastResult weatherFetchForecast(const Settings& s);
