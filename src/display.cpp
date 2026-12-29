#include "display.h"
#include "config.h"
#include <Arduino_GFX_Library.h>
#include <display/Arduino_ILI9341.h>
#include <math.h>

// RGB565 is already defined by Arduino_GFX.h (same formula).

// ---- display hardware (same wiring as the working Cosmic-CYD project) -----
static Arduino_DataBus* bus =
    new Arduino_HWSPI(GFX_DC, GFX_CS, GFX_SCK, GFX_MOSI, GFX_MISO);

// Arduino_GFX has no runtime RGB/BGR API, so subclass the ILI9341 driver and
// re-issue MADCTL with/without the BGR bit. This is the same idea SquachWatch
// uses: reissue the rotation bits and toggle only the colour-order bit.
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

private:
    bool colorSwap = false;
};

static ExistenceDisplay* gfx =
    new ExistenceDisplay(bus, GFX_NOT_DEFINED, GFX_ROTATION);

// ---- LEDC channels ---------------------------------------------------------
static const uint8_t BL_CH = 7;
static const uint8_t LED_R_CH = 4;
static const uint8_t LED_G_CH = 5;
static const uint8_t LED_B_CH = 6;

// ---- colours ---------------------------------------------------------------
static const uint16_t BG = 0x0000;
static const uint16_t HDR_BG = RGB565(10, 14, 18);
static const uint16_t HDR_LINE = RGB565(40, 52, 62);
static const uint16_t HDR_ICON = RGB565(190, 205, 215);
static const uint16_t HDR_ACTIVE = RGB565(80, 220, 220);
static const uint16_t BTN_BG = RGB565(30, 38, 46);
static const uint16_t BTN_BORDER = RGB565(86, 102, 116);
static const uint16_t BTN_TEXT = RGB565(230, 238, 244);
static const uint16_t BTN_NEUTRAL = RGB565(122, 128, 136);
static const uint16_t BTN_NEUTRAL_BORDER = RGB565(206, 212, 220);
static const uint16_t FACE_BG = RGB565(22, 30, 38);
static const uint16_t FACE_EAR = RGB565(38, 50, 62);
static const uint16_t FACE_EYE = RGB565(232, 240, 246);
static const uint16_t FACE_PUPIL = RGB565(14, 20, 28);
static const uint16_t FACE_MOUTH = RGB565(8, 12, 16);
static const uint16_t FACE_TEETH = RGB565(220, 230, 236);
static const uint16_t TEAR_COLOR = RGB565(120, 210, 255);

// ---- layout (set per mode) -------------------------------------------------
static uint8_t fontSize = 2;
static int charW = 12, charH = 16, lineH = 18;
static int marginX = 14, textTop = HEADER_H + 8;
static int charsPerLine = 24, maxLines = 10;
static int cursorOX = 2, cursorOY = 3, cursorW = 8, cursorH = 11;

// ---- typing animation state ------------------------------------------------
static char wrapped[360];
static uint16_t wrappedLen = 0;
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

