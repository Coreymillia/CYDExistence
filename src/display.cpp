#include "display.h"
#include "config.h"
#include <Arduino_GFX_Library.h>

// ---- display hardware (same wiring as the working Cosmic-CYD project) -----
static Arduino_DataBus* bus =
    new Arduino_HWSPI(GFX_DC, GFX_CS, GFX_SCK, GFX_MOSI, GFX_MISO);
static Arduino_GFX* gfx =
    new Arduino_ILI9341(bus, GFX_NOT_DEFINED, GFX_ROTATION);

// ---- LEDC channels ---------------------------------------------------------
static const uint8_t BL_CH = 7;
static const uint8_t LED_R_CH = 4;
static const uint8_t LED_G_CH = 5;
static const uint8_t LED_B_CH = 6;

// ---- text layout -----------------------------------------------------------
static const uint8_t TEXT_SIZE = 2;
static const int CHAR_W = 6 * TEXT_SIZE;   // 12 px
static const int CHAR_H = 8 * TEXT_SIZE;   // 16 px
static const int LINE_H = 18;
static const int MARGIN_X = 14;
static const int MARGIN_Y = 14;
static const int CHARS_PER_LINE = (SCREEN_W - 2 * MARGIN_X) / CHAR_W;  // 24
static const int MAX_LINES = (SCREEN_H - 2 * MARGIN_Y) / LINE_H;       // 11
static const int CURSOR_OX = 2, CURSOR_OY = 3;
static const int CURSOR_W = 8, CURSOR_H = 11;

static const uint16_t BG = 0x0000;
static const uint16_t DIM = 0x4208;

// ---- typing animation state ------------------------------------------------
static char wrapped[360];
static uint16_t wrappedLen = 0;
static uint16_t idx = 0;
static int curX = MARGIN_X, curY = MARGIN_Y;
static int cursorX = MARGIN_X, cursorY = MARGIN_Y;
static bool cursorShown = false;
static bool typingActive = false;
static bool typingFinished = false;
static bool blinkingNow = false;
static uint32_t thinkUntil = 0;
static uint32_t nextRevealAt = 0;
static uint32_t finishedAt = 0;
static uint16_t thoughtColor = 0xFFFF;

