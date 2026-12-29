#include "display.h"
#include "config.h"
#include "settings.h"
#include <Arduino_GFX_Library.h>
#include <display/Arduino_ILI9341.h>
#include <canvas/Arduino_Canvas_Mono.h>
#include <math.h>
#include <string.h>

// ---- display hardware (same wiring as the working Cosmic-CYD project) -----
static Arduino_DataBus* bus =
    new Arduino_HWSPI(GFX_DC, GFX_CS, GFX_SCK, GFX_MOSI, GFX_MISO);

// Arduino_GFX has no runtime RGB/BGR API, so subclass the ILI9341 driver and
// re-issue MADCTL with/without the BGR bit (same technique as SquachWatch).
class ExistenceDisplay : public Arduino_ILI9341 {
public:
    ExistenceDisplay(Arduino_DataBus* b, int8_t rst, uint8_t r)
        : Arduino_ILI9341(b, rst, r) {}

    void setColorSwap(bool swap) {
        colorSwap = swap;
        setRotation(_rotation);
    }

    void setRotation(uint8_t r) override {
        Arduino_ILI9341::setRotation(r);
        if (!colorSwap) return;
        uint8_t bits;
        switch (_rotation) {
            case 1: bits = (ILI9341_MADCTL_MV); break;
            case 2: bits = (ILI9341_MADCTL_MY); break;
            case 3: bits = (ILI9341_MADCTL_MX | ILI9341_MADCTL_MY |
                            ILI9341_MADCTL_MV); break;
            default: bits = (ILI9341_MADCTL_MX); break;
        }
        _bus->beginWrite();
        _bus->writeC8D8(ILI9341_MADCTL, bits);
        _bus->endWrite();
    }

    // Fast 1-bit bitmap blit: sets the window once and streams RGB565 rows.
    // Used for the mode-2 scrolling text viewport (much faster than per-pixel
    // drawBitmap, which re-sets the address window for every pixel).
    void blitMono(int16_t x, int16_t y, const uint8_t* bitmap, int16_t w,
                  int16_t h, uint16_t fg, uint16_t bg) {
        if (!bitmap || w <= 0 || h <= 0 || w > SCREEN_W) return;
        int16_t byteW = (w + 7) / 8;
        static uint32_t rowBuf[SCREEN_W / 2];
        uint8_t* bytes = (uint8_t*)rowBuf;
        _bus->beginWrite();
        writeAddrWindow(x, y, w, h);
        for (int16_t j = 0; j < h; j++) {
            const uint8_t* row = bitmap + (int32_t)j * byteW;
            uint8_t* out = bytes;
            for (int16_t i = 0; i < w; i++) {
                bool on = (row[i >> 3] & (0x80 >> (i & 7))) != 0;
                uint16_t c = on ? fg : bg;
                *out++ = (uint8_t)(c >> 8);
                *out++ = (uint8_t)(c & 0xFF);
            }
            _bus->writeBytes(bytes, (uint32_t)w * 2);
        }
        _bus->endWrite();
    }

private:
    bool colorSwap = false;
};

static ExistenceDisplay* gfx =
    new ExistenceDisplay(bus, GFX_NOT_DEFINED, GFX_ROTATION);

// Arduino_Canvas_Mono does not bounds-check writePixelPreclipped, so a text
// line partially scrolled past the top of the viewport (negative y) would
// write before the framebuffer. This subclass clips safely.
class SafeCanvasMono : public Arduino_Canvas_Mono {
public:
    SafeCanvasMono(int16_t w, int16_t h)
        : Arduino_Canvas_Mono(w, h, nullptr) {}

    void writePixelPreclipped(int16_t x, int16_t y, uint16_t color) override {
        if (x < 0 || y < 0 || x >= _canvas_width || y >= _canvas_height) return;
        Arduino_Canvas_Mono::writePixelPreclipped(x, y, color);
    }
};

// ---- LEDC channels ---------------------------------------------------------
static const uint8_t BL_CH = 7;
static const uint8_t LED_R_CH = 4;
static const uint8_t LED_G_CH = 5;
static const uint8_t LED_B_CH = 6;

// ---- colours ---------------------------------------------------------------
static const uint16_t HDR_LINE = RGB565(40, 52, 62);
static const uint16_t HDR_ICON = RGB565(190, 205, 215);
static const uint16_t HDR_ACTIVE = RGB565(80, 220, 220);
static const uint16_t BTN_BG = RGB565(30, 38, 46);
static const uint16_t BTN_BORDER = RGB565(86, 102, 116);
static const uint16_t BTN_TEXT = RGB565(230, 238, 244);
static const uint16_t BTN_NEUTRAL = RGB565(122, 128, 136);
static const uint16_t BTN_NEUTRAL_BORDER = RGB565(206, 212, 220);
static const uint16_t ARROW_BG = RGB565(42, 52, 62);
static const uint16_t FACE_BG = RGB565(22, 30, 38);
static const uint16_t FACE_EAR = RGB565(38, 50, 62);
static const uint16_t FACE_EYE = RGB565(232, 240, 246);
static const uint16_t FACE_PUPIL = RGB565(14, 20, 28);
static const uint16_t FACE_MOUTH = RGB565(8, 12, 16);
static const uint16_t FACE_TEETH = RGB565(220, 230, 236);
static const uint16_t TEAR_COLOR = RGB565(120, 210, 255);

// ---- user-selectable palettes ---------------------------------------------
static const uint16_t BG_PALETTE[] = {
    RGB565(0, 0, 0),       // BLACK
    RGB565(8, 16, 32),     // MIDNIGHT
    RGB565(6, 24, 14),     // FOREST
    RGB565(20, 10, 30),    // PLUM
    RGB565(20, 20, 22),    // CHARCOAL
    RGB565(4, 24, 28),     // DEEP TEAL
};
static const char* BG_NAMES[] = {
    "BLACK", "MIDNIGHT", "FOREST", "PLUM", "CHARCOAL", "DEEP TEAL"
};
static const uint8_t BG_COUNT = sizeof(BG_PALETTE) / sizeof(BG_PALETTE[0]);

static const uint16_t TEXT_PALETTE[] = {
    0xFFFF, 0xFFFF, RGB565(80, 230, 230), RGB565(120, 240, 150),
    RGB565(255, 200, 90), RGB565(180, 150, 255), RGB565(255, 150, 200),
    RGB565(255, 120, 100)
};
static const char* TEXT_NAMES[] = {
    "MOOD", "WHITE", "CYAN", "GREEN", "AMBER", "VIOLET", "ROSE", "RED"
};
static const uint8_t TEXT_COUNT = sizeof(TEXT_PALETTE) / sizeof(TEXT_PALETTE[0]);

static uint16_t bgColor = 0x0000;
static uint8_t textColorIdx = 0;

uint8_t displayBgCount() { return BG_COUNT; }
uint8_t displayTextCount() { return TEXT_COUNT; }
const char* displayBgName(uint8_t idx) {
    return BG_NAMES[idx < BG_COUNT ? idx : 0];
}
const char* displayTextName(uint8_t idx) {
    return TEXT_NAMES[idx < TEXT_COUNT ? idx : 0];
}

void displaySetColors(uint8_t bgIndex, uint8_t textIndex) {
    if (bgIndex >= BG_COUNT) bgIndex = 0;
    if (textIndex >= TEXT_COUNT) textIndex = 0;
    bgColor = BG_PALETTE[bgIndex];
    textColorIdx = textIndex;
}

// ---- layout (set per mode) -------------------------------------------------
static int layoutMode = MODE_CALM;
static uint8_t fontSize = 2;
static int charW = 12, charH = 16, lineH = 18;
static int marginX = 14, textTop = HEADER_H + 8;
static int charsPerLine = 24, maxLines = 10;
static int cursorOX = 2, cursorOY = 3, cursorW = 8, cursorH = 11;

// mode 2: robot takes the upper ~1/3, big text scrolls in the lower viewport
static const int M2_TEXT_Y = 136;
static const int M2_TEXT_H = SCREEN_H - M2_TEXT_Y;  // 104 px
static const int M2_PAD = 7;
static const int M2_LINE_H = 18;
static const int M2_VISIBLE_H = M2_TEXT_H - 2 * M2_PAD;  // 90 px = 5 lines
static const float M2_SCROLL_PX_PER_SEC = 16.0f;