static void setLayout(int mode) {
    if (mode == MODE_ROBOT) {
        fontSize = 1;
        charW = 6;
        charH = 8;
        lineH = 10;
        marginX = 8;
        textTop = 140;
        charsPerLine = 50;
        maxLines = 9;
        cursorOX = 1;
        cursorOY = 1;
        cursorW = 4;
        cursorH = 6;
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
    return wrappedLen > 0;
}

// ---- cursor ----------------------------------------------------------------
static void hideCursor() {
    if (!cursorShown) return;
    gfx->fillRect(cursorX + cursorOX, cursorY + cursorOY, cursorW, cursorH, BG);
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
    // active low, kept subtle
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

    gfx->fillScreen(BG);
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
    gfx->fillCircle(cx, cy, 3, HDR_BG);
}

void displayDrawHeader(int mode, bool settingsActive) {
    gfx->fillRect(0, 0, SCREEN_W, HEADER_H, HDR_BG);
    gfx->drawFastHLine(0, HEADER_H - 1, SCREEN_W, HDR_LINE);

    uint16_t backC = settingsActive ? HDR_ACTIVE : HDR_ICON;
    uint16_t fwdC = settingsActive ? HDR_LINE : HDR_ICON;
    int midY = HEADER_H / 2;

    // back arrow
    gfx->fillTriangle(16, midY, 28, midY - 7, 28, midY + 7, backC);
    // forward arrow
    gfx->fillTriangle(80, midY, 68, midY - 7, 68, midY + 7, fwdC);

    const char* label = settingsActive ? "SETTINGS"
                       : (mode == MODE_ROBOT ? "MODE 2" : "MODE 1");
    int tw = (int)strlen(label) * 12;
    gfx->setTextSize(2);
    gfx->setTextColor(HDR_ICON);
    gfx->setCursor((SCREEN_W - tw) / 2, 6);
    gfx->print(label);

    drawGear(HDR_SET_X + 24, midY, settingsActive ? HDR_ACTIVE : HDR_ICON);
}

// ---- settings / setup screens ---------------------------------------------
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

void displayDrawSettings(bool invertOn, bool colorSwapOn, bool demoOn) {
    displayStop();
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, BG);

    static const char* LABELS[SET_ROW_COUNT] = {
        "INVERT DISPLAY", "COLOR SWAP", "DEMO MODE", "OPEN AP SETTINGS", "BACK"
    };
    const char* vals[SET_ROW_COUNT] = {
        invertOn ? "ON" : "OFF",
        colorSwapOn ? "ON" : "OFF",
        demoOn ? "ON" : "OFF",
        ">",
        ""
    };
    bool active[SET_ROW_COUNT] = {invertOn, colorSwapOn, demoOn, false, false};

    for (int i = 0; i < SET_ROW_COUNT; i++) {
        int y = SET_ROW_Y + i * SET_ROW_GAP;
        drawButtonBox(SET_ROW_X, y, SET_ROW_W, SET_ROW_H, LABELS[i], vals[i],
                      false, active[i]);
    }
}

void displayShowSetup(const String& ssid, const String& ip, bool invertOn) {
    displayStop();
    gfx->fillScreen(BG);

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
    gfx->fillScreen(BG);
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
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, BG);
}

void displayClearAll(int mode) {
    displayStop();
    gfx->fillScreen(BG);
    displayDrawHeader(mode, false);
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, BG);
}

void displayStop() {
    hideCursor();
    typingActive = false;
    typingFinished = false;
    faceVisible = false;
    blinkingNow = false;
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
}

static void drawFaceBase() {
    // head
    gfx->fillRoundRect(88, 48, 144, 84, 16, FACE_BG);
    gfx->drawRoundRect(88, 48, 144, 84, 16, faceColor);
    // ears
    gfx->fillRect(80, 80, 8, 20, FACE_EAR);
    gfx->drawRect(80, 80, 8, 20, faceColor);
    gfx->fillRect(232, 80, 8, 20, FACE_EAR);
    gfx->drawRect(232, 80, 8, 20, faceColor);
}

static void drawEye(int cx, int cy, bool blink) {
    // clear eye + eyebrow area
    gfx->fillRect(cx - 16, 61, 32, 36, FACE_BG);

    if (blink) {
        gfx->fillRect(cx - 11, cy - 1, 22, 3, faceColor);
    } else {
        gfx->fillCircle(cx, cy, 11, FACE_EYE);
        gfx->drawCircle(cx, cy, 11, faceColor);
        int px = cx + gazeX;
        int py = cy + gazeY;
        gfx->fillCircle(px, py, 5, FACE_PUPIL);
        gfx->fillCircle(px - 2, py - 2, 1, 0xFFFF);
    }

    // sad eyebrows: inner ends raised toward the centre
    int x0, y0, x1, y1;
    if (cx < 160) {
        x0 = cx - 14; y0 = cy - 13;
        x1 = cx + 12; y1 = cy - 19;
    } else {
        x0 = cx - 12; y0 = cy - 19;
        x1 = cx + 14; y1 = cy - 13;
    }
    gfx->drawLine(x0, y0, x1, y1, faceColor);
    gfx->drawLine(x0, y0 + 1, x1, y1 + 1, faceColor);
}

