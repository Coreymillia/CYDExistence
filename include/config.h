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
#define DEF_BUDGET 300
#define MAX_BUDGET 300
#define DEF_BG_COLOR   0
#define DEF_TEXT_COLOR 0

// Groq free tier provides separate request quotas per model (observed 100/day
// per model). The device rotates across three free models with automatic
// failover, for up to 300 requests/day when all three are available.
#define GROQ_ENDPOINT "https://api.groq.com/openai/v1/chat/completions"
#define GROQ_MODEL_DAILY_LIMIT 100   // fallback until server headers report a limit
#define GROQ_MODEL_COUNT 3
#define DEF_MODEL_SOFT_LIMIT 90      // switch models at 90/100, leaving 10 spare
#define MIN_MODEL_SOFT_LIMIT 10
#define MAX_MODEL_SOFT_LIMIT 100
#define GROQ_MODEL    "openai/gpt-oss-20b"

// ---- optional paid provider (DeepSeek) ------------------------------------
#define PROVIDER_GROQ 0
#define PROVIDER_DEEPSEEK 1
#define PROVIDER_COUNT 2
#define DEEPSEEK_ENDPOINT "https://api.deepseek.com/chat/completions"
#define DEEPSEEK_MODEL "deepseek-flash"  // Flash only; thinking disabled below
// Keep paid requests short so they cannot ramble or block the UI for long.
#define DEEPSEEK_MAX_COMPLETION_TOKENS 240
#define GROQ_MAX_COMPLETION_TOKENS 512
#define CHAT_MAX_COMPLETION_TOKENS 320
#define TRIVIA_MAX_COMPLETION_TOKENS 360
// Project-wide ceiling for a single Groq request (prompt + completion).
// Completion caps are reduced when the prompt is large. The estimate allows
// enough completion tokens for gpt-oss hidden reasoning as well as the reply.
#define GROQ_REQUEST_TOKEN_CAP 2000
static inline int groqCompletionBudget(size_t promptChars,
                                       int configuredMax) {
    int promptEst = (int)(promptChars / 4) + 64;
    int avail = GROQ_REQUEST_TOKEN_CAP - promptEst;
    if (avail > configuredMax) avail = configuredMax;
    if (avail < 128) avail = 128;
    return avail;
}

// NWS active weather alerts (free, no API key, US only)
#define NWS_ENDPOINT "https://api.weather.gov/alerts/active?point="
#define WEATHER_REFRESH_MS (20UL * 60UL * 1000UL)
#define WEATHER_RETRY_MS   (5UL * 60UL * 1000UL)

// ---- touch calibration (same raw range as the working Cosmic project) ------
#define TS_MINX 200
#define TS_MAXX 3800
#define TS_MINY 200
#define TS_MAXY 3800

// ---- on-device UI geometry ------------------------------------------------
#define HEADER_H 28
#define HDR_BACK_W 40
#define HDR_FWD_W  40   // forward button spans HDR_BACK_W .. HDR_BACK_W+HDR_FWD_W
#define HDR_SET_X  272
#define HDR_ALERT_X 188
#define HDR_ALERT_W 26
#define HDR_REFRESH_X 172
#define HDR_REFRESH_W 18

// Question-of-the-day card
#define Q_BTN_X 10
#define Q_BTN_W 300
#define Q_BTN_H 34
#define Q_A_Y 126
#define Q_B_Y 164
#define Q_LATER_X 100
#define Q_LATER_Y 202
#define Q_LATER_W 120
#define Q_LATER_H 24

// Chat keyboard geometry (below header, 320x212 content)
#define CHAT_INPUT_X 6
#define CHAT_INPUT_Y 82
#define CHAT_INPUT_W 308
#define CHAT_INPUT_H 28
#define CHAT_KB_X 4
#define CHAT_KB_Y 116
#define CHAT_KEY_H 27
#define CHAT_KEY_GAP 2
#define CHAT_ROW_GAP 3
#define CHAT_MAX_INPUT 120