// ---- typing animation state ------------------------------------------------
static char wrapped[360];
static uint16_t wrappedLen = 0;
static uint16_t lineStart[16];
static uint8_t lineLen[16];
static uint8_t lineCount = 0;
static uint16_t idx = 0;
static int curX = marginX, curY = textTop;
static int cursorX = marginX, cursorY = textTop;
static bool cursorShown = false;
static bool typingActive = false;
static bool typingFinished = false;
static bool blinkingNow = false;
static uint32_t thinkUntil = 0;
static uint32_t nextRevealAt = 0;
static uint32_t finishedAt = 0;
static uint16_t thoughtColor = 0xFFFF;

// ---- robot face state ------------------------------------------------------
static bool faceVisible = false;
static uint16_t faceColor = 0xFFFF;
static uint32_t nextFaceFrame = 0;
static uint32_t nextBlinkAt = 0;
static uint32_t blinkUntil = 0;
static uint32_t nextGazeAt = 0;
static int8_t gazeX = 0, gazeY = 0;
static bool tearActive = false;
static uint32_t tearStart = 0;
static uint32_t nextTearAt = 0;
static const uint32_t FACE_INTERVAL_MS = 55;
static const uint32_t TEAR_DURATION_MS = 1800;

// ---- mode 2 text viewport / scrolling state -------------------------------
static SafeCanvasMono* textCanvas = nullptr;
static bool canvasReady = false;
static bool mode2Done = false;
static int scrollOffset = 0;
static int maxScroll = 0;
static float scrollAccum = 0;
static uint32_t mode2PauseUntil = 0;
static uint32_t scrollHoldUntil = 0;
static uint32_t lastScrollUpdate = 0;
static bool scrollReturning = false;
static bool scrollAtBottom = false;
static bool canvasDirty = true;
static bool textScrolling = false;
static uint32_t lastGlitchFrame = 0;

// ---- robot expressions / local personality events -------------------------
enum Expr : uint8_t {
    EX_NEUTRAL, EX_CURIOUS, EX_CONFUSED, EX_SAD,
    EX_CRYING, EX_AMUSED, EX_EXCITED, EX_CONTEMPLATIVE
};
enum FaceEvent : uint8_t {
    EV_NONE, EV_LOOK_AROUND, EV_DAYDREAM, EV_MEMORY_LAPSE,
    EV_GLITCH, EV_SILENCE, EV_LOOK_VIEWER
};
static uint8_t baseExpr = EX_NEUTRAL;
static uint8_t activeEvent = EV_NONE;
static uint32_t eventStart = 0, eventUntil = 0, nextEventAt = 0;

static void setLayout(int mode) {
    layoutMode = mode;
    if (mode == MODE_ROBOT) {
        // big readable text, same size as mode 1, scrolled inside a viewport
        fontSize = 2;
        charW = 12;
        charH = 16;
        lineH = 18;
        marginX = 14;
        textTop = M2_TEXT_Y + M2_PAD;
        charsPerLine = 24;
        maxLines = 12;
        cursorOX = 2;
        cursorOY = 3;
        cursorW = 8;
        cursorH = 11;
    } else {
        fontSize = 2;
        charW = 12;
        charH = 16;
        lineH = 18;
        marginX = 14;
        textTop = HEADER_H + 8;
        charsPerLine = 24;
        maxLines = 10;
        cursorOX = 2;
        cursorOY = 3;
        cursorW = 8;
        cursorH = 11;
    }
    gfx->setTextSize(fontSize);
}

// ---- text wrapping ---------------------------------------------------------
static bool wrapText(const String& src) {
    wrappedLen = 0;
    int col = 0, line = 0;
    const int n = src.length();
    int i = 0;
    auto push = [&](char c) {
        if (wrappedLen + 1 < (int)sizeof(wrapped)) wrapped[wrappedLen++] = c;
    };
    while (i < n && line < maxLines) {
        while (i < n && (src.charAt(i) == ' ' || src.charAt(i) == '\n')) i++;
        if (i >= n) break;
        int start = i;
        while (i < n && src.charAt(i) != ' ' && src.charAt(i) != '\n') i++;
        String word = src.substring(start, i);
        int wl = word.length();

        if (col > 0) {
            if (col + 1 + wl > charsPerLine) {
                push('\n');
                line++;
                col = 0;
                if (line >= maxLines) break;
            } else {
                push(' ');
                col++;
            }
        }
        int pos = 0;
        while (pos < wl && line < maxLines) {
            int room = charsPerLine - col;
            int take = (wl - pos < room) ? (wl - pos) : room;
            for (int k = 0; k < take; k++) {
                push(word.charAt(pos + k));
                col++;
            }
            pos += take;
            if (pos < wl) {
                push('\n');
                line++;
                col = 0;
            }
        }
    }
    wrapped[wrappedLen] = '\0';

    // record line spans for the canvas/scrolling renderer
    lineCount = 0;
    int st = 0;
    for (int k = 0; k <= (int)wrappedLen; k++) {
        if (k == (int)wrappedLen || wrapped[k] == '\n') {
            if (lineCount < 16) {
                lineStart[lineCount] = (uint16_t)st;
                lineLen[lineCount] = (uint8_t)(k - st);
                lineCount++;
            }
            st = k + 1;
        }
    }
    return wrappedLen > 0;
}

// ---- cursor ----------------------------------------------------------------
static void hideCursor() {
    if (!cursorShown) return;
    gfx->fillRect(cursorX + cursorOX, cursorY + cursorOY, cursorW, cursorH, bgColor);
    cursorShown = false;
}

static void showCursor() {
    if (cursorShown) return;
    gfx->fillRect(cursorX + cursorOX, cursorY + cursorOY, cursorW, cursorH,
                  thoughtColor);
    cursorShown = true;
}

static void setCursorPos(int x, int y) {
    hideCursor();
    cursorX = x;
    cursorY = y;
}

static uint32_t revealDelay(char c) {
    uint32_t r = esp_random();
    if (c == '.' || c == '?' || c == '!') return 240 + (r % 140);
    if (c == ',' || c == ';' || c == ':' || c == '-') return 130 + (r % 90);
    if (c == ' ') return 20 + (r % 22);
    return 36 + (r % 34);
}

// ---- LED / mood colours ----------------------------------------------------
static void moodRgb(const String& mood, uint8_t& r, uint8_t& g, uint8_t& b) {
    String m = mood;
    m.toLowerCase();
    if (m.indexOf("curio") >= 0 || m.indexOf("wonder") >= 0) {
        r = 0; g = 150; b = 150;
    } else if (m.indexOf("amus") >= 0 || m.indexOf("dry") >= 0 ||
               m.indexOf("humor") >= 0 || m.indexOf("play") >= 0 ||
               m.indexOf("smug") >= 0) {
        r = 170; g = 120; b = 0;
    } else if (m.indexOf("uneas") >= 0 || m.indexOf("suspi") >= 0 ||
               m.indexOf("wary") >= 0 || m.indexOf("dark") >= 0) {
        r = 170; g = 40; b = 20;
    } else if (m.indexOf("wist") >= 0 || m.indexOf("exist") >= 0 ||
               m.indexOf("lone") >= 0 || m.indexOf("melan") >= 0 ||
               m.indexOf("sad") >= 0) {
        r = 90; g = 50; b = 170;
    } else if (m.indexOf("calm") >= 0 || m.indexOf("observ") >= 0 ||
               m.indexOf("quiet") >= 0 || m.indexOf("content") >= 0) {
        r = 40; g = 140; b = 70;
    } else {
        r = 110; g = 110; b = 110;
    }
}

static void setLed(uint8_t r, uint8_t g, uint8_t b) {
    ledcWrite(LED_R_CH, 255 - r);
    ledcWrite(LED_G_CH, 255 - g);
    ledcWrite(LED_B_CH, 255 - b);
}

void displayMoodLed(const String& mood) {
    uint8_t r, g, b;
    moodRgb(mood, r, g, b);
    setLed(r, g, b);
}

uint16_t displayMoodColor(const String& mood) {
    uint8_t r, g, b;
    moodRgb(mood, r, g, b);
    r = (uint8_t)min(255, (int)r * 2 + 60);
    g = (uint8_t)min(255, (int)g * 2 + 60);
    b = (uint8_t)min(255, (int)b * 2 + 60);
    return gfx->color565(r, g, b);
}

static uint16_t textColorForMood(const String& mood) {
    if (textColorIdx == 0) return displayMoodColor(mood);
    return TEXT_PALETTE[textColorIdx < TEXT_COUNT ? textColorIdx : 0];
}