static void drawFaceFrame(uint32_t now, bool talking) {
    // antenna + bulb
    gfx->fillRect(151, 29, 18, 18, BG);
    gfx->fillRect(159, 39, 2, 9, FACE_EAR);
    bool pulse = ((now / 650) % 2) == 0;
    uint16_t bulb = talking ? faceColor : (pulse ? faceColor : FACE_EAR);
    gfx->fillCircle(160, 34, 4, bulb);

    // blink schedule
    if (now >= nextBlinkAt) {
        blinkUntil = now + 150;
        nextBlinkAt = now + 2200 + (esp_random() % 3000);
    }
    bool blink = now < blinkUntil;

    // gaze drift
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

    drawEye(132, 82, blink);
    drawEye(188, 82, blink);

    // mouth
    gfx->fillRect(124, 96, 72, 32, FACE_BG);
    if (talking) {
        int h = 8 + (int)(fabsf(sinf((float)now * 0.016f)) * 12.0f);
        int w = 40 + (int)(sinf((float)now * 0.011f) * 4.0f);
        int mx = 160 - w / 2;
        int my = 111 - h / 2;
        gfx->fillRoundRect(mx, my, w, h, h / 2, FACE_MOUTH);
        gfx->drawRoundRect(mx, my, w, h, h / 2, faceColor);
        if (h > 12) {
            gfx->fillRect(mx + 4, my + 2, w - 8, 2, FACE_TEETH);
        }
    } else {
        for (int dx = -18; dx < 18; dx += 3) {
            int ndx = dx + 3;
            int y1 = 108 + (dx * dx) / 45;
            int y2 = 108 + (ndx * ndx) / 45;
            gfx->drawLine(160 + dx, y1, 160 + ndx, y2, faceColor);
            gfx->drawLine(160 + dx, y1 + 1, 160 + ndx, y2 + 1, faceColor);
        }
    }

    // occasional tear on the left cheek
    gfx->fillRect(114, 96, 20, 32, FACE_BG);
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
            gfx->fillCircle(123, ty, 2, TEAR_COLOR);
            gfx->fillRect(122, ty - 4, 2, 4, TEAR_COLOR);
        }
    }
}

// ---- thought rendering -----------------------------------------------------
void displayStartTyping(const String& text, const String& mood, uint32_t now,
                        int mode) {
    displayStop();
    setLayout(mode);
    thoughtColor = displayMoodColor(mood);

    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, BG);

    if (mode == MODE_ROBOT) {
        faceColor = thoughtColor;
        initFace(now);
        drawFaceBase();
        drawFaceFrame(now, false);
    }

    gfx->setTextSize(fontSize);
    gfx->setTextColor(thoughtColor);

    wrapText(text);
    idx = 0;
    curX = marginX;
    curY = textTop;
    cursorX = marginX;
    cursorY = textTop;

    uint32_t thinkPause = 900 + (esp_random() % 900);
    thinkUntil = now + thinkPause;
    nextRevealAt = thinkUntil;
    finishedAt = 0;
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
    thoughtColor = displayMoodColor(mood);

    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, BG);

    uint32_t now = millis();
    if (mode == MODE_ROBOT) {
        faceColor = thoughtColor;
        initFace(now);
        drawFaceBase();
        drawFaceFrame(now, false);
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
    // robot face animation runs continuously in mode 2
    if (faceVisible && (int32_t)(now - nextFaceFrame) >= 0) {
        bool talking = typingActive && now >= thinkUntil;
        drawFaceFrame(now, talking);
        nextFaceFrame = now + FACE_INTERVAL_MS;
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
            break;  // one character per update keeps the rhythm natural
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