// Trivia screen layout (content area, global screen coordinates)
#define TRIVIA_CARD_X 8
#define TRIVIA_CARD_Y 54
#define TRIVIA_CARD_W 304
#define TRIVIA_CARD_H 64
#define TRIVIA_OPT_X0 8
#define TRIVIA_OPT_X1 162
#define TRIVIA_OPT_W 150
#define TRIVIA_OPT_Y0 122
#define TRIVIA_OPT_Y1 160
#define TRIVIA_OPT_H 34
#define TRIVIA_GAME_X 100
#define TRIVIA_GAME_Y 200
#define TRIVIA_GAME_W 120
#define TRIVIA_GAME_H 28
#define TRIVIA_NEXT_X 8
#define TRIVIA_NEXT_Y 180
#define TRIVIA_NEXT_W 190
#define TRIVIA_NEXT_H 32
#define TRIVIA_RESET_X 204
#define TRIVIA_RESET_Y 180
#define TRIVIA_RESET_W 108
#define TRIVIA_RESET_H 32
#define TRIVIA_CAT_X0 8
#define TRIVIA_CAT_X1 164
#define TRIVIA_CAT_W 148
#define TRIVIA_CAT_Y0 94
#define TRIVIA_CAT_Y1 128
#define TRIVIA_CAT_Y2 162
#define TRIVIA_CAT_H 30
#define TRIVIA_CAT_WORDS_X 86

// Check-in prompt card (content area, global screen coordinates)
#define CHECKIN_CARD_X 14
#define CHECKIN_CARD_Y 42
#define CHECKIN_CARD_W 292
#define CHECKIN_CARD_H 176
#define CHECKIN_Q_Y 84
#define CHECKIN_HINT_Y 148
#define CHECKIN_BTN_Y 172
#define CHECKIN_BTN_H 32
#define CHECKIN_ANSWER_X 30
#define CHECKIN_ANSWER_W 122
#define CHECKIN_IGNORE_X 168
#define CHECKIN_IGNORE_W 122

// Mode 5 centered text window (global screen coordinates)
#define WIN_X 34
#define WIN_Y 60
#define WIN_W 252
#define WIN_H 148
#define WIN_VIEW_X 40
#define WIN_VIEW_Y 66
#define WIN_VIEW_W 240
#define WIN_VIEW_H 136

// Settings rows
#define SET_ROW_X    10
#define SET_ROW_W    300
#define SET_ROW_Y    36
#define SET_ROW_H    32
#define SET_ROW_GAP  36
#define SET_ROW_COUNT 5
#define SETTINGS_PAGES 11

// Arrow hit zones inside an adjustable settings row (offsets from SET_ROW_X)
#define SET_ARROW_LEFT_OFF  242
#define SET_ARROW_LEFT_W    26
#define SET_ARROW_RIGHT_OFF 272
#define SET_ARROW_RIGHT_W   26

// Split bottom bar (same y as row 4)
#define SET_BACK_X 10
#define SET_BACK_W 148
#define SET_NEXT_X 162
#define SET_NEXT_W 148

// On-device coordinate editor keypad
#define ED_FIELD_X 10
#define ED_FIELD_Y 38
#define ED_FIELD_W 300
#define ED_FIELD_H 30
#define ED_KEY_X0 10
#define ED_KEY_Y0 84
#define ED_KEY_W 72
#define ED_KEY_H 34
#define ED_KEY_GAPX 4
#define ED_KEY_GAPY 4
#define ED_COLS 4
#define ED_ROWS 4

// Setup-portal on-device buttons
#define SETUP_BTN_Y      184
#define SETUP_BTN_H      36
#define SETUP_INVERT_X   10
#define SETUP_INVERT_W   148
#define SETUP_SKIP_X     162
#define SETUP_SKIP_W     148

// Persistent memory limits
#define MAX_THOUGHT_CHARS 360
#define MAX_WONDER_CHARS  90
#define RECENT_THOUGHTS   3
#define MAX_WONDERS       3
#define WONDER_TTL_THOUGHTS 10
#define ALERT_MAX_PER_DAY 2

// Content source (independent of display mode)
#define CONTENT_CHATBOT    0
#define CONTENT_WIKI       1
#define CONTENT_JOKES      2
#define CONTENT_QUOTES     3
#define CONTENT_MIX        4
#define CONTENT_NWS        5
#define CONTENT_SOURCE_COUNT 6
// MIX deck enable bits (bit = content kind: CHATBOT/WIKI/JOKES/QUOTES)
#define MIX_BIT(kind) (1u << (kind))
#define DEF_MIX_MASK 0x0B   // CHATBOT + WIKI + QUOTES; JOKES off by default
#define DEF_NWS_MIX_PER_DAY 2
#define MAX_NWS_MIX_PER_DAY 100

// Modes
#define MODE_CALM  1
#define MODE_ROBOT 2
#define MODE_CLOCK 3
#define MODE_WEATHER 4
#define MODE_SCREEN 5
#define MODE_SCENE  6
#define MODE_PRESENCE 7
#define MODE_TRIVIA 8
#define MODE_MAX   8

// Setup portal
#define PORTAL_IP "192.168.4.1"

// NVS namespaces
#define NVS_CFG "cydexist"
#define NVS_MEM "existence"