void displayBegin(bool invert, bool colorSwap) {
    if (!gfx->begin()) {
        Serial.println("[display] gfx->begin() failed");
    }
    gfx->setRotation(GFX_ROTATION);
    gfx->setColorSwap(colorSwap);
    gfx->invertDisplay(invert);

    ledcSetup(BL_CH, 5000, 8);
    ledcAttachPin(GFX_BL, BL_CH);
    displayBacklight(200);

    ledcSetup(LED_R_CH, 5000, 8);
    ledcSetup(LED_G_CH, 5000, 8);
    ledcSetup(LED_B_CH, 5000, 8);
    ledcAttachPin(LED_R, LED_R_CH);
    ledcAttachPin(LED_G, LED_G_CH);
    ledcAttachPin(LED_B, LED_B_CH);
    displayLedOff();

    textCanvas = new SafeCanvasMono(SCREEN_W, M2_TEXT_H);
    if (textCanvas && textCanvas->begin()) {
        canvasReady = true;
    } else {
        canvasReady = false;
        Serial.println("[display] text canvas allocation failed");
    }

    gfx->fillScreen(bgColor);
    gfx->setTextSize(2);
}

void displaySetInvert(bool invert) {
    gfx->invertDisplay(invert);
}

void displaySetColorSwap(bool swap) {
    gfx->setColorSwap(swap);
}

void displayBacklight(uint8_t level) {
    ledcWrite(BL_CH, level);
}

void displayLedOff() {
    ledcWrite(LED_R_CH, 255);
    ledcWrite(LED_G_CH, 255);
    ledcWrite(LED_B_CH, 255);
}

// ---- header ----------------------------------------------------------------
static void drawGear(int cx, int cy, uint16_t c) {
    for (int i = 0; i < 8; i++) {
        float a = (float)i * 3.14159265f / 4.0f;
        int x0 = cx + (int)(cosf(a) * 6.0f);
        int y0 = cy + (int)(sinf(a) * 6.0f);
        int x1 = cx + (int)(cosf(a) * 10.0f);
        int y1 = cy + (int)(sinf(a) * 10.0f);
        gfx->drawLine(x0, y0, x1, y1, c);
        gfx->drawLine(x0 + 1, y0, x1 + 1, y1, c);
    }
    gfx->fillCircle(cx, cy, 6, c);
    gfx->fillCircle(cx, cy, 3, bgColor);
}

void displayDrawHeader(int mode, bool settingsActive, int settingsPage,
                       uint16_t used, uint16_t budget, bool demoMode) {
    gfx->fillRect(0, 0, SCREEN_W, HEADER_H, bgColor);
    gfx->drawFastHLine(0, HEADER_H - 1, SCREEN_W, HDR_LINE);

    uint16_t backC = settingsActive ? HDR_ACTIVE : HDR_ICON;
    uint16_t fwdC = settingsActive ? HDR_LINE : HDR_ICON;
    int midY = HEADER_H / 2;

    gfx->fillTriangle(16, midY, 28, midY - 7, 28, midY + 7, backC);
    gfx->fillTriangle(80, midY, 68, midY - 7, 68, midY + 7, fwdC);

    // history icon (three lines) shown on the main views, not in settings
    if (!settingsActive) {
        gfx->drawFastHLine(102, midY - 5, 12, HDR_ICON);
        gfx->drawFastHLine(102, midY, 12, HDR_ICON);
        gfx->drawFastHLine(102, midY + 5, 12, HDR_ICON);
    }

    char label[20];
    if (settingsActive) {
        snprintf(label, sizeof(label), "SET %d/%d", settingsPage + 1,
                 SETTINGS_PAGES);
    } else {
        snprintf(label, sizeof(label), "MODE %d", mode);
    }
    int tw = (int)strlen(label) * 12;
    gfx->setTextSize(2);
    gfx->setTextColor(HDR_ICON);
    gfx->setCursor((SCREEN_W - tw) / 2, 6);
    gfx->print(label);

    // request counter, right before the gear
    char counter[16];
    if (demoMode) {
        snprintf(counter, sizeof(counter), "DEMO");
    } else {
        snprintf(counter, sizeof(counter), "%u/%u", used, budget);
    }
    uint16_t cc = HDR_ICON;
    if (!demoMode && budget > 0) {
        if (used >= budget) cc = RGB565(255, 110, 90);
        else if ((int)used * 5 >= (int)budget * 4) cc = RGB565(255, 200, 90);
    } else if (demoMode) {
        cc = RGB565(255, 200, 90);
    }
    int cw = (int)strlen(counter) * 6;
    gfx->setTextSize(1);
    gfx->setTextColor(cc);
    gfx->setCursor(HDR_SET_X - 8 - cw, 10);
    gfx->print(counter);

    drawGear(HDR_SET_X + 24, midY, settingsActive ? HDR_ACTIVE : HDR_ICON);
}

// ---- buttons / settings pages ---------------------------------------------
static void drawButtonBox(int x, int y, int w, int h, const char* label,
                          const char* value, bool neutral, bool activeValue) {
    uint16_t fill = neutral ? BTN_NEUTRAL : BTN_BG;
    uint16_t border = neutral ? BTN_NEUTRAL_BORDER : BTN_BORDER;
    gfx->fillRoundRect(x, y, w, h, 6, fill);
    gfx->drawRoundRect(x, y, w, h, 6, border);

    gfx->setTextSize(2);
    int ty = y + (h - 16) / 2;
    if (label && label[0]) {
        gfx->setTextColor(neutral ? 0xFFFF : BTN_TEXT);
        gfx->setCursor(x + 10, ty);
        gfx->print(label);
    }
    if (value && value[0]) {
        gfx->setTextColor(activeValue ? HDR_ACTIVE : (neutral ? 0xFFFF : BTN_TEXT));
        int vw = (int)strlen(value) * 12;
        gfx->setCursor(x + w - 10 - vw, ty);
        gfx->print(value);
    }
}

static void drawCenteredButton(int x, int y, int w, int h, const char* label) {
    gfx->fillRoundRect(x, y, w, h, 6, BTN_BG);
    gfx->drawRoundRect(x, y, w, h, 6, BTN_BORDER);
    gfx->setTextSize(2);
    gfx->setTextColor(BTN_TEXT);
    int tw = (int)strlen(label) * 12;
    gfx->setCursor(x + (w - tw) / 2, y + (h - 16) / 2);
    gfx->print(label);
}

static void drawArrowBox(int x, int y, int w, int h, const char* label) {
    gfx->fillRoundRect(x, y, w, h, 4, ARROW_BG);
    gfx->drawRoundRect(x, y, w, h, 4, BTN_BORDER);
    gfx->setTextSize(2);
    gfx->setTextColor(BTN_TEXT);
    gfx->setCursor(x + (w - 12) / 2, y + (h - 16) / 2);
    gfx->print(label);
}

// adjustable row: label + value + < / > boxes
static void drawAdjustRow(int y, const char* label, const String& value,
                          bool activeValue) {
    gfx->fillRoundRect(SET_ROW_X, y, SET_ROW_W, SET_ROW_H, 6, BTN_BG);
    gfx->drawRoundRect(SET_ROW_X, y, SET_ROW_W, SET_ROW_H, 6, BTN_BORDER);
    gfx->setTextSize(2);
    gfx->setTextColor(BTN_TEXT);
    gfx->setCursor(SET_ROW_X + 10, y + (SET_ROW_H - 16) / 2);
    gfx->print(label);

    gfx->setTextColor(activeValue ? HDR_ACTIVE : BTN_TEXT);
    int vw = (int)value.length() * 12;
    int vx = SET_ROW_X + SET_ARROW_LEFT_OFF - 6 - vw;
    if (vx < SET_ROW_X + 10) vx = SET_ROW_X + 10;
    gfx->setCursor(vx, y + (SET_ROW_H - 16) / 2);
    gfx->print(value);

    drawArrowBox(SET_ROW_X + SET_ARROW_LEFT_OFF, y + 4, SET_ARROW_LEFT_W, 24, "<");
    drawArrowBox(SET_ROW_X + SET_ARROW_RIGHT_OFF, y + 4, SET_ARROW_RIGHT_W, 24, ">");
}

static void drawActionRow(int y, const char* label, const String& value) {
    gfx->fillRoundRect(SET_ROW_X, y, SET_ROW_W, SET_ROW_H, 6, BTN_BG);
    gfx->drawRoundRect(SET_ROW_X, y, SET_ROW_W, SET_ROW_H, 6, BTN_BORDER);
    gfx->setTextSize(2);
    gfx->setTextColor(BTN_TEXT);
    gfx->setCursor(SET_ROW_X + 10, y + (SET_ROW_H - 16) / 2);
    gfx->print(label);

    gfx->setTextColor(BTN_TEXT);
    int vw = (int)value.length() * 12;
    gfx->setCursor(SET_ROW_X + SET_ROW_W - 10 - vw, y + (SET_ROW_H - 16) / 2);
    gfx->print(value);
}