static bool wrapText(const String& src) {
    wrappedLen = 0;
    int col = 0, line = 0;
    const int n = src.length();
    int i = 0;
    auto push = [&](char c) {
        if (wrappedLen + 1 < (int)sizeof(wrapped)) wrapped[wrappedLen++] = c;
    };
    while (i < n && line < MAX_LINES) {
        while (i < n && (src.charAt(i) == ' ' || src.charAt(i) == '\n')) i++;
        if (i >= n) break;
        int start = i;
        while (i < n && src.charAt(i) != ' ' && src.charAt(i) != '\n') i++;
        String word = src.substring(start, i);
        int wl = word.length();

        if (col > 0) {
            if (col + 1 + wl > CHARS_PER_LINE) {
                push('\n');
                line++;
                col = 0;
                if (line >= MAX_LINES) break;
            } else {
                push(' ');
                col++;
            }
        }
        int pos = 0;
        while (pos < wl && line < MAX_LINES) {
            int room = CHARS_PER_LINE - col;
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

static void hideCursor() {
    if (!cursorShown) return;
    gfx->fillRect(cursorX + CURSOR_OX, cursorY + CURSOR_OY, CURSOR_W, CURSOR_H, BG);
    cursorShown = false;
}

static void showCursor() {
    if (cursorShown) return;
    gfx->fillRect(cursorX + CURSOR_OX, cursorY + CURSOR_OY, CURSOR_W, CURSOR_H,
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

void displayBegin(bool invert) {
    if (!gfx->begin()) {
        Serial.println("[display] gfx->begin() failed");
    }
    gfx->setRotation(GFX_ROTATION);
    gfx->invertDisplay(invert);

    // backlight via LEDC
    ledcSetup(BL_CH, 5000, 8);
    ledcAttachPin(GFX_BL, BL_CH);
    displayBacklight(200);

    // RGB LED, active LOW: 255 duty = off
    ledcSetup(LED_R_CH, 5000, 8);
    ledcSetup(LED_G_CH, 5000, 8);
    ledcSetup(LED_B_CH, 5000, 8);
    ledcAttachPin(LED_R, LED_R_CH);
    ledcAttachPin(LED_G, LED_G_CH);
    ledcAttachPin(LED_B, LED_B_CH);
    displayLedOff();

    gfx->fillScreen(BG);
    gfx->setTextSize(TEXT_SIZE);
}

void displaySetInvert(bool invert) {
    gfx->invertDisplay(invert);
}

void displayBacklight(uint8_t level) {
    ledcWrite(BL_CH, level);
}

void displayLedOff() {
    ledcWrite(LED_R_CH, 255);
    ledcWrite(LED_G_CH, 255);
    ledcWrite(LED_B_CH, 255);
}

static void setLed(uint8_t r, uint8_t g, uint8_t b) {
    // active low, kept subtle
    ledcWrite(LED_R_CH, 255 - r);
    ledcWrite(LED_G_CH, 255 - g);
    ledcWrite(LED_B_CH, 255 - b);
}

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
               m.indexOf("lone") >= 0 || m.indexOf("melan") >= 0) {
        r = 90; g = 50; b = 170;
    } else if (m.indexOf("calm") >= 0 || m.indexOf("observ") >= 0 ||
               m.indexOf("quiet") >= 0 || m.indexOf("content") >= 0) {
        r = 40; g = 140; b = 70;
    } else {
        r = 110; g = 110; b = 110;
    }
}

void displayMoodLed(const String& mood) {
    uint8_t r, g, b;
    moodRgb(mood, r, g, b);
    setLed(r, g, b);
}

uint16_t displayMoodColor(const String& mood) {
    uint8_t r, g, b;
    moodRgb(mood, r, g, b);
    // lift the text colour from the same palette so it is readable
    r = (uint8_t)min(255, (int)r * 2 + 60);
    g = (uint8_t)min(255, (int)g * 2 + 60);
    b = (uint8_t)min(255, (int)b * 2 + 60);
    return gfx->color565(r, g, b);
}

void displayClear() {
    gfx->fillScreen(BG);
}

void displayShowMessage(const String& line1, const String& line2,
                        uint16_t color565) {
    typingActive = false;
    typingFinished = false;
    hideCursor();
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

void displayShowSetup(const String& ssid, const String& ip) {
    typingActive = false;
    typingFinished = false;
    hideCursor();
    gfx->fillScreen(BG);

    gfx->setTextSize(3);
    gfx->setTextColor(gfx->color565(80, 220, 220));
    gfx->setCursor(18, 14);
    gfx->print("EXISTENCE");

    gfx->setTextSize(2);
    gfx->setTextColor(0xBDF7);
    gfx->setCursor(18, 52);
    gfx->print("setup mode");

    gfx->setTextColor(gfx->color565(255, 200, 90));
    gfx->setCursor(18, 88);
    gfx->print("Join WiFi:");
    gfx->setTextColor(0xFFFF);
    gfx->setCursor(18, 108);
    gfx->print(ssid);

    gfx->setTextColor(gfx->color565(255, 200, 90));
    gfx->setCursor(18, 136);
    gfx->print("Open:");
    gfx->setTextColor(0xFFFF);
    gfx->setCursor(18, 156);
    gfx->print(ip);

    gfx->setTextSize(1);
    gfx->setTextColor(gfx->color565(140, 140, 140));
    gfx->setCursor(18, 190);
    gfx->print("Enter WiFi, Groq key, wake/sleep times.");
    gfx->setCursor(18, 204);
    gfx->print("Hold the screen 3 seconds anytime to reopen.");
}

void displayStartTyping(const String& text, const String& mood, uint32_t now) {
    hideCursor();
    thoughtColor = displayMoodColor(mood);
    typingActive = false;
    typingFinished = false;
    blinkingNow = false;

    gfx->fillScreen(BG);
    gfx->setTextSize(TEXT_SIZE);
    gfx->setTextColor(thoughtColor);

    wrapText(text);
    idx = 0;
    curX = MARGIN_X;
    curY = MARGIN_Y;
    cursorX = MARGIN_X;
    cursorY = MARGIN_Y;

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

void displayUpdate(uint32_t now) {
    if (typingActive) {
        if (now < thinkUntil) {
            // blink during the initial thinking pause
            bool phase = ((now / 400) % 2) == 0;
            if (phase) showCursor();
            else hideCursor();
            return;
        }
        while (typingActive && now >= nextRevealAt && idx < wrappedLen) {
            char c = wrapped[idx];
            hideCursor();
            if (c == '\n') {
                curX = MARGIN_X;
                curY += LINE_H;
                idx++;
                nextRevealAt = now + 80;
                setCursorPos(curX, curY);
                showCursor();
            } else {
                if (curY + CHAR_H <= SCREEN_H) {
                    gfx->setCursor(curX, curY);
                    char buf[2] = {c, '\0'};
                    gfx->print(buf);
                }
                curX += CHAR_W;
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
