#pragma once
#include <Arduino.h>

// ---- CYD hardware (same pinout as the working Cosmic-CYD project) ----------
#define GFX_DC   2
#define GFX_CS   15
#define GFX_SCK  14
#define GFX_MOSI 13
#define GFX_MISO 12
#define GFX_BL   21
#define GFX_ROTATION 1

#define SCREEN_W 320
#define SCREEN_H 240

// XPT2046 resistive touch - independent VSPI bus on this board
#define TOUCH_CS   33
#define TOUCH_IRQ  36
#define TOUCH_SCK  25
#define TOUCH_MOSI 32
#define TOUCH_MISO 39

// RGB LED, active LOW
#define LED_R 4
#define LED_G 16
#define LED_B 17

// ---- defaults / choices ---------------------------------------------------
#define APP_NAME "CYD-Existence"
#define AP_SSID  "CYD-Existence-Setup"

#define DEF_WAKE   "08:00"
#define DEF_SLEEP  "23:00"
#define DEF_TZ     "EST5EDT,M3.2.0,M11.1.0"
#define DEF_BUDGET 75
#define MAX_BUDGET 75

// Groq free tier is 100 requests/day shared by a key. We cap the device at 75
// and leave 25 as breathing room / other use.
#define GROQ_ENDPOINT "https://api.groq.com/openai/v1/chat/completions"
#define GROQ_MODEL    "openai/gpt-oss-20b"
#define GROQ_MAX_COMPLETION_TOKENS 320

// Persistent memory limits
#define MAX_THOUGHT_CHARS 250
#define MAX_WONDER_CHARS  90
#define RECENT_THOUGHTS   5
#define MAX_WONDERS       3

// Setup portal
#define PORTAL_IP "192.168.4.1"

// NVS namespaces
#define NVS_CFG "cydexist"
#define NVS_MEM "existence"