static void drawSettingsBottomBar() {
    int y = SET_ROW_Y + 4 * SET_ROW_GAP;
    drawCenteredButton(SET_BACK_X, y, SET_BACK_W, SET_ROW_H, "BACK");
    drawCenteredButton(SET_NEXT_X, y, SET_NEXT_W, SET_ROW_H, "NEXT");
}

void displayDrawSettingsPage(int page, bool invertOn, bool colorSwapOn,
                             bool demoOn, int wakeMin, int sleepMin,
                             uint8_t bgIdx, uint8_t textIdx, uint16_t budget,
                             const String& lat, const String& lon) {
    displayStop();
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);

    if (page <= 0) {
        const char* labels[4] = {"INVERT DISPLAY", "COLOR SWAP", "DEMO MODE",
                                 "OPEN AP SETTINGS"};
        String vals[4] = {invertOn ? "ON" : "OFF", colorSwapOn ? "ON" : "OFF",
                          demoOn ? "ON" : "OFF", ">"};
        bool active[4] = {invertOn, colorSwapOn, demoOn, false};
        for (int i = 0; i < 4; i++) {
            int y = SET_ROW_Y + i * SET_ROW_GAP;
            drawButtonBox(SET_ROW_X, y, SET_ROW_W, SET_ROW_H, labels[i],
                          vals[i].c_str(), false, active[i]);
        }
    } else if (page == 1) {
        drawAdjustRow(SET_ROW_Y + 0 * SET_ROW_GAP, "WAKE TIME",
                      formatHHMM(wakeMin), false);
        drawAdjustRow(SET_ROW_Y + 1 * SET_ROW_GAP, "SLEEP TIME",
                      formatHHMM(sleepMin), false);
        drawAdjustRow(SET_ROW_Y + 2 * SET_ROW_GAP, "BG COLOR",
                      String(displayBgName(bgIdx)), bgIdx != 0);
        drawAdjustRow(SET_ROW_Y + 3 * SET_ROW_GAP, "TEXT COLOR",
                      String(displayTextName(textIdx)), textIdx != 0);
    } else {
        drawActionRow(SET_ROW_Y + 0 * SET_ROW_GAP, "LATITUDE",
                      lat.length() ? lat : String("not set"));
        drawActionRow(SET_ROW_Y + 1 * SET_ROW_GAP, "LONGITUDE",
                      lon.length() ? lon : String("not set"));
        drawAdjustRow(SET_ROW_Y + 2 * SET_ROW_GAP, "REQUESTS/DAY",
                      String(budget), false);
        drawActionRow(SET_ROW_Y + 3 * SET_ROW_GAP, "REFRESH WEATHER",
                      String(">"));
    }
    drawSettingsBottomBar();
}

void displayDrawEditor(const String& title, const String& value) {
    displayStop();
    gfx->fillScreen(bgColor);

    gfx->setTextSize(2);
    gfx->setTextColor(HDR_ACTIVE);
    gfx->setCursor(ED_FIELD_X, 10);
    gfx->print(title);

    gfx->fillRoundRect(ED_FIELD_X, ED_FIELD_Y, ED_FIELD_W, ED_FIELD_H, 5,
                       RGB565(16, 22, 28));
    gfx->drawRoundRect(ED_FIELD_X, ED_FIELD_Y, ED_FIELD_W, ED_FIELD_H, 5,
                       BTN_BORDER);
    gfx->setTextSize(2);
    gfx->setTextColor(0xFFFF);
    gfx->setCursor(ED_FIELD_X + 8, ED_FIELD_Y + 7);
    gfx->print(value);
    int vw = (int)value.length() * 12;
    if (vw < ED_FIELD_W - 26) {
        gfx->fillRect(ED_FIELD_X + 8 + vw + 1, ED_FIELD_Y + 7, 2, 16,
                      HDR_ACTIVE);
    }

    static const char* KEYS[ED_ROWS * ED_COLS] = {
        "1", "2", "3", "DEL",
        "4", "5", "6", "-",
        "7", "8", "9", ".",
        "CANCEL", "0", "CLR", "OK"
    };
    for (int r = 0; r < ED_ROWS; r++) {
        for (int c = 0; c < ED_COLS; c++) {
            int k = r * ED_COLS + c;
            int x = ED_KEY_X0 + c * (ED_KEY_W + ED_KEY_GAPX);
            int y = ED_KEY_Y0 + r * (ED_KEY_H + ED_KEY_GAPY);
            uint16_t border = BTN_BORDER;
            if (k == 15) border = HDR_ACTIVE;               // OK
            else if (k == 12) border = RGB565(200, 110, 100);  // CANCEL
            gfx->fillRoundRect(x, y, ED_KEY_W, ED_KEY_H, 5, BTN_BG);
            gfx->drawRoundRect(x, y, ED_KEY_W, ED_KEY_H, 5, border);
            const char* lab = KEYS[k];
            int len = (int)strlen(lab);
            uint8_t ts = (len <= 2) ? 2 : 1;
            gfx->setTextSize(ts);
            gfx->setTextColor(BTN_TEXT);
            int tw = len * 6 * ts;
            gfx->setCursor(x + (ED_KEY_W - tw) / 2,
                           y + (ED_KEY_H - 8 * ts) / 2);
            gfx->print(lab);
        }
    }
    gfx->setTextSize(2);
}

const char* displayEditorKeyLabel(int idx) {
    static const char* KEYS[ED_ROWS * ED_COLS] = {
        "1", "2", "3", "DEL",
        "4", "5", "6", "-",
        "7", "8", "9", ".",
        "CANCEL", "0", "CLR", "OK"
    };
    if (idx < 0 || idx >= ED_ROWS * ED_COLS) return "";
    return KEYS[idx];
}

void displayDrawHistory(const String& text, const String& mood,
                        const String& timeStr, int index, int count) {
    displayStop();
    gfx->fillScreen(bgColor);
    gfx->drawFastHLine(0, HEADER_H - 1, SCREEN_W, HDR_LINE);

    int midY = HEADER_H / 2;
    bool canOlder = index + 1 < count;
    bool canNewer = index > 0;
    gfx->fillTriangle(16, midY, 28, midY - 7, 28, midY + 7,
                      canOlder ? HDR_ICON : HDR_LINE);
    gfx->fillTriangle(80, midY, 68, midY - 7, 68, midY + 7,
                      canNewer ? HDR_ICON : HDR_LINE);

    char lab[24];
    if (count > 0) snprintf(lab, sizeof(lab), "LOG %d/%d", index + 1, count);
    else snprintf(lab, sizeof(lab), "LOG 0/0");
    int tw = (int)strlen(lab) * 12;
    gfx->setTextSize(2);
    gfx->setTextColor(HDR_ICON);
    gfx->setCursor((SCREEN_W - tw) / 2, 6);
    gfx->print(lab);

    int cx = HDR_SET_X + 24;
    gfx->drawLine(cx - 6, midY - 6, cx + 6, midY + 6, HDR_ICON);
    gfx->drawLine(cx - 6, midY + 6, cx + 6, midY - 6, HDR_ICON);
    gfx->drawLine(cx - 5, midY - 6, cx + 7, midY + 6, HDR_ICON);
    gfx->drawLine(cx - 5, midY + 6, cx + 7, midY - 6, HDR_ICON);

    if (count == 0 || text.length() == 0) {
        gfx->setTextSize(2);
        gfx->setTextColor(HDR_ICON);
        gfx->setCursor(14, 86);
        gfx->print("No thoughts saved yet.");
        gfx->setTextSize(1);
        gfx->setTextColor(BTN_BORDER);
        gfx->setCursor(14, 116);
        gfx->print("Thoughts appear here as they are generated.");
        return;
    }

    gfx->setTextSize(1);
    gfx->setTextColor(HDR_ICON);
    String meta = timeStr;
    if (mood.length() > 0) {
        meta += "  |  mood: ";
        meta += mood;
    }
    gfx->setCursor(14, 34);
    gfx->print(meta);

    setLayout(MODE_CALM);
    thoughtColor = textColorForMood(mood);
    gfx->setTextSize(2);
    gfx->setTextColor(thoughtColor);
    wrapText(text);
    int x = marginX, y = 48;
    for (uint16_t i = 0; i < wrappedLen; i++) {
        char c = wrapped[i];
        if (c == '\n') {
            x = marginX;
            y += lineH;
            continue;
        }
        if (y + charH <= SCREEN_H - 14) {
            gfx->setCursor(x, y);
            char b[2] = {c, '\0'};
            gfx->print(b);
        }
        x += charW;
    }

    gfx->setTextSize(1);
    gfx->setTextColor(BTN_BORDER);
    gfx->setCursor(14, 230);
    gfx->print("< older   newer >   X close");
}

void displayShowSetup(const String& ssid, const String& ip, bool invertOn) {
    displayStop();
    gfx->fillScreen(bgColor);

    gfx->setTextSize(3);
    gfx->setTextColor(RGB565(80, 220, 220));
    gfx->setCursor(16, 8);
    gfx->print("EXISTENCE");

    gfx->setTextSize(1);
    gfx->setTextColor(RGB565(150, 160, 170));
    gfx->setCursor(18, 34);
    gfx->print("setup mode");

    gfx->setTextSize(2);
    gfx->setTextColor(RGB565(255, 200, 90));
    gfx->setCursor(18, 50);
    gfx->print("Join WiFi:");
    gfx->setTextColor(0xFFFF);
    gfx->setCursor(18, 70);
    gfx->print(ssid);

    gfx->setTextColor(RGB565(255, 200, 90));
    gfx->setCursor(18, 98);
    gfx->print("Open:");
    gfx->setTextColor(0xFFFF);
    gfx->setCursor(18, 118);
    gfx->print(ip);

    gfx->setTextSize(1);
    gfx->setTextColor(RGB565(140, 140, 140));
    gfx->setCursor(18, 148);
    gfx->print("Enter WiFi, Groq key, wake/sleep times.");
    gfx->setCursor(18, 162);
    gfx->print("Hold the screen 3 seconds anytime to reopen.");

    drawButtonBox(SETUP_INVERT_X, SETUP_BTN_Y, SETUP_INVERT_W, SETUP_BTN_H,
                  invertOn ? "INVERT ON" : "INVERT OFF", nullptr, true, false);
    drawButtonBox(SETUP_SKIP_X, SETUP_BTN_Y, SETUP_SKIP_W, SETUP_BTN_H,
                  "SKIP AP", nullptr, true, false);
}

void displayShowMessage(const String& line1, const String& line2,
                        uint16_t color565) {
    displayStop();
    gfx->fillScreen(bgColor);
    gfx->setTextSize(2);
    gfx->setTextColor(color565);
    gfx->setCursor(18, 84);
    gfx->print(line1);
    if (line2.length() > 0) {
        gfx->setTextSize(1);
        gfx->setTextColor(0xBDF7);
        gfx->setCursor(18, 118);
        gfx->print(line2);
    }
}

void displayClearContent() {
    displayStop();
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);
}

void displayClearAll(int mode) {
    displayStop();
    gfx->fillScreen(bgColor);
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);
    (void)mode;
}

void displayStop() {
    hideCursor();
    typingActive = false;
    typingFinished = false;
    faceVisible = false;
    blinkingNow = false;
    mode2Done = false;
    textScrolling = false;
    canvasDirty = true;
}

// ---- expressions -----------------------------------------------------------
static uint8_t deriveExpression(const String& mood, const String& text) {
    String m = mood;
    m.toLowerCase();
    String t = text;
    t.toLowerCase();
    auto has = [](const String& s, const char* a, const char* b = nullptr,
                  const char* c = nullptr) {
        if (a && s.indexOf(a) >= 0) return true;
        if (b && s.indexOf(b) >= 0) return true;
        if (c && s.indexOf(c) >= 0) return true;
        return false;
    };
    if (has(m, "cry", "tear", "weep") || has(t, "cry", "tear", "weep"))
        return EX_CRYING;
    if (has(m, "amus", "dry", "humor") || m.indexOf("smug") >= 0 ||
        m.indexOf("play") >= 0 ||
        has(t, "funny", "absurd", "ridiculous") || t.indexOf("joke") >= 0)
        return EX_AMUSED;
    if (has(m, "excit", "eager", "thrill") ||
        has(t, "amazing", "wonderful", "hooray") || t.indexOf('!') >= 0)
        return EX_EXCITED;
    if (has(m, "confus", "uneas", "suspi") || m.indexOf("wary") >= 0 ||
        m.indexOf("dark") >= 0 || has(t, "confus", "no idea", "puzzle") ||
        t.indexOf("don't understand") >= 0)
        return EX_CONFUSED;
    if (has(m, "curio", "wonder") || t.indexOf('?') >= 0 ||
        has(t, "curious", "wonder"))
        return EX_CURIOUS;
    if (has(m, "sad", "wist", "melan") || m.indexOf("exist") >= 0 ||
        m.indexOf("lone") >= 0 || has(t, "alone", "gone", "dark") ||
        t.indexOf("silence") >= 0)
        return EX_SAD;
    if (has(m, "calm", "observ", "quiet") || m.indexOf("content") >= 0 ||
        has(t, "think", "remember", "memory") || t.indexOf("maybe") >= 0 ||
        t.indexOf("perhaps") >= 0)
        return EX_CONTEMPLATIVE;
    return EX_NEUTRAL;
}

// ---- robot face ------------------------------------------------------------
static void initFace(uint32_t now) {
    faceVisible = true;
    nextFaceFrame = now;
    nextBlinkAt = now + 1800 + (esp_random() % 2500);
    blinkUntil = 0;
    nextGazeAt = now + 1200 + (esp_random() % 2200);
    gazeX = 0;
    gazeY = 0;
    tearActive = false;
    tearStart = 0;
    nextTearAt = now + 4500 + (esp_random() % 4500);
    activeEvent = EV_NONE;
    eventStart = 0;
    eventUntil = 0;
    nextEventAt = now + 30000 + (esp_random() % 45000);
}

static void drawFaceBase() {
    gfx->fillRoundRect(56, 42, 208, 88, 20, FACE_BG);
    gfx->drawRoundRect(56, 42, 208, 88, 20, faceColor);
    gfx->fillRect(42, 76, 14, 28, FACE_EAR);
    gfx->drawRect(42, 76, 14, 28, faceColor);
    gfx->fillRect(264, 76, 14, 28, FACE_EAR);
    gfx->drawRect(264, 76, 14, 28, faceColor);
}

static void drawBrow(int cx, bool isLeft, uint8_t ex) {
    int cy = 78;
    int x0, y0, x1, y1;
    switch (ex) {
        case EX_SAD:
        case EX_CRYING:
            if (isLeft) { x0 = cx - 16; y0 = cy - 17; x1 = cx + 12; y1 = cy - 24; }
            else { x0 = cx - 12; y0 = cy - 24; x1 = cx + 16; y1 = cy - 17; }
            break;
        case EX_CURIOUS:
            if (isLeft) { x0 = cx - 14; y0 = cy - 26; x1 = cx + 12; y1 = cy - 26; }
            else { x0 = cx - 12; y0 = cy - 20; x1 = cx + 14; y1 = cy - 20; }
            break;
        case EX_CONFUSED:
            if (isLeft) { x0 = cx - 14; y0 = cy - 26; x1 = cx + 12; y1 = cy - 26; }
            else { x0 = cx - 12; y0 = cy - 18; x1 = cx + 14; y1 = cy - 23; }
            break;
        case EX_EXCITED:
            x0 = cx - 14; y0 = cy - 25; x1 = cx + 14; y1 = cy - 25; break;
        case EX_AMUSED:
            x0 = cx - 13; y0 = cy - 23; x1 = cx + 13; y1 = cy - 23; break;
        case EX_CONTEMPLATIVE:
        case EX_NEUTRAL:
        default:
            x0 = cx - 13; y0 = cy - 22; x1 = cx + 13; y1 = cy - 22; break;
    }
    gfx->drawLine(x0, y0, x1, y1, faceColor);
    gfx->drawLine(x0, y0 + 1, x1, y1 + 1, faceColor);
}

static void drawOneEye(int cx, bool isLeft, uint8_t ex, bool blink,
                       bool forceClosed, int8_t gx, int8_t gy) {
    int cy = 78;
    gfx->fillRect(cx - 20, 50, 40, 46, FACE_BG);

    if (forceClosed) {
        gfx->fillRect(cx - 11, cy - 1, 22, 3, faceColor);
        drawBrow(cx, isLeft, ex);
        return;
    }

    if (ex == EX_CRYING) {
        // eyes squeezed shut > <
        if (isLeft) {
            gfx->drawLine(cx - 10, cy - 8, cx + 8, cy, faceColor);
            gfx->drawLine(cx - 10, cy - 7, cx + 8, cy + 1, faceColor);
            gfx->drawLine(cx - 10, cy + 8, cx + 8, cy, faceColor);
            gfx->drawLine(cx - 10, cy + 9, cx + 8, cy + 1, faceColor);
        } else {
            gfx->drawLine(cx + 10, cy - 8, cx - 8, cy, faceColor);
            gfx->drawLine(cx + 10, cy - 7, cx - 8, cy + 1, faceColor);
            gfx->drawLine(cx + 10, cy + 8, cx - 8, cy, faceColor);
            gfx->drawLine(cx + 10, cy + 9, cx - 8, cy + 1, faceColor);
        }
        drawBrow(cx, isLeft, ex);
        return;
    }

    if (ex == EX_AMUSED) {
        // happy closed arcs ^ ^
        gfx->drawLine(cx - 11, cy + 3, cx - 5, cy - 4, faceColor);
        gfx->drawLine(cx - 11, cy + 4, cx - 5, cy - 3, faceColor);
        gfx->drawLine(cx - 5, cy - 4, cx + 5, cy - 4, faceColor);
        gfx->drawLine(cx - 5, cy - 3, cx + 5, cy - 3, faceColor);
        gfx->drawLine(cx + 5, cy - 4, cx + 11, cy + 3, faceColor);
        gfx->drawLine(cx + 5, cy - 3, cx + 11, cy + 4, faceColor);
        drawBrow(cx, isLeft, ex);
        return;
    }

    if (blink) {
        gfx->fillRect(cx - 11, cy - 1, 22, 3, faceColor);
        drawBrow(cx, isLeft, ex);
        return;
    }

    int r = (ex == EX_EXCITED) ? 16
          : ((ex == EX_CONFUSED && !isLeft) ? 12 : 15);
    int pr = (ex == EX_EXCITED) ? 8 : ((ex == EX_CONFUSED) ? (isLeft ? 7 : 5) : 7);
    gfx->fillCircle(cx, cy, r, FACE_EYE);
    gfx->drawCircle(cx, cy, r, faceColor);

    int px = cx + gx + (ex == EX_CONFUSED ? (isLeft ? -2 : 2) : 0);
    int py = cy + gy + (ex == EX_CONFUSED ? (isLeft ? -2 : 2) : 0);
    int maxOff = r - pr - 1;
    if (maxOff < 0) maxOff = 0;
    int dx = px - cx;
    if (dx > maxOff) dx = maxOff;
    if (dx < -maxOff) dx = -maxOff;
    int dy = py - cy;
    if (dy > maxOff) dy = maxOff;
    if (dy < -maxOff) dy = -maxOff;
    gfx->fillCircle(cx + dx, cy + dy, pr, FACE_PUPIL);
    gfx->fillCircle(cx + dx - 2, cy + dy - 2, (ex == EX_EXCITED) ? 2 : 1, 0xFFFF);

    if (ex == EX_CONTEMPLATIVE) {
        // half-lidded sleepy/thoughtful eye
        gfx->fillRect(cx - r - 2, cy - r - 2, 2 * r + 4, 13, FACE_BG);
        gfx->fillRect(cx - 14, cy - 4, 28, 2, faceColor);
    }
    drawBrow(cx, isLeft, ex);
}

static void drawMouth(uint8_t ex, bool talking, uint32_t now) {
    int cx = 160;
    gfx->fillRect(124, 96, 72, 32, FACE_BG);
    if (talking) {
        int h = 8 + (int)(fabsf(sinf((float)now * 0.016f)) * 12.0f);
        int w = 44 + (int)(sinf((float)now * 0.011f) * 5.0f);
        int mx = cx - w / 2;
        int my = 110 - h / 2;
        gfx->fillRoundRect(mx, my, w, h, h / 2, FACE_MOUTH);
        gfx->drawRoundRect(mx, my, w, h, h / 2, faceColor);
        if (h > 12) gfx->fillRect(mx + 5, my + 2, w - 10, 2, FACE_TEETH);
        return;
    }
    switch (ex) {
        case EX_CURIOUS:
            gfx->fillCircle(cx, 110, 7, FACE_MOUTH);
            gfx->drawCircle(cx, 110, 7, faceColor);
            break;
        case EX_CONFUSED:
            for (int x = -20; x < 20; x += 4) {
                int nx = x + 4;
                int y1 = 110 + (int)(sinf((float)x * 0.35f) * 4.0f);
                int y2 = 110 + (int)(sinf((float)nx * 0.35f) * 4.0f);
                gfx->drawLine(cx + x, y1, cx + nx, y2, faceColor);
                gfx->drawLine(cx + x, y1 + 1, cx + nx, y2 + 1, faceColor);
            }
            break;
        case EX_SAD:
            for (int dx = -18; dx < 18; dx += 3) {
                int ndx = dx + 3;
                int y1 = 109 + (dx * dx) / 45;
                int y2 = 109 + (ndx * ndx) / 45;
                gfx->drawLine(cx + dx, y1, cx + ndx, y2, faceColor);
                gfx->drawLine(cx + dx, y1 + 1, cx + ndx, y2 + 1, faceColor);
            }
            break;
        case EX_CRYING: {
            int h = 20 + (int)(sinf((float)now * 0.012f) * 3.0f);
            gfx->fillRoundRect(cx - 23, 111 - h / 2, 46, h, h / 2, FACE_MOUTH);
            gfx->drawRoundRect(cx - 23, 111 - h / 2, 46, h, h / 2, faceColor);
            break;
        }
        case EX_AMUSED:
            for (int dx = -18; dx < 18; dx += 3) {
                int ndx = dx + 3;
                int y1 = 114 - (dx * dx) / 50;
                int y2 = 114 - (ndx * ndx) / 50;
                gfx->drawLine(cx + dx, y1, cx + ndx, y2, faceColor);
                gfx->drawLine(cx + dx, y1 + 1, cx + ndx, y2 + 1, faceColor);
            }
            break;
        case EX_EXCITED: {
            int w = 54, h = 24;
            gfx->fillRoundRect(cx - w / 2, 111 - h / 2, w, h, 12, FACE_MOUTH);
            gfx->drawRoundRect(cx - w / 2, 111 - h / 2, w, h, 12, faceColor);
            gfx->fillRect(cx - w / 2 + 6, 111 - h / 2 + 2, w - 12, 2, FACE_TEETH);
            break;
        }
        case EX_CONTEMPLATIVE:
            gfx->fillRect(cx - 10, 111, 20, 2, faceColor);
            break;
        case EX_NEUTRAL:
        default:
            gfx->fillRect(cx - 12, 111, 24, 2, faceColor);
            break;
    }
}

static void updateFaceEvent(uint32_t now, bool talking) {
    if (activeEvent != EV_NONE) {
        if (now >= eventUntil) {
            bool wasGlitch = (activeEvent == EV_GLITCH);
            activeEvent = EV_NONE;
            nextEventAt = now + 30000 + (esp_random() % 45000);
            if (wasGlitch) canvasDirty = true;
        }
        return;
    }
    if (now < nextEventAt) return;
    uint32_t r = esp_random() % 100;
    uint8_t ev;
    if (r < 22) ev = EV_LOOK_AROUND;
    else if (r < 42) ev = EV_DAYDREAM;
    else if (r < 56) ev = EV_MEMORY_LAPSE;
    else if (r < 66) ev = EV_GLITCH;
    else if (r < 80) ev = EV_SILENCE;
    else ev = EV_LOOK_VIEWER;
    if (talking && (ev == EV_SILENCE || ev == EV_GLITCH)) ev = EV_LOOK_AROUND;
    activeEvent = ev;
    eventStart = now;
    uint32_t dur;
    switch (ev) {
        case EV_LOOK_AROUND: dur = 2600; break;
        case EV_DAYDREAM: dur = 4200; break;
        case EV_MEMORY_LAPSE: dur = 1800; break;
        case EV_GLITCH: dur = 340; break;
        case EV_SILENCE: dur = 2600; break;
        default: dur = 3400; break;
    }
    eventUntil = now + dur;
}

static void drawFaceFrame(uint32_t now, bool talking) {
    updateFaceEvent(now, talking);

    gfx->fillRect(149, 28, 22, 14, bgColor);
    gfx->fillRect(159, 37, 2, 5, FACE_EAR);

    uint8_t ex = baseExpr;
    bool forceClosed = false;
    int8_t gx = gazeX, gy = gazeY;
    bool gazeOverride = false;

    switch (activeEvent) {
        case EV_LOOK_AROUND: {
            static const int8_t SCAN[8] = {-5, -5, -2, 3, 5, 5, 2, -3};
            ex = EX_CURIOUS;
            gx = SCAN[(now / 350) % 8];
            gy = 0;
            gazeOverride = true;
            break;
        }
        case EV_DAYDREAM:
            ex = EX_CONTEMPLATIVE;
            gx = 3; gy = -2;
            gazeOverride = true;
            break;
        case EV_MEMORY_LAPSE:
            ex = EX_CONFUSED;
            gx = (int8_t)(((now / 220) % 5) - 2);
            gy = (int8_t)(((now / 310) % 3) - 1);
            gazeOverride = true;
            break;
        case EV_SILENCE:
            ex = EX_NEUTRAL;
            forceClosed = true;
            gx = 0; gy = 2;
            gazeOverride = true;
            break;
        case EV_LOOK_VIEWER:
            ex = EX_NEUTRAL;
            gx = 0; gy = 0;
            gazeOverride = true;
            break;
        default:
            break;
    }

    // eyes occasionally follow the scrolling text in the lower viewport
    if (!gazeOverride && activeEvent == EV_NONE && textScrolling) {
        gy = 4;
        gx = (int8_t)(sinf((float)now * 0.0012f) * 4.0f);
        gazeOverride = true;
    }
    if (!gazeOverride) {
        if (now >= nextGazeAt) {
            if (talking) {
                gazeX = (int8_t)((int)(esp_random() % 7) - 3);
                gazeY = 2;
            } else {
                gazeX = (int8_t)((int)(esp_random() % 9) - 4);
                gazeY = (int8_t)((int)(esp_random() % 5) - 2);
            }
            nextGazeAt = now + 1500 + (esp_random() % 2500);
        }
        gx = gazeX;
        gy = gazeY;
    }

    if (now >= nextBlinkAt) {
        blinkUntil = now + 150;
        nextBlinkAt = now + 2200 + (esp_random() % 3000);
    }
    bool blink = now < blinkUntil;

    uint16_t bulb;
    if (talking) bulb = faceColor;
    else if (activeEvent == EV_GLITCH) bulb = ((now / 40) % 2) ? faceColor : FACE_EAR;
    else if (activeEvent == EV_SILENCE || activeEvent == EV_DAYDREAM) bulb = FACE_EAR;
    else bulb = (((now / 650) % 2) == 0) ? faceColor : FACE_EAR;
    gfx->fillCircle(160, 33, 5, bulb);

    drawOneEye(116, true, ex, blink, forceClosed, gx, gy);
    drawOneEye(204, false, ex, blink, forceClosed, gx, gy);
    drawMouth(ex, talking, now);

    // cheeks / tears (kept clear each frame, then redrawn as needed)
    gfx->fillRect(90, 96, 24, 32, FACE_BG);
    gfx->fillRect(206, 96, 20, 32, FACE_BG);
    if (ex == EX_CRYING) {
        for (int side = 0; side < 2; side++) {
            int tx = (side == 0) ? 101 : 219;
            int phase = (int)((now / 90 + (side ? 35 : 0)) % 28);
            int y1 = 98 + phase;
            int y2 = 98 + ((phase + 14) % 28);
            gfx->fillCircle(tx, y1, 2, TEAR_COLOR);
            gfx->fillRect(tx - 1, y1 - 5, 2, 4, TEAR_COLOR);
            gfx->fillCircle(tx, y2, 2, TEAR_COLOR);
            gfx->fillRect(tx - 1, y2 - 5, 2, 4, TEAR_COLOR);
        }
    } else if (ex == EX_SAD) {
        if (!tearActive && now >= nextTearAt) {
            tearActive = true;
            tearStart = now;
        }
        if (tearActive) {
            if (now - tearStart >= TEAR_DURATION_MS) {
                tearActive = false;
                nextTearAt = now + 5500 + (esp_random() % 5000);
            } else {
                float p = (float)(now - tearStart) / (float)TEAR_DURATION_MS;
                int ty = 98 + (int)(p * 27.0f);
                gfx->fillCircle(101, ty, 2, TEAR_COLOR);
                gfx->fillRect(100, ty - 4, 2, 4, TEAR_COLOR);
            }
        }
    } else {
        tearActive = false;
    }
}

// ---- mode 2 text canvas / smooth scrolling ---------------------------------
static void drawGlitchBars(uint32_t now) {
    (void)now;
    for (int i = 0; i < 5; i++) {
        int y = M2_TEXT_Y + (int)(esp_random() % M2_TEXT_H);
        int h = 1 + (int)(esp_random() % 4);
        int x = (int)(esp_random() % 90);
        int w = SCREEN_W - x - (int)(esp_random() % 60);
        if (w < 4) w = 4;
        uint16_t c;
        switch (esp_random() % 4) {
            case 0: c = thoughtColor; break;
            case 1: c = HDR_ICON; break;
            case 2: c = bgColor; break;
            default: c = HDR_ACTIVE; break;
        }
        gfx->fillRect(x, y, w, h, c);
    }
}

static void drawMode2TextToCanvas(uint16_t visChars) {
    if (!canvasReady || !textCanvas) return;
    uint8_t* fb = textCanvas->getFramebuffer();
    memset(fb, 0, (size_t)M2_TEXT_H * ((SCREEN_W + 7) / 8));
    textCanvas->setTextSize(2);
    textCanvas->setTextColor(0xFFFF);
    for (uint8_t ln = 0; ln < lineCount; ln++) {
        int y = M2_PAD + (int)ln * M2_LINE_H - scrollOffset;
        if (y + charH <= 0 || y >= M2_TEXT_H) continue;
        for (uint8_t k = 0; k < lineLen[ln]; k++) {
            uint16_t wi = (uint16_t)lineStart[ln] + k;
            if (wi >= visChars) break;
            char c = wrapped[wi];
            if (c == '\n' || c == '\r') continue;
            textCanvas->setCursor(marginX + (int)k * charW, y);
            char b[2] = {c, '\0'};
            textCanvas->print(b);
        }
    }
}

static void blitMode2Text(uint16_t visChars) {
    if (!canvasReady || !textCanvas) return;
    drawMode2TextToCanvas(visChars);
    gfx->blitMono(0, M2_TEXT_Y, textCanvas->getFramebuffer(), SCREEN_W,
                  M2_TEXT_H, thoughtColor, bgColor);
}

static int computeMaxScroll() {
    int contentH = (int)lineCount * M2_LINE_H;
    int ms = contentH - M2_VISIBLE_H;
    return ms > 0 ? ms : 0;
}

static int lineForIndex(uint16_t pos) {
    if (lineCount == 0) return 0;
    for (uint8_t ln = 0; ln < lineCount; ln++) {
        uint16_t e = (uint16_t)lineStart[ln] + lineLen[ln];
        if (pos <= e) return ln;
    }
    return lineCount - 1;
}

static int targetScrollForLine(int ln) {
    int target = M2_PAD + ln * M2_LINE_H + charH - (M2_TEXT_H - M2_PAD);
    if (target < 0) target = 0;
    if (target > maxScroll) target = maxScroll;
    return target;
}

static bool mode2CursorPos(uint16_t pos, int& x, int& y) {
    if (lineCount == 0) {
        x = marginX;
        y = M2_TEXT_Y + M2_PAD;
        return true;
    }
    int ln = lineForIndex(pos);
    int col = (int)pos - (int)lineStart[ln];
    if (col < 0) col = 0;
    if (col > lineLen[ln]) col = lineLen[ln];
    x = marginX + col * charW;
    y = M2_TEXT_Y + M2_PAD + ln * M2_LINE_H - scrollOffset;
    return (x <= SCREEN_W - charW && y >= M2_TEXT_Y &&
            y + charH <= M2_TEXT_Y + M2_TEXT_H);
}

static void drawMode2Cursor(uint16_t pos) {
    int x, y;
    if (!mode2CursorPos(pos, x, y)) {
        hideCursor();
        return;
    }
    hideCursor();
    cursorX = x;
    cursorY = y;
    showCursor();
}

static void updateMode2(uint32_t now) {
    if (typingActive) {
        if (now < thinkUntil) {
            int x, y;
            if (mode2CursorPos(0, x, y)) {
                cursorX = x;
                cursorY = y;
                bool phase = ((now / 400) % 2) == 0;
                if (phase) showCursor();
                else hideCursor();
            }
            return;
        }
        if (now >= nextRevealAt && idx < wrappedLen) {
            char c = wrapped[idx];
            idx++;
            nextRevealAt = now + (c == '\n' ? 80 : revealDelay(c));
            canvasDirty = true;
        }
        int ln = lineForIndex(idx);
        int target = targetScrollForLine(ln);
        if (scrollOffset < target) {
            scrollOffset++;
            canvasDirty = true;
        } else if (scrollOffset > target) {
            scrollOffset--;
            canvasDirty = true;
        }
        if (canvasDirty) {
            hideCursor();
            blitMode2Text(idx);
            canvasDirty = false;
            drawMode2Cursor(idx);
        }
        if (idx >= wrappedLen) {
            typingActive = false;
            typingFinished = true;
            finishedAt = now;
            mode2Done = true;
            mode2PauseUntil = now + 1200;
            scrollReturning = (scrollOffset > 0);
            scrollAtBottom = false;
            scrollHoldUntil = now + 600;
            lastScrollUpdate = now;
            scrollAccum = 0;
            hideCursor();
        }
        return;
    }

    bool needBlit = false;
    if (mode2Done) {
        if (now >= mode2PauseUntil) {
            if (maxScroll <= 0) {
                textScrolling = false;
            } else if (scrollReturning) {
                textScrolling = false;
                if (scrollOffset > 0) {
                    scrollOffset -= 3;
                    if (scrollOffset < 0) scrollOffset = 0;
                    needBlit = true;
                }
                if (scrollOffset == 0) {
                    scrollReturning = false;
                    scrollAtBottom = false;
                    scrollHoldUntil = now + 650;
                    lastScrollUpdate = now;
                    scrollAccum = 0;
                }
            } else if (scrollAtBottom) {
                textScrolling = false;
                if (now >= scrollHoldUntil) {
                    scrollReturning = true;
                    scrollOffset = maxScroll;
                }
            } else if (now < scrollHoldUntil) {
                lastScrollUpdate = now;
                textScrolling = false;
            } else {
                textScrolling = true;
                uint32_t dt = now - lastScrollUpdate;
                lastScrollUpdate = now;
                if (dt > 250) dt = 250;
                scrollAccum += (float)dt * M2_SCROLL_PX_PER_SEC / 1000.0f;
                int steps = (int)scrollAccum;
                if (steps > 0) {
                    scrollAccum -= steps;
                    scrollOffset += steps;
                    if (scrollOffset >= maxScroll) {
                        scrollOffset = maxScroll;
                        scrollAtBottom = true;
                        scrollHoldUntil = now + 2500;
                        textScrolling = false;
                    }
                    needBlit = true;
                }
            }
        } else {
            lastScrollUpdate = now;
            scrollAccum = 0;
            textScrolling = false;
        }
    }

    bool glitch = (activeEvent == EV_GLITCH);
    if (glitch) {
        if (lastGlitchFrame == 0 || now - lastGlitchFrame >= 45) {
            lastGlitchFrame = now;
            needBlit = true;
        }
    }
    if (needBlit || canvasDirty) {
        hideCursor();
        blitMode2Text(idx);
        canvasDirty = false;
        if (glitch) drawGlitchBars(now);
    }
    if (!glitch) lastGlitchFrame = 0;
}

// ---- thought rendering -----------------------------------------------------
void displayStartTyping(const String& text, const String& mood, uint32_t now,
                        int mode) {
    displayStop();
    setLayout(mode);
    thoughtColor = textColorForMood(mood);
    baseExpr = deriveExpression(mood, text);

    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);

    uint32_t thinkPause = 900 + (esp_random() % 900);
    thinkUntil = now + thinkPause;
    nextRevealAt = thinkUntil;
    finishedAt = 0;
    idx = 0;
    canvasDirty = true;

    if (mode == MODE_ROBOT) {
        faceColor = thoughtColor;
        initFace(now);
        drawFaceBase();
        drawFaceFrame(now, false);
        wrapText(text);
        maxScroll = computeMaxScroll();
        scrollOffset = 0;
        scrollAccum = 0;
        mode2Done = false;
        mode2PauseUntil = 0;
        scrollReturning = false;
        scrollAtBottom = false;
        scrollHoldUntil = 0;
        textScrolling = false;
        lastScrollUpdate = now;
        lastGlitchFrame = 0;
        typingActive = wrappedLen > 0;
        if (!typingActive) {
            typingFinished = true;
            mode2Done = true;
            finishedAt = now;
            mode2PauseUntil = now + 1200;
            scrollHoldUntil = now + 600;
            idx = wrappedLen;
        }
        hideCursor();
        blitMode2Text(idx);
        canvasDirty = false;
        if (wrappedLen > 0) {
            cursorShown = false;
            drawMode2Cursor(0);
            blinkingNow = true;
        }
        return;
    }

    gfx->setTextSize(fontSize);
    gfx->setTextColor(thoughtColor);
    wrapText(text);
    curX = marginX;
    curY = textTop;
    cursorX = marginX;
    cursorY = textTop;
    typingActive = wrappedLen > 0;
    if (!typingActive) {
        typingFinished = true;
        finishedAt = now;
    }
    cursorShown = false;
    showCursor();
    blinkingNow = true;
}

void displayShowStatic(const String& text, const String& mood, int mode) {
    displayStop();
    setLayout(mode);
    thoughtColor = textColorForMood(mood);
    baseExpr = deriveExpression(mood, text);
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);

    uint32_t now = millis();
    if (mode == MODE_ROBOT) {
        faceColor = thoughtColor;
        initFace(now);
        drawFaceBase();
        drawFaceFrame(now, false);
        wrapText(text);
        idx = wrappedLen;
        maxScroll = computeMaxScroll();
        scrollOffset = 0;
        scrollAccum = 0;
        typingActive = false;
        typingFinished = false;
        mode2Done = true;
        mode2PauseUntil = now + 1200;
        scrollReturning = false;
        scrollAtBottom = false;
        scrollHoldUntil = now + 1200;
        textScrolling = false;
        lastScrollUpdate = now;
        lastGlitchFrame = 0;
        hideCursor();
        blitMode2Text(idx);
        canvasDirty = false;
        return;
    }

    gfx->setTextSize(fontSize);
    gfx->setTextColor(thoughtColor);
    wrapText(text);
    int x = marginX, y = textTop;
    for (uint16_t i = 0; i < wrappedLen; i++) {
        char c = wrapped[i];
        if (c == '\n') {
            x = marginX;
            y += lineH;
            continue;
        }
        if (y + charH <= SCREEN_H) {
            gfx->setCursor(x, y);
            char buf[2] = {c, '\0'};
            gfx->print(buf);
        }
        x += charW;
    }
}

void displayUpdate(uint32_t now) {
    if (faceVisible && (int32_t)(now - nextFaceFrame) >= 0) {
        bool talking = typingActive && now >= thinkUntil;
        drawFaceFrame(now, talking);
        nextFaceFrame = now + FACE_INTERVAL_MS;
    }

    if (layoutMode == MODE_ROBOT && faceVisible) {
        updateMode2(now);
        return;
    }

    if (typingActive) {
        if (now < thinkUntil) {
            bool phase = ((now / 400) % 2) == 0;
            if (phase) showCursor();
            else hideCursor();
            return;
        }
        while (typingActive && now >= nextRevealAt && idx < wrappedLen) {
            char c = wrapped[idx];
            hideCursor();
            if (c == '\n') {
                curX = marginX;
                curY += lineH;
                idx++;
                nextRevealAt = now + 80;
                setCursorPos(curX, curY);
                showCursor();
            } else {
                if (curY + charH <= SCREEN_H) {
                    gfx->setTextSize(fontSize);
                    gfx->setTextColor(thoughtColor);
                    gfx->setCursor(curX, curY);
                    char buf[2] = {c, '\0'};
                    gfx->print(buf);
                }
                curX += charW;
                idx++;
                nextRevealAt = now + revealDelay(c);
                setCursorPos(curX, curY);
                showCursor();
            }
            break;
        }
        if (idx >= wrappedLen) {
            typingActive = false;
            typingFinished = true;
            finishedAt = now;
        }
        return;
    }

    if (typingFinished) {
        if (now - finishedAt < 5000) {
            bool phase = ((now / 450) % 2) == 0;
            if (phase) showCursor();
            else hideCursor();
            blinkingNow = phase;
        } else if (cursorShown) {
            hideCursor();
            blinkingNow = false;
        }
    }
}

bool displayTypingActive() {
    return typingActive;
}

bool displayCursorBlinking() {
    return blinkingNow;
}
