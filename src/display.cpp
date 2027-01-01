#include "display.h"
#include "config.h"
#include "settings.h"
#include "scene.h"
#include "trivia.h"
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

    // Fast RGB565 blit for a small full-frame canvas (window sky).
    void blitRGB565(int16_t x, int16_t y, const uint16_t* pixels, int16_t w,
                    int16_t h) {
        if (!pixels || w <= 0 || h <= 0 || w > SCREEN_W) return;
        static uint32_t rowBuf[SCREEN_W / 2];
        uint8_t* bytes = (uint8_t*)rowBuf;
        _bus->beginWrite();
        writeAddrWindow(x, y, w, h);
        for (int16_t j = 0; j < h; j++) {
            const uint16_t* row = pixels + (int32_t)j * w;
            uint8_t* out = bytes;
            for (int16_t i = 0; i < w; i++) {
                uint16_t c = row[i];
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
static bool optTypewriter = true;
static bool optEffects = true;
static uint8_t optScrollSpeed = 1;
static bool clk24h = false;
static bool clkSeconds = true;
static bool clkShowUtc = true;

// ---- playback mode / one-shot display cycles -------------------------------
static bool playbackOneShot = false;
static bool playbackDue = false;
static bool playbackDueSignaled = false;
static uint32_t playbackReadyAt = 0;

static void signalPlaybackDue() {
    if (playbackOneShot && !playbackDueSignaled) {
        playbackDue = true;
        playbackDueSignaled = true;
    }
}

void displaySetPlayback(bool on) {
    playbackOneShot = on;
    sceneSetOneShot(on);
}

bool displayTakePlaybackDue() {
    if (!playbackDue) return false;
    playbackDue = false;
    return true;
}

void displaySetPresenceSignal(bool on) { sceneSetPresenceSignal(on); }

// Subtle new-live-thought pulse in the empty gap of the header.
static bool newHintActive = false;
static bool newHintDrawn = false;
static uint32_t newHintStart = 0, newHintUntil = 0;
static uint16_t newHintColor = 0xFFFF;
static int8_t newHintPhase = -1;

static void clearNewHintDot() {
    if (newHintDrawn) {
        gfx->fillRect(156, 22, 9, 5, bgColor);
        newHintDrawn = false;
    }
    newHintPhase = -1;
}

void displayNewThoughtHint(const String& mood) {
    newHintColor = displayMoodColor(mood);
    newHintStart = millis();
    newHintUntil = newHintStart + 2600UL;
    newHintActive = true;
    newHintDrawn = false;
    newHintPhase = -1;
}

static void updateNewThoughtHint(uint32_t now) {
    if (!newHintActive) return;
    if ((int32_t)(now - newHintUntil) >= 0) {
        clearNewHintDot();
        newHintActive = false;
        return;
    }
    int phase = (int)((now - newHintStart) / 320UL) % 3;
    if (phase == newHintPhase) return;
    if (newHintDrawn) gfx->fillRect(156, 22, 9, 5, bgColor);
    newHintPhase = (int8_t)phase;
    gfx->fillCircle(160, 24, phase == 0 ? 2 : 1, newHintColor);
    newHintDrawn = true;
}

void displaySetClock(bool use24h, bool showSeconds, bool showUtc) {
    clk24h = use24h;
    clkSeconds = showSeconds;
    clkShowUtc = showUtc;
}

static const char* SCROLL_SPEED_NAMES[] = {"SLOW", "NORMAL", "FAST"};

void displaySetOptions(bool typewriter, bool effects, uint8_t scrollSpeed) {
    optTypewriter = typewriter;
    optEffects = effects;
    optScrollSpeed = scrollSpeed > 2 ? 2 : scrollSpeed;
}

const char* displayScrollSpeedName(uint8_t idx) {
    return SCROLL_SPEED_NAMES[idx < 3 ? idx : 1];
}

const char* displaySleepStyleName(uint8_t idx) {
    static const char* NAMES[3] = {"CANNED", "VISUAL", "MIX"};
    return NAMES[idx < 3 ? idx : 2];
}

Arduino_GFX* displayGetGfx() {
    return gfx;
}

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

static float m2ScrollPxPerSec() {
    if (optScrollSpeed == 0) return 10.0f;
    if (optScrollSpeed == 2) return 26.0f;
    return 16.0f;
}

// ---- mode 1 canvas / polish state ------------------------------------------
static SafeCanvasMono* mainCanvas = nullptr;
static bool mainCanvasReady = false;
static bool contentActive = false;
static bool m1FadeActive = false;
static uint32_t m1FadeStart = 0, m1FadeUntil = 0;
static uint32_t m1LastRedrawAt = 0;
static uint8_t m1Fx = 0;  // 0 none, 1 soft pulse, 2 scanline sweep, 3 highlight sweep
static uint32_t m1FxStart = 0, m1FxUntil = 0, m1FxNextAt = 0, m1FxLastBlit = 0;
static bool m1Overflow = false;
static int m1ScrollOffset = 0, m1MaxScroll = 0;
static bool m1ScrollAtBottom = false;
static uint32_t m1HoldUntil = 0, m1ScrollHoldUntil = 0, m1LastScrollUpdate = 0;
static float m1ScrollAccum = 0;
static int m1FxLine = 0, m1FxLastChunk = -1;

// ---- typing animation state ------------------------------------------------
static char wrapped[360];
static uint16_t wrappedLen = 0;
static uint16_t lineStart[24];
static uint8_t lineLen[24];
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
static SafeCanvasMono* m5Canvas = nullptr;
static bool m5CanvasReady = false;
static int vpX = 0, vpY = M2_TEXT_Y, vpW = SCREEN_W, vpH = M2_TEXT_H,
           vpPad = M2_PAD;
static SafeCanvasMono* vpCanvas = nullptr;
static bool vpCanvasReady = false;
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
static bool replayTyping = false;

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

static void ensureCanvasForMode(int mode);

static void setLayout(int mode) {
    layoutMode = mode;
    if (mode == MODE_ROBOT || mode == MODE_CLOCK || mode == MODE_WEATHER) {
        // big readable text, same size as mode 1, scrolled inside a viewport
        fontSize = 2;
        charW = 12;
        charH = 16;
        lineH = 18;
        marginX = 14;
        textTop = M2_TEXT_Y + M2_PAD;
        charsPerLine = 24;
        maxLines = 20;
        cursorOX = 2;
        cursorOY = 3;
        cursorW = 8;
        cursorH = 11;
        vpX = 0;
        vpY = M2_TEXT_Y;
        vpW = SCREEN_W;
        vpH = M2_TEXT_H;
        vpPad = M2_PAD;
        ensureCanvasForMode(mode);
        vpCanvas = textCanvas;
        vpCanvasReady = canvasReady;
    } else if (mode == MODE_SCREEN) {
        // centered window panel: 20 chars x 7 visible lines, size 2
        fontSize = 2;
        charW = 12;
        charH = 16;
        lineH = 18;
        marginX = 0;
        textTop = WIN_VIEW_Y + 5;
        charsPerLine = 20;
        maxLines = 20;
        cursorOX = 2;
        cursorOY = 3;
        cursorW = 8;
        cursorH = 11;
        vpX = WIN_VIEW_X;
        vpY = WIN_VIEW_Y;
        vpW = WIN_VIEW_W;
        vpH = WIN_VIEW_H;
        vpPad = 5;
        ensureCanvasForMode(mode);
        vpCanvas = m5Canvas;
        vpCanvasReady = m5CanvasReady;
    } else {
        if (mode == MODE_CALM) ensureCanvasForMode(mode);
        if (mode != MODE_SCENE) sceneReleaseCanvas();
        vpCanvas = nullptr;
        vpCanvasReady = false;
        fontSize = 2;
        charW = 12;
        charH = 16;
        lineH = 20;  // a little more air between lines
        marginX = 14;
        textTop = HEADER_H + 8;
        charsPerLine = 24;
        maxLines = 20;  // allow wrapping past the 10 visible lines (overflow replay)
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
            if (lineCount < 24) {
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

static void ensureCanvasForMode(int mode) {
    if (mode == MODE_CALM) {
        if (!mainCanvas) {
            mainCanvas = new SafeCanvasMono(SCREEN_W, SCREEN_H - HEADER_H);
            mainCanvasReady = mainCanvas && mainCanvas->begin();
            if (!mainCanvasReady)
                Serial.println("[display] main canvas allocation failed");
        }
    } else if (mode == MODE_ROBOT || mode == MODE_CLOCK ||
               mode == MODE_WEATHER) {
        if (!textCanvas) {
            textCanvas = new SafeCanvasMono(SCREEN_W, M2_TEXT_H);
            canvasReady = textCanvas && textCanvas->begin();
            if (!canvasReady)
                Serial.println("[display] text canvas allocation failed");
        }
    } else if (mode == MODE_SCREEN) {
        if (!m5Canvas) {
            m5Canvas = new SafeCanvasMono(WIN_VIEW_W, WIN_VIEW_H);
            m5CanvasReady = m5Canvas && m5Canvas->begin();
            if (!m5CanvasReady)
                Serial.println("[display] window canvas allocation failed");
        }
    }
}

void displayAllocateCanvases() { ensureCanvasForMode(layoutMode); }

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

void displayBlitRGB565(int16_t x, int16_t y, const uint16_t* pixels,
                       int16_t w, int16_t h) {
    gfx->blitRGB565(x, y, pixels, w, h);
}

void displayLedOff() {
    ledcWrite(LED_R_CH, 255);
    ledcWrite(LED_G_CH, 255);
    ledcWrite(LED_B_CH, 255);
}

// ---- header ----------------------------------------------------------------
static void drawRefreshIcon(int cx, int cy, uint16_t c) {
    const float start = 0.61f;   // ~35 deg
    const float end = 5.32f;     // ~305 deg (270 deg sweep, gap upper-right)
    int px = 0, py = 0;
    for (int i = 0; i <= 10; i++) {
        float a = start + (end - start) * (float)i / 10.0f;
        int x = cx + (int)(cosf(a) * 6.0f);
        int y = cy + (int)(sinf(a) * 6.0f);
        if (i > 0) gfx->drawLine(px, py, x, y, c);
        px = x;
        py = y;
    }
    // Arrowhead at the end of the sweep, pointing clockwise.
    const float tang = 0.9f;
    int tx = (int)(-sinf(end) * 4.0f);
    int ty = (int)(cosf(end) * 4.0f);
    int rx = (int)(cosf(end) * 3.0f);
    int ry = (int)(sinf(end) * 3.0f);
    (void)tang;
    gfx->fillTriangle(px + tx, py + ty, px + rx, py + ry, px - rx, py - ry,
                      c);
}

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
                       uint16_t used, uint16_t budget, const String& quotaTag,
                       bool demoMode, bool sleeping, bool alertActive,
                       bool questionPending) {
    gfx->fillRect(0, 0, SCREEN_W, HEADER_H, bgColor);
    gfx->drawFastHLine(0, HEADER_H - 1, SCREEN_W, HDR_LINE);

    uint16_t backC = settingsActive ? HDR_ACTIVE : HDR_ICON;
    uint16_t fwdC = settingsActive ? HDR_LINE : HDR_ICON;
    int midY = HEADER_H / 2;

    gfx->fillTriangle(12, midY, 24, midY - 7, 24, midY + 7, backC);
    gfx->fillTriangle(68, midY, 56, midY - 7, 56, midY + 7, fwdC);

    // main-view icons: history, question, chat (hidden in settings)
    if (!settingsActive) {
        gfx->drawFastHLine(86, midY - 5, 12, HDR_ICON);
        gfx->drawFastHLine(86, midY, 12, HDR_ICON);
        gfx->drawFastHLine(86, midY + 5, 12, HDR_ICON);
        if (questionPending) {
            gfx->setTextSize(2);
            gfx->setTextColor(RGB565(255, 200, 90));
            gfx->setCursor(109, 6);
            gfx->print("?");
        }
        if (!sleeping) {
            // chat bubble icon
            gfx->fillRoundRect(130, 8, 14, 10, 3, HDR_ICON);
            gfx->fillTriangle(132, 16, 132, 21, 138, 18, HDR_ICON);
            gfx->fillCircle(134, 13, 1, bgColor);
            gfx->fillCircle(139, 13, 1, bgColor);
        }
        // refresh/replay latest icon
        drawRefreshIcon(181, 14, sleeping ? HDR_LINE : HDR_ICON);
    }

    char label[20];
    if (settingsActive) {
        snprintf(label, sizeof(label), "S%d/%d", settingsPage + 1,
                 SETTINGS_PAGES);
    } else {
        snprintf(label, sizeof(label), "M%d", mode);
    }
    int tw = (int)strlen(label) * 12;
    gfx->setTextSize(2);
    gfx->setTextColor(HDR_ICON);
    gfx->setCursor((SCREEN_W - tw) / 2, 6);
    gfx->print(label);

    // per-model request counter for the selected/active model, right before gear
    uint16_t cc = HDR_ICON;
    if (!demoMode && budget > 0) {
        if (used >= budget) cc = RGB565(255, 110, 90);
        else if ((int)used * 5 >= (int)budget * 4) cc = RGB565(255, 200, 90);
    } else if (demoMode) {
        cc = RGB565(255, 200, 90);
    }
    gfx->setTextSize(1);
    if (demoMode) {
        const char* counter = "DEMO";
        int cw = (int)strlen(counter) * 6;
        gfx->setTextColor(cc);
        gfx->setCursor(HDR_SET_X + 2 - cw, 10);
        gfx->print(counter);
    } else if (quotaTag.length()) {
        // Tag above count so "120B" + "100/100" never overlaps the alert/sleep icons.
        int tagW = (int)quotaTag.length() * 6;
        gfx->setTextColor(HDR_ICON);
        gfx->setCursor(HDR_SET_X + 2 - tagW, 3);
        gfx->print(quotaTag);
        char countBuf[16];
        snprintf(countBuf, sizeof(countBuf), "%u/%u", (unsigned)used,
                 (unsigned)budget);
        int cw = (int)strlen(countBuf) * 6;
        gfx->setTextColor(cc);
        gfx->setCursor(HDR_SET_X + 2 - cw, 15);
        gfx->print(countBuf);
    } else {
        char counter[16];
        snprintf(counter, sizeof(counter), "%u/%u", (unsigned)used,
                 (unsigned)budget);
        int cw = (int)strlen(counter) * 6;
        gfx->setTextColor(cc);
        gfx->setCursor(HDR_SET_X + 2 - cw, 10);
        gfx->print(counter);
    }

    drawGear(HDR_SET_X + 24, midY, settingsActive ? HDR_ACTIVE : HDR_ICON);

    // red NWS alert indicator (tap it to jump to Mode 4)
    if (alertActive) {
        gfx->fillCircle(200, 14, 7, RGB565(235, 60, 50));
        gfx->setTextSize(1);
        gfx->setTextColor(0xFFFF);
        gfx->setCursor(197, 10);
        gfx->print("!");
    }

    // sleep indicator: small crescent moon
    if (sleeping) {
        uint16_t moon = RGB565(150, 190, 255);
        gfx->fillCircle(224, 14, 6, moon);
        gfx->fillCircle(228, 12, 5, bgColor);
        gfx->fillCircle(233, 8, 1, moon);
    }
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
                             const String& lat, const String& lon,
                             bool typewriterOn, bool effectsOn,
                             uint8_t scrollSpeed, const String& tzLabel,
                             bool clock24On, bool clockSecOn,
                             bool clockUtcOn, uint8_t sleepStyle,
                             bool clockChimeOn, bool pauseGroqOn,
                             bool playbackOn, const String& contentSource,
                             uint8_t nwsMixPerDay, bool sdEnabledOn,
                             const String& modelLabel,
                             uint8_t modelSoftLimit,
                             const String& providerLabel,
                             bool deepseekKeySet,
                             bool deepseekPeakSaver,
                             bool pjEnabled,
                             const String& pjColorName,
                             const String& pjSpeedName,
                             uint8_t mixMask) {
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
    } else if (page == 2) {
        drawActionRow(SET_ROW_Y + 0 * SET_ROW_GAP, "LATITUDE",
                      lat.length() ? lat : String("not set"));
        drawActionRow(SET_ROW_Y + 1 * SET_ROW_GAP, "LONGITUDE",
                      lon.length() ? lon : String("not set"));
        drawAdjustRow(SET_ROW_Y + 2 * SET_ROW_GAP, "REQUESTS/DAY",
                      String(budget), false);
        drawActionRow(SET_ROW_Y + 3 * SET_ROW_GAP, "REFRESH WEATHER",
                      String(">"));
    } else if (page == 3) {
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 0 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "TYPEWRITER", typewriterOn ? "ON" : "OFF",
                      false, typewriterOn);
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 1 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "SUBTLE EFFECTS", effectsOn ? "ON" : "OFF",
                      false, effectsOn);
        drawAdjustRow(SET_ROW_Y + 2 * SET_ROW_GAP, "SCROLL SPEED",
                      String(displayScrollSpeedName(scrollSpeed)), false);
        drawActionRow(SET_ROW_Y + 3 * SET_ROW_GAP, "HISTORY LOG", String(">"));
    } else if (page == 4) {
        drawAdjustRow(SET_ROW_Y + 0 * SET_ROW_GAP, "TIMEZONE", tzLabel, false);
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 1 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "24-HOUR CLOCK", clock24On ? "ON" : "OFF",
                      false, clock24On);
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 2 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "CLOCK SECONDS", clockSecOn ? "ON" : "OFF",
                      false, clockSecOn);
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 3 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "SHOW UTC CLOCK", clockUtcOn ? "ON" : "OFF",
                      false, clockUtcOn);
    } else if (page == 5) {
        drawAdjustRow(SET_ROW_Y + 0 * SET_ROW_GAP, "SLEEP SCREEN",
                      String(displaySleepStyleName(sleepStyle)), false);
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 1 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "CLOCK CHIME", clockChimeOn ? "ON" : "OFF",
                      false, clockChimeOn);
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 2 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "PAUSE GROQ", pauseGroqOn ? "ON" : "OFF",
                      false, pauseGroqOn);
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 3 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "PLAYBACK", playbackOn ? "ON" : "OFF",
                      false, playbackOn);
    } else if (page == 6) {
        drawActionRow(SET_ROW_Y + 0 * SET_ROW_GAP, "CLEAR CONVERSATION",
                      String(">"));
        drawAdjustRow(SET_ROW_Y + 1 * SET_ROW_GAP, "SOURCE",
                      contentSource, false);
        drawActionRow(SET_ROW_Y + 2 * SET_ROW_GAP, "NWS SET",
                      String(nwsMixPerDay) + "/DAY");
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 3 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "SD CARD", sdEnabledOn ? "ON" : "OFF",
                      false, sdEnabledOn);
    } else if (page == 7) {
        drawAdjustRow(SET_ROW_Y + 0 * SET_ROW_GAP, "MODEL",
                      modelLabel, false);
        drawAdjustRow(SET_ROW_Y + 1 * SET_ROW_GAP, "SWITCH AT",
                      String(modelSoftLimit), false);
        drawActionRow(SET_ROW_Y + 2 * SET_ROW_GAP, "FAILOVER",
                      String("429 -> NEXT"));
        drawActionRow(SET_ROW_Y + 3 * SET_ROW_GAP, "SPARE/MODEL",
                      String((int)GROQ_MODEL_DAILY_LIMIT -
                             (int)modelSoftLimit));
    } else if (page == 8) {
        drawAdjustRow(SET_ROW_Y + 0 * SET_ROW_GAP, "PROVIDER",
                      providerLabel, false);
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 1 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "PEAK SAVER",
                      deepseekPeakSaver ? "ON" : "OFF", false,
                      deepseekPeakSaver);
        drawActionRow(SET_ROW_Y + 2 * SET_ROW_GAP, "DS KEY",
                      String(deepseekKeySet ? "SET" : "NOT SET"));
        drawActionRow(SET_ROW_Y + 3 * SET_ROW_GAP, "DS MODEL",
                      String("FLASH 240T"));
    } else if (page == 9) {
        drawButtonBox(SET_ROW_X, SET_ROW_Y + 0 * SET_ROW_GAP, SET_ROW_W,
                      SET_ROW_H, "PIXELJOY",
                      pjEnabled ? "ON" : "OFF", false, pjEnabled);
        drawAdjustRow(SET_ROW_Y + 1 * SET_ROW_GAP, "PJ COLOR",
                      pjColorName, false);
        drawAdjustRow(SET_ROW_Y + 2 * SET_ROW_GAP, "PJ SPEED",
                      pjSpeedName, false);
        drawActionRow(SET_ROW_Y + 3 * SET_ROW_GAP, "PJ TEST", String(">"));
    } else {
        const char* labels[4] = {"MIX CHATBOT", "MIX WIKI", "MIX JOKES",
                                 "MIX QUOTES"};
        for (int i = 0; i < 4; i++) {
            bool on = (mixMask & (1u << i)) != 0;
            drawButtonBox(SET_ROW_X, SET_ROW_Y + i * SET_ROW_GAP, SET_ROW_W,
                          SET_ROW_H, labels[i], on ? "ON" : "OFF", false, on);
        }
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
    const int histLineH = 18;
    int x = marginX, y = 48;
    for (uint16_t i = 0; i < wrappedLen; i++) {
        char c = wrapped[i];
        if (c == '\n') {
            x = marginX;
            y += histLineH;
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

void displayReleaseCanvases() {
    displayStop();
    if (textCanvas) {
        delete textCanvas;
        textCanvas = nullptr;
    }
    canvasReady = false;
    if (m5Canvas) {
        delete m5Canvas;
        m5Canvas = nullptr;
    }
    m5CanvasReady = false;
    if (mainCanvas) {
        delete mainCanvas;
        mainCanvas = nullptr;
    }
    mainCanvasReady = false;
    vpCanvas = nullptr;
    vpCanvasReady = false;
}

void displayStop() {
    sceneStop();
    playbackDue = false;
    playbackDueSignaled = false;
    playbackReadyAt = 0;
    newHintActive = false;
    clearNewHintDot();
    hideCursor();
    typingActive = false;
    replayTyping = false;
    typingFinished = false;
    faceVisible = false;
    blinkingNow = false;
    mode2Done = false;
    textScrolling = false;
    canvasDirty = true;
    contentActive = false;
    m1FadeActive = false;
    m1Fx = 0;
    activeEvent = EV_NONE;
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
    if (ev == EV_GLITCH && !optEffects) ev = EV_LOOK_VIEWER;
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
    if (!vpCanvasReady || !vpCanvas) return;
    uint8_t* fb = vpCanvas->getFramebuffer();
    memset(fb, 0, (size_t)vpH * ((vpW + 7) / 8));
    vpCanvas->setTextSize(2);
    vpCanvas->setTextColor(0xFFFF);
    for (uint8_t ln = 0; ln < lineCount; ln++) {
        int y = vpPad + (int)ln * lineH - scrollOffset;
        if (y + charH <= 0 || y >= vpH) continue;
        for (uint8_t k = 0; k < lineLen[ln]; k++) {
            uint16_t wi = (uint16_t)lineStart[ln] + k;
            if (wi >= visChars) break;
            char c = wrapped[wi];
            if (c == '\n' || c == '\r') continue;
            vpCanvas->setCursor(marginX + (int)k * charW, y);
            char b[2] = {c, '\0'};
            vpCanvas->print(b);
        }
    }
}

static void blitMode2Text(uint16_t visChars) {
    if (!vpCanvasReady || !vpCanvas) return;
    drawMode2TextToCanvas(visChars);
    gfx->blitMono(vpX, vpY, vpCanvas->getFramebuffer(), vpW, vpH,
                  thoughtColor, bgColor);
}

static void drawWindowFrame() {
    uint16_t bc = thoughtColor ? thoughtColor : HDR_ACTIVE;
    gfx->fillRoundRect(WIN_X, WIN_Y, WIN_W, WIN_H, 10, bgColor);
    gfx->drawRoundRect(WIN_X, WIN_Y, WIN_W, WIN_H, 10, bc);
    gfx->drawRoundRect(WIN_X + 1, WIN_Y + 1, WIN_W - 2, WIN_H - 2, 9, bc);
}

static int computeMaxScroll() {
    int contentH = (int)lineCount * lineH;
    int visible = vpH - 2 * vpPad;
    int ms = contentH - visible;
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
    int target = vpPad + ln * lineH + charH - (vpH - vpPad);
    if (target < 0) target = 0;
    if (target > maxScroll) target = maxScroll;
    return target;
}

static bool mode2CursorPos(uint16_t pos, int& x, int& y) {
    if (lineCount == 0) {
        x = vpX + marginX;
        y = vpY + vpPad;
        return true;
    }
    int ln = lineForIndex(pos);
    int col = (int)pos - (int)lineStart[ln];
    if (col < 0) col = 0;
    if (col > lineLen[ln]) col = lineLen[ln];
    x = vpX + marginX + col * charW;
    y = vpY + vpPad + ln * lineH - scrollOffset;
    return (x <= SCREEN_W - charW && y >= vpY && y + charH <= vpY + vpH);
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

static uint32_t mode2HoldMs() {
    int ms = 3500 + (int)wrappedLen * 25;
    if (ms > 9000) ms = 9000;
    return (uint32_t)ms;
}

static void updateMode2(uint32_t now) {
    bool revealing = typingActive || replayTyping;
    if (revealing) {
        if (typingActive && now < thinkUntil) {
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
        textScrolling = (scrollOffset != target);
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
            replayTyping = false;
            typingFinished = true;
            finishedAt = now;
            mode2Done = true;
            mode2PauseUntil = now + (optTypewriter ? mode2HoldMs() : 0UL);
            scrollReturning = false;
            scrollAtBottom = false;
            scrollAccum = 0;
            lastScrollUpdate = now;
            scrollHoldUntil = now + 600;
            textScrolling = false;
            hideCursor();
            if (!optTypewriter) {
                // Typewriter off: keep short text static; if it overflows, show
                // the top then slowly scroll once per pass (no reverse scroll).
                scrollOffset = 0;
                canvasDirty = true;
            }
        }
        return;
    }

    if (!mode2Done) return;

    bool needBlit = false;
    if (optTypewriter) {
        if (playbackOneShot) {
            if (now >= mode2PauseUntil) signalPlaybackDue();
            return;
        }
        if (wrappedLen > 0 && now >= mode2PauseUntil) {
            // Replay: clear the viewport and retype the same message from the top.
            replayTyping = true;
            typingActive = false;
            typingFinished = false;
            activeEvent = EV_NONE;
            lastGlitchFrame = 0;
            idx = 0;
            scrollOffset = 0;
            scrollAccum = 0;
            textScrolling = false;
            nextRevealAt = now;
            canvasDirty = false;
            hideCursor();
            blitMode2Text(0);
            drawMode2Cursor(0);
            return;
        }
    } else {
        // Typewriter off: static for short thoughts; smooth one-way scroll for
        // messages taller than the 5-line viewport, with a clean jump to top.
        if (maxScroll > 0 && now >= mode2PauseUntil) {
            if (scrollAtBottom) {
                textScrolling = false;
                if (now >= scrollHoldUntil) {
                    if (playbackOneShot) {
                        signalPlaybackDue();
                    } else {
                        scrollOffset = 0;
                        scrollAtBottom = false;
                        scrollAccum = 0;
                        lastScrollUpdate = now;
                        scrollHoldUntil = now + 700;
                        needBlit = true;
                    }
                }
            } else if (now < scrollHoldUntil) {
                lastScrollUpdate = now;
                scrollAccum = 0;
                textScrolling = false;
            } else {
                textScrolling = true;
                uint32_t dt = now - lastScrollUpdate;
                lastScrollUpdate = now;
                if (dt > 250) dt = 250;
                scrollAccum += (float)dt * m2ScrollPxPerSec() / 1000.0f;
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
            if (playbackOneShot && now >= mode2PauseUntil) signalPlaybackDue();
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

// ---- mode 1 rendering / transitions / subtle effects -----------------------
static uint16_t blend565(uint16_t a, uint16_t b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
    int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
    int r = ar + (int)((br - ar) * t);
    int g = ag + (int)((bg - ag) * t);
    int bl = ab + (int)((bb - ab) * t);
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

static uint16_t brighten565(uint16_t c, float t) {
    return blend565(c, 0xFFFF, t);
}

static void drawMode1TextToCanvas(uint16_t visChars, int yOffset) {
    if (!mainCanvasReady || !mainCanvas) return;
    int contentH = SCREEN_H - HEADER_H;
    uint8_t* fb = mainCanvas->getFramebuffer();
    memset(fb, 0, (size_t)contentH * ((SCREEN_W + 7) / 8));
    mainCanvas->setTextSize(fontSize);
    mainCanvas->setTextColor(0xFFFF);
    int baseY = (textTop - HEADER_H) + yOffset - m1ScrollOffset;
    for (uint8_t ln = 0; ln < lineCount; ln++) {
        int y = baseY + (int)ln * lineH;
        if (y + charH <= 0 || y >= contentH) continue;
        for (uint8_t k = 0; k < lineLen[ln]; k++) {
            uint16_t wi = (uint16_t)lineStart[ln] + k;
            if (wi >= visChars) break;
            char c = wrapped[wi];
            if (c == '\n' || c == '\r') continue;
            mainCanvas->setCursor(marginX + (int)k * charW, y);
            char b[2] = {c, '\0'};
            mainCanvas->print(b);
        }
    }
}

static void blitMode1Text(uint16_t visChars, uint16_t color, int yOffset) {
    if (!mainCanvasReady || !mainCanvas) return;
    drawMode1TextToCanvas(visChars, yOffset);
    gfx->blitMono(0, HEADER_H, mainCanvas->getFramebuffer(), SCREEN_W,
                  SCREEN_H - HEADER_H, color, bgColor);
}

static void m1Redraw(uint16_t color, int yOffset) {
    bool wasCursor = cursorShown;
    hideCursor();
    blitMode1Text(idx, color, yOffset);
    if (wasCursor) {
        cursorShown = false;
        showCursor();
    }
}

static int m1ComputeMaxScroll() {
    if (lineCount <= 1) return 0;
    int lastTop = 8 + (int)(lineCount - 1) * lineH;
    int ms = lastTop + charH - ((SCREEN_H - HEADER_H) - 8);
    return ms > 0 ? ms : 0;
}

static int m1TargetScrollForLine(int ln) {
    int lastTop = 8 + ln * lineH;
    int target = lastTop + charH - ((SCREEN_H - HEADER_H) - 8);
    if (target < 0) target = 0;
    if (target > m1MaxScroll) target = m1MaxScroll;
    return target;
}

static bool m1CursorPos(uint16_t pos, int& x, int& y) {
    if (lineCount == 0) {
        x = marginX;
        y = HEADER_H + 8;
        return true;
    }
    int ln = lineForIndex(pos);
    int col = (int)pos - (int)lineStart[ln];
    if (col < 0) col = 0;
    if (col > lineLen[ln]) col = lineLen[ln];
    x = marginX + col * charW;
    y = HEADER_H + 8 + ln * lineH - m1ScrollOffset;
    return (x <= SCREEN_W - charW && y >= HEADER_H &&
            y + charH <= SCREEN_H);
}

static void drawM1Cursor(uint16_t pos) {
    int x, y;
    if (!m1CursorPos(pos, x, y)) {
        hideCursor();
        return;
    }
    hideCursor();
    cursorX = x;
    cursorY = y;
    showCursor();
}

static void m1StartHighlight(uint32_t now) {
    int cand[24];
    int n = 0;
    for (int ln = 0; ln < lineCount && ln < 24; ln++) {
        int y = HEADER_H + 8 + ln * lineH - m1ScrollOffset;
        if (y >= HEADER_H && y + charH <= SCREEN_H)
            cand[n++] = ln;
    }
    if (n > 0) m1FxLine = cand[esp_random() % n];
    else m1FxLine = 0;
    m1FxLastChunk = -1;
    (void)now;
}

// Readability-safe highlight: a short bright selection bar sweeps along one
// line, with the glyphs redrawn in the background color on top of it, then
// everything is restored. No opaque blocks over unhighlighted text.
static void m1DrawHighlightStep(uint32_t now) {
    int chunk = (int)((now - m1FxStart) / 350UL);
    if (chunk < 0) chunk = 0;
    if (chunk == m1FxLastChunk) return;
    m1FxLastChunk = chunk;
    m1Redraw(thoughtColor, 0);
    if (m1FxLine < 0 || m1FxLine >= lineCount) return;
    int col = chunk * 8;
    int len = lineLen[m1FxLine];
    if (col >= len) return;
    int segLen = len - col;
    if (segLen > 8) segLen = 8;
    int y = HEADER_H + 8 + m1FxLine * lineH - m1ScrollOffset;
    if (y < HEADER_H || y + charH > SCREEN_H) return;
    int x = marginX + col * charW;
    int w = segLen * charW;
    uint16_t bar = blend565(bgColor, thoughtColor, 0.72f);
    if (bar == bgColor) bar = HDR_ACTIVE;
    hideCursor();
    gfx->fillRect(x - 2, y - 1, w + 4, charH + 2, bar);
    gfx->setTextSize(2);
    gfx->setTextColor(bgColor);
    for (int k = 0; k < segLen; k++) {
        uint16_t wi = (uint16_t)lineStart[m1FxLine] + col + k;
        if (wi >= idx) break;
        char c = wrapped[wi];
        if (c == '\n' || c == '\r') continue;
        gfx->setCursor(x + k * charW, y);
        char b[2] = {c, '\0'};
        gfx->print(b);
    }
}

static void m1StartFade(uint32_t now) {
    m1FadeActive = true;
    m1FadeStart = now;
    m1FadeUntil = now + 360;
    m1LastRedrawAt = 0;
}

static bool m1FadeColor(uint32_t now, uint16_t& out, int& yOff) {
    if (!m1FadeActive) {
        out = thoughtColor;
        yOff = 0;
        return false;
    }
    if (now >= m1FadeUntil) {
        m1FadeActive = false;
        out = thoughtColor;
        yOff = 0;
        return false;
    }
    float p = (float)(now - m1FadeStart) / (float)(m1FadeUntil - m1FadeStart);
    if (p < 0.12f) p = 0.12f;  // never fully invisible
    if (p > 1) p = 1;
    out = blend565(bgColor, thoughtColor, p);
    yOff = (int)((1.0f - p) * 6.0f);
    return true;
}

static void runMode1Effects(uint32_t now) {
    if (!optEffects || m1FadeActive) return;
    if (m1Fx == 0 && now >= m1FxNextAt) {
        uint32_t r = esp_random() % 100;
        if (r < 45) m1Fx = 1;        // soft pulse
        else if (r < 75) m1Fx = 2;   // scanline sweep
        else m1Fx = 3;               // highlight sweep
        m1FxStart = now;
        if (m1Fx == 1) m1FxUntil = now + 1800;
        else if (m1Fx == 2) m1FxUntil = now + 1000;
        else {
            m1FxUntil = now + 1400;
            m1StartHighlight(now);
        }
        m1FxLastBlit = 0;
    }
    if (m1Fx == 0) return;
    if (now >= m1FxUntil) {
        m1Redraw(thoughtColor, 0);
        m1Fx = 0;
        m1FxNextAt = now + 18000 + (esp_random() % 25000);
        return;
    }
    if (m1Fx == 1 || m1Fx == 2) {
        if (m1FxLastBlit == 0 || now - m1FxLastBlit >= 55) {
            m1FxLastBlit = now;
            bool wasCursor = cursorShown;
            hideCursor();
            if (m1Fx == 1) {
                float p = (float)(now - m1FxStart) /
                          (float)(m1FxUntil - m1FxStart);
                float s = sinf(p * 3.14159f);
                blitMode1Text(idx, brighten565(thoughtColor, 0.10f * s), 0);
            } else {
                blitMode1Text(idx, thoughtColor, 0);
                float p = (float)(now - m1FxStart) /
                          (float)(m1FxUntil - m1FxStart);
                int y = HEADER_H + 8 +
                        (int)(p * (SCREEN_H - HEADER_H - 20));
                gfx->fillRect(0, y, SCREEN_W, 2,
                              blend565(bgColor, thoughtColor, 0.22f));
            }
            if (wasCursor) {
                cursorShown = false;
                showCursor();
            }
        }
    } else {
        m1DrawHighlightStep(now);
    }
}

static void updateMode1Overflow(uint32_t now) {
    bool revealing = typingActive || replayTyping;
    if (revealing) {
        if (typingActive && now < thinkUntil) {
            int x, y;
            if (m1CursorPos(0, x, y)) {
                cursorX = x;
                cursorY = y;
                bool phase = ((now / 400) % 2) == 0;
                if (phase) showCursor();
                else hideCursor();
            }
            return;
        }
        if (typingActive && !optTypewriter) {
            idx = wrappedLen;
            typingActive = false;
            replayTyping = false;
            typingFinished = false;
            finishedAt = 0;
            hideCursor();
            m1ScrollOffset = 0;
            m1ScrollAccum = 0;
            m1LastScrollUpdate = now;
            m1ScrollAtBottom = false;
            m1HoldUntil = now + 1200UL;
            m1ScrollHoldUntil = now + 1200UL;
            blitMode1Text(idx, thoughtColor, 0);
            return;
        }
        if (now >= nextRevealAt && idx < wrappedLen) {
            char c = wrapped[idx];
            idx++;
            nextRevealAt = now + (c == '\n' ? 80 : revealDelay(c));
            canvasDirty = true;
        }
        int ln = lineForIndex(idx);
        int target = m1TargetScrollForLine(ln);
        textScrolling = (m1ScrollOffset != target);
        if (m1ScrollOffset < target) {
            m1ScrollOffset++;
            canvasDirty = true;
        } else if (m1ScrollOffset > target) {
            m1ScrollOffset--;
            canvasDirty = true;
        }
        if (canvasDirty) {
            hideCursor();
            blitMode1Text(idx, thoughtColor, 0);
            canvasDirty = false;
            drawM1Cursor(idx);
        }
        if (idx >= wrappedLen) {
            typingActive = false;
            replayTyping = false;
            typingFinished = true;
            finishedAt = now;
            textScrolling = false;
            hideCursor();
            m1HoldUntil = now + (optTypewriter ? mode2HoldMs() : 0UL);
            if (optTypewriter) playbackReadyAt = m1HoldUntil;
            if (!optTypewriter) {
                m1ScrollOffset = 0;
                m1ScrollAccum = 0;
                m1LastScrollUpdate = now;
                m1ScrollAtBottom = false;
                m1ScrollHoldUntil = now + 1200UL;
                blitMode1Text(idx, thoughtColor, 0);
            }
        }
        return;
    }

    if (optTypewriter) {
        if (now >= m1HoldUntil) {
            if (playbackOneShot) {
                signalPlaybackDue();
                runMode1Effects(now);
                return;
            }
            replayTyping = true;
            typingActive = false;
            typingFinished = false;
            m1Fx = 0;
            activeEvent = EV_NONE;
            idx = 0;
            m1ScrollOffset = 0;
            canvasDirty = false;
            textScrolling = false;
            nextRevealAt = now;
            hideCursor();
            blitMode1Text(0, thoughtColor, 0);
            drawM1Cursor(0);
            return;
        }
        runMode1Effects(now);
        return;
    }

    // Typewriter off + overflow: smooth one-way scroll, clean jump to top.
    if (now < m1HoldUntil) {
        m1LastScrollUpdate = now;
        m1ScrollAccum = 0;
        textScrolling = false;
    } else if (m1ScrollAtBottom) {
        textScrolling = false;
        if (now >= m1ScrollHoldUntil) {
            if (playbackOneShot) {
                signalPlaybackDue();
            } else {
                m1ScrollOffset = 0;
                m1ScrollAtBottom = false;
                m1ScrollAccum = 0;
                m1LastScrollUpdate = now;
                m1ScrollHoldUntil = now + 700UL;
                blitMode1Text(idx, thoughtColor, 0);
            }
        }
    } else if (now < m1ScrollHoldUntil) {
        m1LastScrollUpdate = now;
        m1ScrollAccum = 0;
        textScrolling = false;
    } else {
        textScrolling = true;
        uint32_t dt = now - m1LastScrollUpdate;
        m1LastScrollUpdate = now;
        if (dt > 250) dt = 250;
        m1ScrollAccum += (float)dt * m2ScrollPxPerSec() / 1000.0f;
        int steps = (int)m1ScrollAccum;
        if (steps > 0) {
            m1ScrollAccum -= steps;
            m1ScrollOffset += steps;
            if (m1ScrollOffset >= m1MaxScroll) {
                m1ScrollOffset = m1MaxScroll;
                m1ScrollAtBottom = true;
                m1ScrollHoldUntil = now + 2500UL;
                textScrolling = false;
            }
            blitMode1Text(idx, thoughtColor, 0);
        }
    }
    runMode1Effects(now);
}

static void updateMode1(uint32_t now) {
    if (!contentActive) return;
    if (playbackOneShot && playbackReadyAt && !typingActive &&
        !replayTyping && (int32_t)(now - playbackReadyAt) >= 0) {
        signalPlaybackDue();
    }
    if (m1FadeActive && now - m1FadeStart > 1500UL) {
        m1FadeActive = false;
        m1Redraw(thoughtColor, 0);
    }
    if (m1Overflow) {
        updateMode1Overflow(now);
        return;
    }

    // initial thinking pause, cursor blinking at the start position
    if (typingActive && now < thinkUntil) {
        bool phase = ((now / 400) % 2) == 0;
        if (phase) showCursor();
        else hideCursor();
        blinkingNow = phase;
        return;
    }

    // typewriter disabled: reveal everything with a fade/slide-in
    if (typingActive && !optTypewriter) {
        idx = wrappedLen;
        typingActive = false;
        typingFinished = false;
        finishedAt = 0;
        hideCursor();
        m1StartFade(now);
    }

    if (typingActive) {
        bool charDue = (now >= nextRevealAt && idx < wrappedLen);
        char drawChar = 0;
        int drawX = 0, drawY = 0;
        if (charDue) {
            if (idx == 0) m1StartFade(now);
            drawChar = wrapped[idx];
            drawX = curX;
            drawY = curY;
            if (drawChar == '\n') {
                curX = marginX;
                curY += lineH;
            } else {
                curX += charW;
            }
            idx++;
            nextRevealAt = now + (drawChar == '\n' ? 80 : revealDelay(drawChar));
            cursorX = curX;
            cursorY = curY;
        }
        if (m1FadeActive) {
            if (now >= m1FadeUntil) {
                m1FadeActive = false;
                hideCursor();
                blitMode1Text(idx, thoughtColor, 0);
                cursorShown = false;
                if (typingActive && idx < wrappedLen) showCursor();
            } else if (charDue || m1LastRedrawAt == 0 ||
                       now - m1LastRedrawAt >= 45) {
                m1LastRedrawAt = now;
                uint16_t col;
                int yOff;
                m1FadeColor(now, col, yOff);
                hideCursor();
                blitMode1Text(idx, col, yOff);
                cursorShown = false;
                if (typingActive && idx < wrappedLen) showCursor();
            }
        } else if (charDue) {
            // Fast path: draw just the new character directly. Full-canvas
            // blits are reserved for transitions/effects, not every keystroke.
            hideCursor();
            if (drawChar != '\n') {
                gfx->setTextSize(2);
                gfx->setTextColor(thoughtColor);
                gfx->setCursor(drawX, drawY);
                char b[2] = {drawChar, '\0'};
                gfx->print(b);
            }
            cursorShown = false;
            if (typingActive && idx < wrappedLen) showCursor();
        }
        if (idx >= wrappedLen) {
            typingActive = false;
            typingFinished = true;
            finishedAt = now;
            playbackReadyAt = now + mode2HoldMs();
            cursorX = curX;
            cursorY = curY;
            if (!cursorShown) showCursor();
        }
        return;
    }

    // fade-in for static / instant text
    if (m1FadeActive) {
        if (now >= m1FadeUntil) {
            m1FadeActive = false;
            m1Redraw(thoughtColor, 0);
        } else if (m1LastRedrawAt == 0 || now - m1LastRedrawAt >= 45) {
            m1LastRedrawAt = now;
            uint16_t col;
            int yOff;
            m1FadeColor(now, col, yOff);
            m1Redraw(col, yOff);
        }
    }

    // occasional readability-safe effects (idle only)
    runMode1Effects(now);

    // finished cursor blink (5s)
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

// ---- notices (clock chime / NWS alert) -------------------------------------
static String clockNextText;

void displaySetNextThoughtText(const String& text) {
    clockNextText = text;
    sceneSetNextThoughtText(text);
}

static void drawNoticeWrapped(const String& text, int yStart, uint8_t size,
                              int maxChars, int maxLines, int lineHpx,
                              uint16_t color) {
    if (text.length() == 0) return;
    gfx->setTextSize(size);
    gfx->setTextColor(color);
    int charWpx = 6 * size;
    int len = text.length();
    int pos = 0, line = 0, y = yStart;
    while (pos < len && line < maxLines) {
        int take = len - pos;
        if (take > maxChars) take = maxChars;
        if (pos + take < len) {
            int sp = -1;
            for (int k = take - 1; k > 0; k--) {
                if (text.charAt(pos + k) == ' ') {
                    sp = k;
                    break;
                }
            }
            if (sp > 0) take = sp;
        }
        String seg = text.substring(pos, pos + take);
        seg.trim();
        if (seg.length() > 0) {
            int w = (int)seg.length() * charWpx;
            gfx->setCursor((SCREEN_W - w) / 2, y);
            gfx->print(seg);
        }
        pos += take;
        while (pos < len && text.charAt(pos) == ' ') pos++;
        y += lineHpx;
        line++;
    }
}

static void drawQuestionOption(int y, const char* letter, const String& opt) {
    gfx->fillRoundRect(Q_BTN_X, y, Q_BTN_W, Q_BTN_H, 6, BTN_BG);
    gfx->drawRoundRect(Q_BTN_X, y, Q_BTN_W, Q_BTN_H, 6, BTN_BORDER);
    String label = String(letter) + "  " + opt;
    uint8_t ts = label.length() <= 23 ? 2 : 1;
    gfx->setTextSize(ts);
    gfx->setTextColor(BTN_TEXT);
    int ty = y + (Q_BTN_H - 8 * ts) / 2;
    gfx->setCursor(Q_BTN_X + 10, ty);
    gfx->print(label);
    gfx->setTextSize(2);
}

void displayShowCheckIn(const String& question) {
    displayStop();
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);

    const uint16_t paper = RGB565(246, 238, 214);
    const uint16_t ink = RGB565(24, 26, 40);
    const uint16_t dim = RGB565(116, 102, 82);
    const uint16_t accent = RGB565(80, 220, 220);
    const uint16_t press = RGB565(232, 224, 200);
    const uint16_t shadow = RGB565(10, 10, 18);

    gfx->fillRoundRect(CHECKIN_CARD_X + 3, CHECKIN_CARD_Y + 3,
                       CHECKIN_CARD_W, CHECKIN_CARD_H, 10, shadow);
    gfx->fillRoundRect(CHECKIN_CARD_X, CHECKIN_CARD_Y, CHECKIN_CARD_W,
                       CHECKIN_CARD_H, 10, paper);
    gfx->drawRoundRect(CHECKIN_CARD_X, CHECKIN_CARD_Y, CHECKIN_CARD_W,
                       CHECKIN_CARD_H, 10, ink);
    gfx->drawRoundRect(CHECKIN_CARD_X + 2, CHECKIN_CARD_Y + 2,
                       CHECKIN_CARD_W - 4, CHECKIN_CARD_H - 4, 8,
                       RGB565(216, 206, 180));

    gfx->setTextSize(1);
    gfx->setTextColor(dim);
    int lw = 8 * 6;
    gfx->setCursor((SCREEN_W - lw) / 2, CHECKIN_CARD_Y + 12);
    gfx->print("CHECK-IN");
    gfx->fillRect((SCREEN_W - 36) / 2, CHECKIN_CARD_Y + 25, 36, 2,
                  accent);

    drawNoticeWrapped(question, CHECKIN_Q_Y, 2, 21, 3, 22, ink);

    gfx->setTextSize(1);
    gfx->setTextColor(dim);
    const char* hint = "Tap ANSWER to talk, or IGNORE.";
    int hw = (int)strlen(hint) * 6;
    gfx->setCursor((SCREEN_W - hw) / 2, CHECKIN_HINT_Y);
    gfx->print(hint);

    // ANSWER button (accent-filled)
    gfx->fillRoundRect(CHECKIN_ANSWER_X, CHECKIN_BTN_Y, CHECKIN_ANSWER_W,
                       CHECKIN_BTN_H, 7, ink);
    gfx->drawRoundRect(CHECKIN_ANSWER_X, CHECKIN_BTN_Y, CHECKIN_ANSWER_W,
                       CHECKIN_BTN_H, 7, accent);
    gfx->setTextSize(2);
    gfx->setTextColor(0xFFFF);
    const char* ans = "ANSWER";
    int aw = (int)strlen(ans) * 12;
    gfx->setCursor(CHECKIN_ANSWER_X + (CHECKIN_ANSWER_W - aw) / 2,
                   CHECKIN_BTN_Y + (CHECKIN_BTN_H - 16) / 2);
    gfx->print(ans);

    // IGNORE button (paper)
    gfx->fillRoundRect(CHECKIN_IGNORE_X, CHECKIN_BTN_Y, CHECKIN_IGNORE_W,
                       CHECKIN_BTN_H, 7, press);
    gfx->drawRoundRect(CHECKIN_IGNORE_X, CHECKIN_BTN_Y, CHECKIN_IGNORE_W,
                       CHECKIN_BTN_H, 7, ink);
    gfx->setTextColor(ink);
    const char* ign = "IGNORE";
    int iw = (int)strlen(ign) * 12;
    gfx->setCursor(CHECKIN_IGNORE_X + (CHECKIN_IGNORE_W - iw) / 2,
                   CHECKIN_BTN_Y + (CHECKIN_BTN_H - 16) / 2);
    gfx->print(ign);
    gfx->setTextSize(2);
}

static void drawTriviaButton(int x, int y, int w, int h, const char* label) {
    gfx->fillRoundRect(x, y, w, h, 7, BTN_BG);
    gfx->drawRoundRect(x, y, w, h, 7, HDR_ACTIVE);
    gfx->setTextSize(2);
    gfx->setTextColor(BTN_TEXT);
    int tw = (int)strlen(label) * 12;
    gfx->setCursor(x + (w - tw) / 2, y + (h - 16) / 2);
    gfx->print(label);
}

static void drawTriviaCenteredWrapped(const String& text, int x, int y,
                                      int w, int h, int maxChars,
                                      int maxLines, int lineH,
                                      uint8_t size, uint16_t color) {
    String lines[4];
    int n = 0, pos = 0, len = text.length();
    while (pos < len && n < maxLines && n < 4) {
        while (pos < len && text.charAt(pos) == ' ') pos++;
        if (pos >= len) break;
        int take = len - pos;
        if (take > maxChars) take = maxChars;
        if (pos + take < len) {
            int sp = -1;
            for (int k = take - 1; k > 0; k--) {
                if (text.charAt(pos + k) == ' ') {
                    sp = k;
                    break;
                }
            }
            if (sp > 0) take = sp;
        }
        String seg = text.substring(pos, pos + take);
        seg.trim();
        if (seg.length()) lines[n++] = seg;
        pos += take;
    }
    int glyphH = 8 * size;
    int charW = 6 * size;
    int top = y + (h - n * lineH) / 2;
    gfx->setTextSize(size);
    gfx->setTextColor(color);
    for (int i = 0; i < n; i++) {
        int tw = lines[i].length() * charW;
        gfx->setCursor(x + (w - tw) / 2,
                       top + i * lineH + (lineH - glyphH) / 2);
        gfx->print(lines[i]);
    }
}

static void drawTriviaLeftWrapped(const String& text, int x, int y, int maxChars,
                                  int maxLines, int lineH, uint16_t color) {
    int pos = 0, len = text.length();
    gfx->setTextSize(1);
    gfx->setTextColor(color);
    for (int line = 0; line < maxLines && pos < len; line++) {
        while (pos < len && text.charAt(pos) == ' ') pos++;
        if (pos >= len) break;
        int take = len - pos;
        if (take > maxChars) take = maxChars;
        if (pos + take < len) {
            int sp = -1;
            for (int k = take - 1; k > 0; k--) {
                if (text.charAt(pos + k) == ' ') {
                    sp = k;
                    break;
                }
            }
            if (sp > 0) take = sp;
        }
        String seg = text.substring(pos, pos + take);
        seg.trim();
        gfx->setCursor(x, y + line * lineH);
        gfx->print(seg);
        pos += take;
    }
}

void displayDrawTrivia(const TriviaState& t, const String& status,
                       bool waiting) {
    displayStop();
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);

    gfx->setTextSize(1);
    gfx->setTextColor(HDR_ACTIVE);
    gfx->setCursor(10, 33);
    gfx->print("TRIVIA");
    char sbuf[48];
    snprintf(sbuf, sizeof(sbuf), "SCORE %u/%u  STREAK %u",
             (unsigned)t.correct, (unsigned)t.asked, (unsigned)t.streak);
    int sw = (int)strlen(sbuf) * 6;
    gfx->setTextColor(HDR_ICON);
    gfx->setCursor(310 - sw, 33);
    gfx->print(sbuf);

    if (waiting) {
        gfx->fillRoundRect(TRIVIA_CARD_X, TRIVIA_CARD_Y, TRIVIA_CARD_W,
                           TRIVIA_CARD_H, 8, RGB565(16, 22, 28));
        gfx->drawRoundRect(TRIVIA_CARD_X, TRIVIA_CARD_Y, TRIVIA_CARD_W,
                           TRIVIA_CARD_H, 8, BTN_BORDER);
        gfx->setTextSize(2);
        gfx->setTextColor(HDR_ACTIVE);
        const char* msg = "Thinking...";
        int mw = (int)strlen(msg) * 12;
        gfx->setCursor((SCREEN_W - mw) / 2, 72);
        gfx->print(msg);
        gfx->setTextSize(1);
        gfx->setTextColor(BTN_BORDER);
        const char* sub = "Groq is writing one question";
        int s2w = (int)strlen(sub) * 6;
        gfx->setCursor((SCREEN_W - s2w) / 2, 98);
        gfx->print(sub);
        gfx->setTextSize(2);
        return;
    }

    if (!t.haveQuestion) {
        gfx->setTextSize(2);
        gfx->setTextColor(HDR_ACTIVE);
        const char* title = "NEW GAME";
        int tw = (int)strlen(title) * 12;
        gfx->setCursor((SCREEN_W - tw) / 2, 50);
        gfx->print("NEW GAME");
        gfx->setTextSize(1);
        gfx->setTextColor(HDR_ICON);
        const char* sub = "CHOOSE A CATEGORY";
        int sw2 = (int)strlen(sub) * 6;
        gfx->setCursor((SCREEN_W - sw2) / 2, 74);
        gfx->print(sub);
        drawTriviaButton(TRIVIA_CAT_X0, TRIVIA_CAT_Y0, TRIVIA_CAT_W,
                         TRIVIA_CAT_H, "SCIENCE");
        drawTriviaButton(TRIVIA_CAT_X1, TRIVIA_CAT_Y0, TRIVIA_CAT_W,
                         TRIVIA_CAT_H, "HISTORY");
        drawTriviaButton(TRIVIA_CAT_X0, TRIVIA_CAT_Y1, TRIVIA_CAT_W,
                         TRIVIA_CAT_H, "GEOGRAPHY");
        drawTriviaButton(TRIVIA_CAT_X1, TRIVIA_CAT_Y1, TRIVIA_CAT_W,
                         TRIVIA_CAT_H, "MATH");
        drawTriviaButton(TRIVIA_CAT_WORDS_X, TRIVIA_CAT_Y2, TRIVIA_CAT_W,
                         TRIVIA_CAT_H, "WORDS");
        if (status.length()) {
            drawTriviaCenteredWrapped(status, 14, 200, 292, 32, 46, 2, 10, 1,
                                      RGB565(255, 150, 120));
        }
        gfx->setTextSize(2);
        return;
    }

    gfx->setTextSize(1);
    gfx->setTextColor(HDR_ACTIVE);
    gfx->setCursor(10, 43);
    gfx->print("CATEGORY: ");
    gfx->print(triviaCategoryName(t.category));

    gfx->fillRoundRect(TRIVIA_CARD_X, TRIVIA_CARD_Y, TRIVIA_CARD_W,
                       TRIVIA_CARD_H, 8, RGB565(16, 22, 28));
    gfx->drawRoundRect(TRIVIA_CARD_X, TRIVIA_CARD_Y, TRIVIA_CARD_W,
                       TRIVIA_CARD_H, 8, BTN_BORDER);
    drawTriviaCenteredWrapped(String(t.question), TRIVIA_CARD_X, TRIVIA_CARD_Y,
                              TRIVIA_CARD_W, TRIVIA_CARD_H, 23, 3, 18, 2,
                              BTN_TEXT);

    if (!t.answered) {
        for (int i = 0; i < 4; i++) {
            int x = (i & 1) ? TRIVIA_OPT_X1 : TRIVIA_OPT_X0;
            int y = (i < 2) ? TRIVIA_OPT_Y0 : TRIVIA_OPT_Y1;
            gfx->fillRoundRect(x, y, TRIVIA_OPT_W, TRIVIA_OPT_H, 6, BTN_BG);
            gfx->drawRoundRect(x, y, TRIVIA_OPT_W, TRIVIA_OPT_H, 6, BTN_BORDER);
            String label = String((char)('A' + i)) + ") " + t.opts[i];
            uint8_t ts = label.length() <= 11 ? 2 : 1;
            int maxc = (TRIVIA_OPT_W - 12) / (6 * ts);
            if ((int)label.length() > maxc) label = label.substring(0, maxc);
            int tw = label.length() * 6 * ts;
            int th = 8 * ts;
            gfx->setTextSize(ts);
            gfx->setTextColor(BTN_TEXT);
            gfx->setCursor(x + (TRIVIA_OPT_W - tw) / 2,
                           y + (TRIVIA_OPT_H - th) / 2);
            gfx->print(label);
        }
        drawTriviaButton(TRIVIA_GAME_X, TRIVIA_GAME_Y, TRIVIA_GAME_W,
                         TRIVIA_GAME_H, "NEW GAME");
        gfx->setTextSize(2);
        return;
    }

    bool right = (t.selected == t.answer);
    gfx->setTextSize(2);
    String res;
    if (right) {
        res = "CORRECT!";
        gfx->setTextColor(RGB565(90, 230, 140));
    } else {
        res = "WRONG - ANSWER ";
        res += (char)('A' + t.answer);
        gfx->setTextColor(RGB565(255, 110, 90));
    }
    int rw = res.length() * 12;
    gfx->setCursor((SCREEN_W - rw) / 2, 122);
    gfx->print(res);
    if (status.length()) {
        drawTriviaCenteredWrapped(status, 14, 140, 292, 36, 46, 2, 10, 1,
                                  RGB565(255, 150, 120));
    } else if (t.why[0]) {
        drawTriviaLeftWrapped(String(t.why), 14, 142, 48, 3, 10, HDR_ICON);
    }
    drawTriviaButton(TRIVIA_NEXT_X, TRIVIA_NEXT_Y, TRIVIA_NEXT_W,
                     TRIVIA_NEXT_H, "NEXT QUESTION");
    drawTriviaButton(TRIVIA_RESET_X, TRIVIA_RESET_Y, TRIVIA_RESET_W,
                     TRIVIA_RESET_H, "NEW GAME");
    gfx->setTextSize(2);
}

void displayShowQuestion(const String& question, const String& optA,
                         const String& optB) {
    displayStop();
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);
    const char* lab = "QUESTION OF THE DAY";
    gfx->setTextSize(1);
    gfx->setTextColor(HDR_ACTIVE);
    int lw = (int)strlen(lab) * 6;
    gfx->setCursor((SCREEN_W - lw) / 2, 32);
    gfx->print(lab);
    drawNoticeWrapped(question, 46, 2, 24, 4, 20,
                      textColorForMood("calm"));
    drawQuestionOption(Q_A_Y, "A", optA);
    drawQuestionOption(Q_B_Y, "B", optB);
    gfx->fillRoundRect(Q_LATER_X, Q_LATER_Y, Q_LATER_W, Q_LATER_H, 5, BTN_BG);
    gfx->drawRoundRect(Q_LATER_X, Q_LATER_Y, Q_LATER_W, Q_LATER_H, 5,
                       BTN_BORDER);
    const char* later = "LATER";
    gfx->setTextSize(1);
    gfx->setTextColor(HDR_ICON);
    int lw2 = (int)strlen(later) * 6;
    gfx->setCursor(Q_LATER_X + (Q_LATER_W - lw2) / 2, Q_LATER_Y + 8);
    gfx->print(later);
    gfx->setTextSize(2);
}

// ---- chat UI ---------------------------------------------------------------
static void chatKeyRect(int row, int col, int& x, int& y, int& w, int& h) {
    h = CHAT_KEY_H;
    y = CHAT_KB_Y + row * (CHAT_KEY_H + CHAT_ROW_GAP);
    if (row == 0) {
        w = 29;
        x = 6 + col * 31;
    } else if (row == 1 || row == 2) {
        w = 32;
        x = 8 + col * 34;
    } else {
        static const int xs[5] = {4, 52, 88, 234, 270};
        static const int ws[5] = {46, 34, 144, 34, 46};
        x = xs[col];
        w = ws[col];
    }
}

static int chatRowCols(int row) {
    if (row == 0) return 10;
    if (row == 3) return 5;
    return 9;
}

static String chatKeyToken(int row, int col, bool shift, bool sym) {
    if (row == 0) {
        const char* src = sym ? "1234567890" : "QWERTYUIOP";
        char c = src[col];
        if (!sym && !shift && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return String(c);
    }
    if (row == 1) {
        const char* src = sym ? "-_+=/:;()" : "ASDFGHJKL";
        char c = src[col];
        if (!sym && !shift && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return String(c);
    }
    if (row == 2) {
        if (col == 0) return "SHIFT";
        if (col == 8) return "DEL";
        const char* src = sym ? "!?@#$%&" : "ZXCVBNM";
        char c = src[col - 1];
        if (!sym && !shift && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return String(c);
    }
    switch (col) {
        case 0: return "SYM";
        case 1: return ",";
        case 2: return "SPACE";
        case 3: return ".";
        default: return "SEND";
    }
}

String displayChatKeyAt(int x, int y, bool shift, bool sym) {
    for (int row = 0; row < 4; row++) {
        int cols = chatRowCols(row);
        for (int col = 0; col < cols; col++) {
            int kx, ky, kw, kh;
            chatKeyRect(row, col, kx, ky, kw, kh);
            if (x >= kx && x < kx + kw && y >= ky && y < ky + kh)
                return chatKeyToken(row, col, shift, sym);
        }
    }
    return "";
}

static void drawChatWrapped(const String& text, int x, int y, int maxChars,
                            int maxLines, int lineHpx, uint16_t color) {
    if (text.length() == 0) return;
    gfx->setTextSize(1);
    gfx->setTextColor(color);
    int len = text.length();
    int pos = 0, line = 0, curY = y;
    while (pos < len && line < maxLines) {
        int take = len - pos;
        if (take > maxChars) take = maxChars;
        if (pos + take < len) {
            int sp = -1;
            for (int k = take - 1; k > 0; k--) {
                if (text.charAt(pos + k) == ' ') {
                    sp = k;
                    break;
                }
            }
            if (sp > 0) take = sp;
        }
        String seg = text.substring(pos, pos + take);
        seg.trim();
        if (seg.length() > 0) {
            gfx->setCursor(x, curY);
            gfx->print(seg);
        }
        pos += take;
        while (pos < len && text.charAt(pos) == ' ') pos++;
        curY += lineHpx;
        line++;
    }
}

static void drawChatKey(int row, int col, bool shift, bool sym) {
    int x, y, w, h;
    chatKeyRect(row, col, x, y, w, h);
    String tok = chatKeyToken(row, col, shift, sym);
    String lab;
    if (tok == "SHIFT") lab = "SHIFT";
    else if (tok == "SYM") lab = sym ? "abc" : "#+=";
    else if (tok == "DEL") lab = "DEL";
    else if (tok == "SPACE") lab = "SPACE";
    else if (tok == "SEND") lab = "SEND";
    else {
        lab = tok;
        if (!sym && lab.length() == 1 && lab[0] >= 'a' && lab[0] <= 'z')
            lab.setCharAt(0, (char)(lab[0] - 'a' + 'A'));
    }
    bool active = (tok == "SHIFT" && shift) || (tok == "SYM" && sym) ||
                  (tok == "SEND");
    gfx->fillRoundRect(x, y, w, h, 4, BTN_BG);
    gfx->drawRoundRect(x, y, w, h, 4, active ? HDR_ACTIVE : BTN_BORDER);
    uint8_t ts = lab.length() <= 1 ? 2 : 1;
    int tw = (int)lab.length() * 6 * ts;
    int th = 8 * ts;
    gfx->setTextSize(ts);
    gfx->setTextColor(tok == "SEND" ? HDR_ACTIVE : BTN_TEXT);
    gfx->setCursor(x + (w - tw) / 2, y + (h - th) / 2);
    gfx->print(lab);
    gfx->setTextSize(2);
}

void displayDrawChat(const String& input, const String& reply,
                     const String& status, bool waiting, bool shift, bool sym) {
    displayStop();
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);
    gfx->setTextSize(1);
    gfx->setTextColor(HDR_ACTIVE);
    gfx->setCursor(8, 30);
    gfx->print("CHAT");

    String show;
    uint16_t col;
    if (waiting) {
        show = "thinking...";
        col = HDR_ACTIVE;
    } else if (status.length()) {
        show = status;
        col = RGB565(255, 200, 90);
    } else if (reply.length()) {
        show = reply;
        col = HDR_ICON;
    } else {
        show = "Type a message below.";
        col = BTN_BORDER;
    }
    drawChatWrapped(show, 8, 40, 50, 4, 10, col);

    gfx->fillRoundRect(CHAT_INPUT_X, CHAT_INPUT_Y, CHAT_INPUT_W, CHAT_INPUT_H, 5,
                       RGB565(16, 22, 28));
    gfx->drawRoundRect(CHAT_INPUT_X, CHAT_INPUT_Y, CHAT_INPUT_W, CHAT_INPUT_H, 5,
                       BTN_BORDER);
    String tail = input;
    const int maxShow = 22;
    if ((int)tail.length() > maxShow)
        tail = tail.substring(tail.length() - maxShow);
    gfx->setTextSize(2);
    gfx->setTextColor(0xFFFF);
    gfx->setCursor(CHAT_INPUT_X + 8, CHAT_INPUT_Y + 6);
    gfx->print("> ");
    gfx->print(tail);
    int tw = ((int)tail.length() + 2) * 12;
    if (tw < CHAT_INPUT_W - 24) {
        gfx->fillRect(CHAT_INPUT_X + 8 + tw + 1, CHAT_INPUT_Y + 6, 2, 16,
                      HDR_ACTIVE);
    }

    for (int row = 0; row < 4; row++) {
        int cols = chatRowCols(row);
        for (int col = 0; col < cols; col++)
            drawChatKey(row, col, shift, sym);
    }
    gfx->setTextSize(2);
}

void displayShowNotice(const String& headline, const String& body,
                       const String& sub1, const String& sub2,
                       const String& sub3, uint16_t accent, bool alerting) {
    displayStop();
    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);

    uint8_t hs = 4;
    int hw = (int)headline.length() * 24;
    if (hw > SCREEN_W - 16) {
        hs = 3;
        hw = (int)headline.length() * 18;
    }
    if (hw > SCREEN_W - 16) {
        hs = 2;
        hw = (int)headline.length() * 12;
    }
    gfx->setTextSize(hs);
    gfx->setTextColor(accent);
    gfx->setCursor((SCREEN_W - hw) / 2, 36);
    gfx->print(headline);

    uint16_t bodyColor = alerting ? accent : textColorForMood("calm");
    drawNoticeWrapped(body, 80, 2, 24, 4, 22, bodyColor);

    gfx->setTextSize(1);
    gfx->setTextColor(HDR_ICON);
    if (sub1.length()) {
        gfx->setCursor(10, 174);
        gfx->print(sub1.length() > 50 ? sub1.substring(0, 50) : sub1);
    }
    if (sub2.length()) {
        gfx->setCursor(10, 188);
        gfx->print(sub2.length() > 50 ? sub2.substring(0, 50) : sub2);
    }
    if (sub3.length()) {
        gfx->setCursor(10, 202);
        gfx->print(sub3.length() > 50 ? sub3.substring(0, 50) : sub3);
    }
    gfx->setTextSize(2);
}

// ---- mode 4 NWS forecast panel ---------------------------------------------
static bool wxValid = false;
static String wxHeadline, wxDetail, wxWind, wxNext, wxIconKind, wxAlert;
static bool wxHasAlert = false;

static void drawCloudShape(int cx, int cy, uint16_t c) {
    gfx->fillCircle(cx - 8, cy + 2, 8, c);
    gfx->fillCircle(cx + 1, cy - 4, 10, c);
    gfx->fillCircle(cx + 11, cy + 2, 8, c);
    gfx->fillRoundRect(cx - 15, cy + 1, 32, 10, 5, c);
}

static void drawSunIcon(int cx, int cy) {
    uint16_t c = RGB565(255, 205, 80);
    gfx->fillCircle(cx, cy, 8, c);
    for (int i = 0; i < 8; i++) {
        float a = (float)i * 3.14159265f / 4.0f;
        int x0 = cx + (int)(cosf(a) * 11.0f);
        int y0 = cy + (int)(sinf(a) * 11.0f);
        int x1 = cx + (int)(cosf(a) * 15.0f);
        int y1 = cy + (int)(sinf(a) * 15.0f);
        gfx->drawLine(x0, y0, x1, y1, c);
        gfx->drawLine(x0 + 1, y0, x1 + 1, y1, c);
    }
}

static void drawMoonIcon(int cx, int cy) {
    uint16_t c = RGB565(175, 200, 255);
    gfx->fillCircle(cx, cy, 10, c);
    gfx->fillCircle(cx + 5, cy - 4, 9, bgColor);
    gfx->fillCircle(cx - 10, cy - 7, 1, c);
}

static void drawWeatherIcon(const String& kind, int x, int y) {
    int cx = x + 22, cy = y + 20;
    if (kind == "sun") {
        drawSunIcon(cx, cy);
    } else if (kind == "moon") {
        drawMoonIcon(cx, cy);
    } else if (kind == "partly") {
        drawSunIcon(cx - 6, cy - 6);
        drawCloudShape(cx + 4, cy + 5, RGB565(185, 200, 215));
    } else if (kind == "cloud") {
        drawCloudShape(cx, cy, RGB565(185, 200, 215));
    } else if (kind == "rain") {
        drawCloudShape(cx, cy - 5, RGB565(160, 178, 196));
        uint16_t rc = RGB565(90, 170, 255);
        for (int i = -1; i <= 1; i++)
            gfx->fillRect(cx + i * 9 - 1, cy + 10, 2, 7, rc);
    } else if (kind == "snow") {
        drawCloudShape(cx, cy - 5, RGB565(200, 212, 224));
        for (int i = -1; i <= 1; i++)
            gfx->fillCircle(cx + i * 10, cy + 12 + (i == 0 ? 3 : 0), 2, 0xFFFF);
    } else if (kind == "storm") {
        drawCloudShape(cx, cy - 5, RGB565(110, 125, 145));
        uint16_t bc = RGB565(255, 230, 90);
        gfx->fillTriangle(cx - 1, cy + 7, cx + 5, cy + 7, cx - 3, cy + 17, bc);
        gfx->fillTriangle(cx - 3, cy + 15, cx + 3, cy + 13, cx - 1, cy + 24, bc);
    } else if (kind == "fog") {
        drawCloudShape(cx, cy - 6, RGB565(170, 184, 198));
        uint16_t fc = RGB565(170, 184, 198);
        gfx->fillRect(cx - 16, cy + 8, 32, 2, fc);
        gfx->fillRect(cx - 12, cy + 14, 26, 2, fc);
    } else if (kind == "wind") {
        uint16_t wc = RGB565(170, 200, 220);
        gfx->fillRect(cx - 16, cy - 8, 26, 2, wc);
        gfx->fillRect(cx - 10, cy - 1, 30, 2, wc);
        gfx->fillRect(cx - 16, cy + 6, 22, 2, wc);
        gfx->fillCircle(cx + 10, cy - 8, 3, wc);
        gfx->fillCircle(cx + 20, cy + 6, 3, wc);
    } else {
        drawSunIcon(cx - 4, cy - 4);
        drawCloudShape(cx + 4, cy + 5, RGB565(185, 200, 215));
    }
}

static void drawSmallWrapped(const String& text, int x, int y, int maxChars,
                             int maxLines, uint16_t color) {
    if (text.length() == 0) return;
    gfx->setTextSize(1);
    gfx->setTextColor(color);
    int len = text.length();
    int pos = 0, line = 0, curY = y;
    while (pos < len && line < maxLines) {
        int take = len - pos;
        if (take > maxChars) take = maxChars;
        if (pos + take < len) {
            int sp = -1;
            for (int k = take - 1; k > 0; k--) {
                if (text.charAt(pos + k) == ' ') {
                    sp = k;
                    break;
                }
            }
            if (sp > 0) take = sp;
        }
        String seg = text.substring(pos, pos + take);
        seg.trim();
        if (seg.length() > 0) {
            gfx->setCursor(x, curY);
            gfx->print(seg);
        }
        pos += take;
        while (pos < len && text.charAt(pos) == ' ') pos++;
        curY += 10;
        line++;
    }
}

// ---- dedicated canned sleep screen ----------------------------------------
static const int SLEEP_CANNED_LAYOUT = 100;

static String sleepCannedText;
static String sleepCannedMood;
static String sleepCannedLines[8];
static int sleepCannedLineCount = 0;
static int sleepCannedTotalChars = 0;
static uint16_t sleepCannedReveal = 0;
static int sleepCannedScrollOffset = 0;
static uint8_t sleepCannedPhase = 0;  // 0 typing, 1 hold, 2 scroll up, 3 hold top
static uint32_t sleepCannedThinkUntil = 0;
static uint32_t sleepCannedNextChar = 0;
static uint32_t sleepCannedHoldUntil = 0;
static uint32_t sleepCannedScrollNext = 0;
static String sleepCannedLastClockKey;
static bool sleepCannedWxDirty = true;

static void drawSleepCannedTextRegion() {
    gfx->fillRect(0, HEADER_H, SCREEN_W, 76, bgColor);
    if (sleepCannedLineCount <= 0) return;
    int first = sleepCannedScrollOffset;
    if (first < 0) first = 0;
    if (first > sleepCannedLineCount - 1) first = sleepCannedLineCount - 1;
    int visible = sleepCannedLineCount - first;
    if (visible > 4) visible = 4;
    int top = 30 + (72 - visible * 17) / 2;
    int charsBefore = 0;
    for (int i = 0; i < first; i++)
        charsBefore += sleepCannedLines[i].length();
    int revealRemaining = (int)sleepCannedReveal - charsBefore;
    gfx->setTextSize(2);
    gfx->setTextColor(thoughtColor);
    for (int j = 0; j < visible; j++) {
        int i = first + j;
        int len = sleepCannedLines[i].length();
        if (revealRemaining > 0 && len > 0) {
            int take = len < revealRemaining ? len : revealRemaining;
            String part = sleepCannedLines[i].substring(0, take);
            int tw = take * 12;
            gfx->setCursor((SCREEN_W - tw) / 2,
                           top + j * 17 + (17 - 16) / 2);
            gfx->print(part);
        }
        revealRemaining -= len;
    }
    gfx->drawFastHLine(14, HEADER_H + 76, 292, HDR_LINE);
}

static void drawSleepCannedClock(bool force) {
    time_t t = time(nullptr);
    String timeStr, dateStr;
    if (t > 1700000000) {
        static const char* DAYS[] = {"Sun", "Mon", "Tue", "Wed",
                                     "Thu", "Fri", "Sat"};
        static const char* MONTHS[] = {"Jan", "Feb", "Mar", "Apr",
                                       "May", "Jun", "Jul", "Aug",
                                       "Sep", "Oct", "Nov", "Dec"};
        struct tm ltm;
        struct tm* ltp = localtime(&t);
        if (ltp) {
            ltm = *ltp;
            char tbuf[24];
            if (clk24h) {
                if (clkSeconds)
                    snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d",
                             ltm.tm_hour, ltm.tm_min, ltm.tm_sec);
                else
                    snprintf(tbuf, sizeof(tbuf), "%02d:%02d", ltm.tm_hour,
                             ltm.tm_min);
            } else {
                int h12 = ltm.tm_hour % 12;
                if (h12 == 0) h12 = 12;
                const char* ap = ltm.tm_hour < 12 ? "AM" : "PM";
                if (clkSeconds)
                    snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d %s", h12,
                             ltm.tm_min, ltm.tm_sec, ap);
                else
                    snprintf(tbuf, sizeof(tbuf), "%02d:%02d %s", h12,
                             ltm.tm_min, ap);
            }
            timeStr = String(tbuf);
            char dbuf[40];
            snprintf(dbuf, sizeof(dbuf), "%s %s %d %d",
                     DAYS[ltm.tm_wday % 7], MONTHS[ltm.tm_mon % 12],
                     ltm.tm_mday, ltm.tm_year + 1900);
            dateStr = String(dbuf);
        }
    }
    String key = timeStr + "|" + dateStr;
    if (!force && key == sleepCannedLastClockKey) return;
    sleepCannedLastClockKey = key;

    gfx->fillRect(0, 106, SCREEN_W, 40, bgColor);
    if (timeStr.length() == 0) {
        gfx->setTextSize(2);
        gfx->setTextColor(HDR_ICON);
        const char* msg = "waiting for time";
        int tw = (int)strlen(msg) * 12;
        gfx->setCursor((SCREEN_W - tw) / 2, 118);
        gfx->print(msg);
    } else {
        gfx->setTextSize(3);
        gfx->setTextColor(HDR_ACTIVE);
        int tw = timeStr.length() * 18;
        gfx->setCursor((SCREEN_W - tw) / 2, 108);
        gfx->print(timeStr);
        gfx->setTextSize(1);
        gfx->setTextColor(HDR_ICON);
        int dw = dateStr.length() * 6;
        gfx->setCursor((SCREEN_W - dw) / 2, 136);
        gfx->print(dateStr);
    }
    gfx->drawFastHLine(14, 146, 292, HDR_LINE);
}

static void drawSleepCannedWeather() {
    sleepCannedWxDirty = false;
    gfx->fillRect(0, 148, SCREEN_W, SCREEN_H - 148, bgColor);
    bool haveWx = wxValid;
    String head = haveWx && wxHeadline.length() ? wxHeadline
                                                : String("WEATHER");
    String detail = haveWx && wxDetail.length()
                        ? wxDetail
                        : (wxDetail.length() ? wxDetail
                                             : String("Fetching forecast..."));
    if (haveWx) {
        drawWeatherIcon(wxIconKind, 10, 148);
    } else {
        drawWeatherIcon("cloud", 10, 148);
    }
    if (head.length() > 20) head = head.substring(0, 20);
    gfx->setTextSize(2);
    gfx->setTextColor(haveWx ? textColorForMood("calm") : HDR_ICON);
    gfx->setCursor(64, 151);
    gfx->print(head);
    if (detail.length() > 46) detail = detail.substring(0, 46);
    if (detail.length()) {
        gfx->setTextSize(1);
        gfx->setTextColor(haveWx ? HDR_ICON : BTN_BORDER);
        String d1 = detail, d2;
        if (d1.length() > 40) {
            int sp = d1.lastIndexOf(' ', 40);
            if (sp < 20) sp = 40;
            d2 = d1.substring(sp + 1);
            d1 = d1.substring(0, sp);
        }
        gfx->setCursor(64, 171);
        gfx->print(d1);
        if (d2.length()) {
            gfx->setCursor(64, 181);
            gfx->print(d2);
        }
    }
    if (wxHasAlert && wxAlert.length()) {
        uint16_t ac = RGB565(255, 140, 90);
        gfx->fillTriangle(18, 198, 29, 220, 7, 220, ac);
        gfx->setTextSize(1);
        gfx->setTextColor(bgColor);
        gfx->setCursor(16, 207);
        gfx->print("!");
        gfx->setTextColor(ac);
        gfx->setCursor(36, 197);
        gfx->print("NWS ALERT");
        drawSmallWrapped(wxAlert, 36, 209, 44, 2, ac);
    } else {
        String foot = wxWind.length() ? wxWind : String("");
        if (foot.length() == 0 && haveWx) foot = "NO ACTIVE ALERTS";
        if (foot.length()) {
            if (foot.length() > 48) foot = foot.substring(0, 48);
            gfx->setTextSize(1);
            gfx->setTextColor(BTN_BORDER);
            gfx->setCursor(10, 207);
            gfx->print(foot);
        }
    }
    gfx->setTextSize(2);
}

static void buildSleepCannedLines(const String& text) {
    sleepCannedLineCount = 0;
    sleepCannedTotalChars = 0;
    const int maxChars = 25;
    int pos = 0, len = text.length();
    while (pos < len && sleepCannedLineCount < 8) {
        while (pos < len && text.charAt(pos) == ' ') pos++;
        if (pos >= len) break;
        int take = len - pos;
        if (take > maxChars) take = maxChars;
        if (pos + take < len) {
            int sp = -1;
            for (int k = take - 1; k > 0; k--) {
                if (text.charAt(pos + k) == ' ') {
                    sp = k;
                    break;
                }
            }
            if (sp > 0) take = sp;
        }
        String seg = text.substring(pos, pos + take);
        seg.trim();
        if (seg.length()) {
            sleepCannedLines[sleepCannedLineCount++] = seg;
            sleepCannedTotalChars += seg.length();
        }
        pos += take;
    }
}

static void startSleepCannedTyping(uint32_t now) {
    sleepCannedReveal = 0;
    sleepCannedScrollOffset = 0;
    sleepCannedPhase = 0;
    typingActive = optTypewriter && sleepCannedTotalChars > 0;
    typingFinished = !typingActive;
    sleepCannedThinkUntil = now + 300;
    sleepCannedNextChar = sleepCannedThinkUntil;
    drawSleepCannedTextRegion();
}

void displayStartSleepCanned(const String& text, const String& mood,
                             uint32_t now) {
    displayStop();
    layoutMode = SLEEP_CANNED_LAYOUT;
    contentActive = true;
    thoughtColor = textColorForMood(mood);
    sleepCannedMood = mood;
    sleepCannedText = text;
    buildSleepCannedLines(text);
    sleepCannedReveal = optTypewriter ? 0 : (uint16_t)sleepCannedTotalChars;
    sleepCannedScrollOffset = 0;
    sleepCannedPhase = 0;
    sleepCannedThinkUntil = now + 500 + (esp_random() % 500);
    sleepCannedNextChar = sleepCannedThinkUntil;
    sleepCannedHoldUntil = 0;
    sleepCannedScrollNext = 0;
    typingActive = optTypewriter && sleepCannedTotalChars > 0;
    typingFinished = !typingActive;
    replayTyping = false;
    blinkingNow = false;
    sleepCannedLastClockKey = "";
    sleepCannedWxDirty = true;
    if (!optTypewriter && sleepCannedLineCount > 4) {
        sleepCannedScrollOffset = sleepCannedLineCount - 4;
        sleepCannedPhase = 1;
        sleepCannedHoldUntil = now + 2500;
    }

    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);
    drawSleepCannedTextRegion();
    drawSleepCannedClock(true);
    drawSleepCannedWeather();
}

static void updateSleepCanned(uint32_t now) {
    if (typingActive && now >= sleepCannedThinkUntil) {
        if ((int32_t)(now - sleepCannedNextChar) >= 0) {
            sleepCannedReveal++;
            sleepCannedNextChar = now + 35;
            if (sleepCannedLineCount > 4) {
                int chars = 0, curLine = 0;
                for (int i = 0; i < sleepCannedLineCount; i++) {
                    int len = sleepCannedLines[i].length();
                    curLine = i;
                    if ((int)sleepCannedReveal <= chars + len) break;
                    chars += len;
                }
                int maxOff = sleepCannedLineCount - 4;
                int off = curLine >= 3 ? curLine - 3 : 0;
                if (off > maxOff) off = maxOff;
                sleepCannedScrollOffset = off;
            }
            drawSleepCannedTextRegion();
            if ((int)sleepCannedReveal >= sleepCannedTotalChars) {
                typingActive = false;
                typingFinished = true;
                sleepCannedPhase = 1;
                sleepCannedHoldUntil = now + (sleepCannedLineCount > 4 ? 4000UL
                                                                      : 7000UL);
                if (sleepCannedLineCount > 4)
                    sleepCannedScrollOffset = sleepCannedLineCount - 4;
                drawSleepCannedTextRegion();
            }
        }
    } else if (!typingActive) {
        if (sleepCannedPhase == 1 && now >= sleepCannedHoldUntil) {
            if (sleepCannedLineCount > 4) {
                sleepCannedPhase = 2;
                sleepCannedScrollNext = now + 700;
            } else if (optTypewriter) {
                startSleepCannedTyping(now);
            } else {
                sleepCannedHoldUntil = now + 7000UL;
            }
        } else if (sleepCannedPhase == 2 &&
                   (int32_t)(now - sleepCannedScrollNext) >= 0) {
            if (sleepCannedScrollOffset > 0) {
                sleepCannedScrollOffset--;
                drawSleepCannedTextRegion();
                if (sleepCannedScrollOffset == 0) {
                    sleepCannedPhase = 3;
                    sleepCannedHoldUntil = now + 3000UL;
                } else {
                    sleepCannedScrollNext = now + 1400UL;
                }
            } else {
                sleepCannedPhase = 3;
                sleepCannedHoldUntil = now + 3000UL;
            }
        } else if (sleepCannedPhase == 3 && now >= sleepCannedHoldUntil) {
            if (optTypewriter) {
                startSleepCannedTyping(now);
            } else {
                sleepCannedReveal = (uint16_t)sleepCannedTotalChars;
                sleepCannedScrollOffset =
                    sleepCannedLineCount > 4 ? sleepCannedLineCount - 4 : 0;
                sleepCannedPhase = 1;
                sleepCannedHoldUntil = now + 1500UL;
                drawSleepCannedTextRegion();
            }
        }
    }
    drawSleepCannedClock(false);
    if (sleepCannedWxDirty) drawSleepCannedWeather();
}

static void drawWeatherPanel() {
    gfx->fillRect(0, HEADER_H, SCREEN_W, M2_TEXT_Y - HEADER_H, bgColor);
    if (!wxValid) {
        String head = wxHeadline.length() ? wxHeadline : "WEATHER";
        String detail = wxDetail.length() ? wxDetail : "Fetching forecast...";
        gfx->setTextSize(2);
        gfx->setTextColor(HDR_ICON);
        int tw = (int)head.length() * 12;
        gfx->setCursor((SCREEN_W - tw) / 2, 46);
        gfx->print(head);
        drawSmallWrapped(detail, 10, 78, 48, 3, BTN_BORDER);
        gfx->setTextSize(2);
        return;
    }
    drawWeatherIcon(wxIconKind, 8, 32);

    String head = wxHeadline;
    if (head.length() > 20) head = head.substring(0, 20);
    gfx->setTextSize(2);
    gfx->setTextColor(textColorForMood("calm"));
    gfx->setCursor(64, 32);
    gfx->print(head);

    String det = wxDetail;
    if (det.length() > 40) det = det.substring(0, 40);
    gfx->setTextSize(1);
    gfx->setTextColor(HDR_ICON);
    gfx->setCursor(64, 52);
    gfx->print(det);
    String wind = wxWind;
    if (wind.length() > 40) wind = wind.substring(0, 40);
    gfx->setCursor(64, 64);
    gfx->print(wind);

    if (wxNext.length()) {
        drawSmallWrapped(wxNext, 10, 80, 50, 1, HDR_ICON);
    }

    if (wxHasAlert && wxAlert.length()) {
        uint16_t ac = RGB565(255, 140, 90);
        gfx->fillTriangle(16, 98, 26, 116, 6, 116, ac);
        gfx->setTextSize(1);
        gfx->setTextColor(bgColor);
        gfx->setCursor(14, 107);
        gfx->print("!");
        drawSmallWrapped("ALERT: " + wxAlert, 30, 98, 46, 3, ac);
    } else {
        gfx->setTextSize(1);
        gfx->setTextColor(BTN_BORDER);
        gfx->setCursor(10, 104);
        gfx->print("No active weather alerts");
    }
    gfx->setTextSize(2);
}

void displaySetWeatherData(bool valid, const String& headline,
                           const String& detail, const String& wind,
                           const String& nextLine, const String& iconKind,
                           const String& alertText, bool hasAlert) {
    wxValid = valid;
    wxHeadline = headline;
    wxDetail = detail;
    wxWind = wind;
    wxNext = nextLine;
    wxIconKind = iconKind;
    wxAlert = alertText;
    wxHasAlert = hasAlert;
    sceneSetWeather(valid, iconKind);
    sleepCannedWxDirty = true;
    if (layoutMode == MODE_WEATHER && contentActive) {
        drawWeatherPanel();
    } else if (layoutMode == SLEEP_CANNED_LAYOUT && contentActive) {
        drawSleepCannedWeather();
    }
}

// ---- mode 3 clock ----------------------------------------------------------
static time_t lastClockEpoch = -1;

static void drawClockFace(time_t t) {
    gfx->fillRect(0, HEADER_H, SCREEN_W, M2_TEXT_Y - HEADER_H, bgColor);
    if (t <= 1700000000) {
        const char* msg = "waiting for time";
        gfx->setTextSize(2);
        gfx->setTextColor(HDR_ICON);
        int tw = (int)strlen(msg) * 12;
        gfx->setCursor((SCREEN_W - tw) / 2, 58);
        gfx->print(msg);
        const char* msg2 = "NTP not synced";
        gfx->setTextSize(1);
        gfx->setTextColor(BTN_BORDER);
        int w2 = (int)strlen(msg2) * 6;
        gfx->setCursor((SCREEN_W - w2) / 2, 86);
        gfx->print(msg2);
        return;
    }
    // localtime() and gmtime() return pointers to the same static buffer in
    // newlib, so copy each immediately before calling the other.
    struct tm ltm, gtm;
    struct tm* ltp = localtime(&t);
    if (!ltp) return;
    ltm = *ltp;
    struct tm* gtp = gmtime(&t);
    if (!gtp) return;
    gtm = *gtp;
    struct tm* lt = &ltm;
    struct tm* gt = &gtm;
    static const char* DAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char* MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                   "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char tbuf[24];
    if (clk24h) {
        if (clkSeconds)
            snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d", lt->tm_hour,
                     lt->tm_min, lt->tm_sec);
        else
            snprintf(tbuf, sizeof(tbuf), "%02d:%02d", lt->tm_hour,
                     lt->tm_min);
    } else {
        int h12 = lt->tm_hour % 12;
        if (h12 == 0) h12 = 12;
        const char* ap = lt->tm_hour < 12 ? "AM" : "PM";
        if (clkSeconds)
            snprintf(tbuf, sizeof(tbuf), "%d:%02d:%02d %s", h12,
                     lt->tm_min, lt->tm_sec, ap);
        else
            snprintf(tbuf, sizeof(tbuf), "%d:%02d %s", h12, lt->tm_min, ap);
    }
    gfx->setTextSize(4);
    gfx->setTextColor(textColorForMood("curious"));
    int tw = (int)strlen(tbuf) * 24;
    if (tw > SCREEN_W - 8) {
        gfx->setTextSize(3);
        tw = (int)strlen(tbuf) * 18;
    }
    gfx->setCursor((SCREEN_W - tw) / 2, 40);
    gfx->print(tbuf);

    char dbuf[40];
    snprintf(dbuf, sizeof(dbuf), "%s %s %d, %d", DAYS[lt->tm_wday % 7],
             MONTHS[lt->tm_mon % 12], lt->tm_mday, lt->tm_year + 1900);
    gfx->setTextSize(2);
    gfx->setTextColor(HDR_ICON);
    int dw = (int)strlen(dbuf) * 12;
    gfx->setCursor((SCREEN_W - dw) / 2, 82);
    gfx->print(dbuf);

    if (clkShowUtc) {
        char ubuf[32];
        snprintf(ubuf, sizeof(ubuf), "UTC %02d:%02d:%02d", gt->tm_hour,
                 gt->tm_min, gt->tm_sec);
        gfx->setTextSize(1);
        gfx->setTextColor(BTN_BORDER);
        int uw = (int)strlen(ubuf) * 6;
        gfx->setCursor((SCREEN_W - uw) / 2, 108);
        gfx->print(ubuf);
    }
    if (clockNextText.length() > 0) {
        gfx->setTextSize(1);
        gfx->setTextColor(BTN_BORDER);
        int nw = (int)clockNextText.length() * 6;
        if (nw > SCREEN_W - 8) nw = SCREEN_W - 8;
        gfx->setCursor((SCREEN_W - nw) / 2, 122);
        gfx->print(clockNextText.length() > 52 ? clockNextText.substring(0, 52)
                                               : clockNextText);
    }
    gfx->setTextSize(2);
}

static void updateClock(uint32_t now) {
    (void)now;
    time_t t = time(nullptr);
    if (t != lastClockEpoch) {
        lastClockEpoch = t;
        drawClockFace(t);
    }
}

// ---- thought rendering -----------------------------------------------------
void displayStartTyping(const String& text, const String& mood, uint32_t now,
                        int mode) {
    displayStop();
    setLayout(mode);
    thoughtColor = textColorForMood(mood);
    baseExpr = deriveExpression(mood, text);
    contentActive = true;

    if (mode == MODE_SCENE) {
        sceneSetWeather(wxValid, wxIconKind);
        sceneStart(text, mood, now, true, optTypewriter);
        return;
    }

    if (mode == MODE_SCREEN) {
        // Centered window over the border-aware saver; do not clear the border.
        uint32_t thinkPause = 900 + (esp_random() % 900);
        thinkUntil = now + thinkPause;
        nextRevealAt = thinkUntil;
        finishedAt = 0;
        idx = 0;
        canvasDirty = true;
        wrapText(text);
        maxScroll = computeMaxScroll();
        scrollOffset = 0;
        scrollAccum = 0;
        mode2Done = false;
        mode2PauseUntil = 0;
        scrollReturning = false;
        scrollAtBottom = false;
        scrollHoldUntil = 0;
        replayTyping = false;
        typingFinished = false;
        textScrolling = false;
        lastScrollUpdate = now;
        lastGlitchFrame = 0;
        if (!optTypewriter) {
            idx = wrappedLen;
            typingActive = false;
            mode2Done = true;
            mode2PauseUntil =
                now + ((playbackOneShot && maxScroll == 0) ? 5000UL : 1200UL);
            scrollHoldUntil = now + 1200;
            hideCursor();
            drawWindowFrame();
            blitMode2Text(idx);
            canvasDirty = false;
            return;
        }
        typingActive = wrappedLen > 0;
        if (!typingActive) {
            typingFinished = true;
            mode2Done = true;
            finishedAt = now;
            mode2PauseUntil = now + (playbackOneShot ? 5000UL : 1200UL);
            scrollHoldUntil = now + 600;
            idx = wrappedLen;
        }
        hideCursor();
        drawWindowFrame();
        blitMode2Text(idx);
        canvasDirty = false;
        if (wrappedLen > 0) {
            cursorShown = false;
            drawMode2Cursor(0);
            blinkingNow = true;
        }
        return;
    }

    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);

    uint32_t thinkPause = 900 + (esp_random() % 900);
    thinkUntil = now + thinkPause;
    nextRevealAt = thinkUntil;
    finishedAt = 0;
    idx = 0;
    canvasDirty = true;

    if (mode == MODE_ROBOT || mode == MODE_CLOCK || mode == MODE_WEATHER) {
        if (mode == MODE_ROBOT) {
            faceColor = thoughtColor;
            initFace(now);
            drawFaceBase();
            drawFaceFrame(now, false);
        } else if (mode == MODE_CLOCK) {
            faceVisible = false;
            activeEvent = EV_NONE;
            lastClockEpoch = -1;
            updateClock(now);
        } else {
            faceVisible = false;
            activeEvent = EV_NONE;
            drawWeatherPanel();
        }
        wrapText(text);
        maxScroll = computeMaxScroll();
        scrollOffset = 0;
        scrollAccum = 0;
        mode2Done = false;
        mode2PauseUntil = 0;
        scrollReturning = false;
        scrollAtBottom = false;
        scrollHoldUntil = 0;
        replayTyping = false;
        typingFinished = false;
        finishedAt = 0;
        textScrolling = false;
        lastScrollUpdate = now;
        lastGlitchFrame = 0;
        if (!optTypewriter) {
            idx = wrappedLen;
            typingActive = false;
            typingFinished = false;
            mode2Done = true;
            finishedAt = 0;
            mode2PauseUntil =
                now + ((playbackOneShot && maxScroll == 0) ? 5000UL : 1200UL);
            scrollHoldUntil = now + 1200;
            hideCursor();
            blitMode2Text(idx);
            canvasDirty = false;
            return;
        }
        typingActive = wrappedLen > 0;
        if (!typingActive) {
            typingFinished = true;
            mode2Done = true;
            finishedAt = now;
            mode2PauseUntil = now + (playbackOneShot ? 5000UL : 1200UL);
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

    wrapText(text);
    m1MaxScroll = m1ComputeMaxScroll();
    m1Overflow = m1MaxScroll > 0;
    if (!optTypewriter && !m1Overflow) playbackReadyAt = now + 5000UL;
    m1ScrollOffset = 0;
    m1ScrollAccum = 0;
    m1ScrollAtBottom = false;
    m1HoldUntil = 0;
    m1ScrollHoldUntil = 0;
    m1LastScrollUpdate = now;
    canvasDirty = true;
    curX = marginX;
    curY = textTop;
    cursorX = marginX;
    cursorY = textTop;
    typingActive = wrappedLen > 0;
    replayTyping = false;
    typingFinished = !typingActive;
    if (typingFinished) finishedAt = now;
    m1FadeActive = false;
    m1Fx = 0;
    m1FxNextAt = now + 18000 + (esp_random() % 22000);
    m1FxLastBlit = 0;
    cursorShown = false;
    if (wrappedLen > 0) {
        if (m1Overflow) {
            int x, y;
            if (m1CursorPos(0, x, y)) {
                cursorX = x;
                cursorY = y;
                showCursor();
            }
        } else {
            showCursor();
        }
    }
    blinkingNow = true;
}

void displayShowStatic(const String& text, const String& mood, int mode) {
    displayStop();
    setLayout(mode);
    thoughtColor = textColorForMood(mood);
    baseExpr = deriveExpression(mood, text);
    contentActive = true;
    uint32_t now = millis();

    if (mode == MODE_SCENE) {
        sceneSetWeather(wxValid, wxIconKind);
        sceneStart(text, mood, now, false, optTypewriter);
        return;
    }

    if (mode == MODE_SCREEN) {
        wrapText(text);
        idx = wrappedLen;
        maxScroll = computeMaxScroll();
        scrollOffset = 0;
        scrollAccum = 0;
        typingActive = false;
        typingFinished = false;
        mode2Done = true;
        mode2PauseUntil =
            now +
            ((playbackOneShot && (optTypewriter || maxScroll == 0))
                 ? 5000UL
                 : 1200UL);
        scrollReturning = false;
        scrollAtBottom = false;
        scrollHoldUntil = now + 1200;
        replayTyping = false;
        finishedAt = 0;
        textScrolling = false;
        lastScrollUpdate = now;
        lastGlitchFrame = 0;
        hideCursor();
        drawWindowFrame();
        blitMode2Text(idx);
        canvasDirty = false;
        return;
    }

    gfx->fillRect(0, HEADER_H, SCREEN_W, SCREEN_H - HEADER_H, bgColor);

    if (mode == MODE_ROBOT || mode == MODE_CLOCK || mode == MODE_WEATHER) {
        if (mode == MODE_ROBOT) {
            faceColor = thoughtColor;
            initFace(now);
            drawFaceBase();
            drawFaceFrame(now, false);
        } else if (mode == MODE_CLOCK) {
            faceVisible = false;
            activeEvent = EV_NONE;
            lastClockEpoch = -1;
            updateClock(now);
        } else {
            faceVisible = false;
            activeEvent = EV_NONE;
            drawWeatherPanel();
        }
        wrapText(text);
        idx = wrappedLen;
        maxScroll = computeMaxScroll();
        scrollOffset = 0;
        scrollAccum = 0;
        typingActive = false;
        typingFinished = false;
        mode2Done = true;
        mode2PauseUntil =
            now +
            ((playbackOneShot && (optTypewriter || maxScroll == 0))
                 ? 5000UL
                 : 1200UL);
        scrollReturning = false;
        scrollAtBottom = false;
        scrollHoldUntil = now + 1200;
        replayTyping = false;
        typingFinished = false;
        finishedAt = 0;
        textScrolling = false;
        lastScrollUpdate = now;
        lastGlitchFrame = 0;
        hideCursor();
        blitMode2Text(idx);
        canvasDirty = false;
        return;
    }

    wrapText(text);
    idx = wrappedLen;
    m1MaxScroll = m1ComputeMaxScroll();
    m1Overflow = m1MaxScroll > 0;
    m1ScrollOffset = 0;
    m1ScrollAccum = 0;
    m1ScrollAtBottom = false;
    m1LastScrollUpdate = now;
    typingActive = false;
    replayTyping = false;
    typingFinished = false;
    finishedAt = 0;
    m1Fx = 0;
    m1FxNextAt = now + 18000 + (esp_random() % 22000);
    m1FxLastBlit = 0;
    hideCursor();
    if (m1Overflow) {
        m1FadeActive = false;
        if (playbackOneShot) {
            m1HoldUntil = now + 5000UL;
            m1ScrollHoldUntil = now + 5000UL;
            if (optTypewriter) playbackReadyAt = now + 5000UL;
        } else {
            m1HoldUntil = now + 1200UL;
            m1ScrollHoldUntil = now + 1200UL;
        }
        blitMode1Text(idx, thoughtColor, 0);
        canvasDirty = false;
    } else {
        if (playbackOneShot) playbackReadyAt = now + 5000UL;
        m1StartFade(now);
    }
}

void displayUpdate(uint32_t now) {
    updateNewThoughtHint(now);
    if (layoutMode == SLEEP_CANNED_LAYOUT && contentActive) {
        updateSleepCanned(now);
        return;
    }
    if (layoutMode == MODE_SCENE && contentActive) {
        sceneUpdate(now);
        if (sceneTakePlaybackDue()) signalPlaybackDue();
        return;
    }
    if (faceVisible && (int32_t)(now - nextFaceFrame) >= 0) {
        bool talking = (typingActive && now >= thinkUntil) || replayTyping;
        drawFaceFrame(now, talking);
        nextFaceFrame = now + FACE_INTERVAL_MS;
    }

    if (layoutMode == MODE_ROBOT && faceVisible) {
        updateMode2(now);
        return;
    }
    if (layoutMode == MODE_CLOCK && contentActive) {
        updateClock(now);
        updateMode2(now);
        return;
    }
    if (layoutMode == MODE_WEATHER && contentActive) {
        updateMode2(now);
        return;
    }
    if (layoutMode == MODE_SCREEN && contentActive) {
        updateMode2(now);
        return;
    }
    updateMode1(now);
}

bool displayTypingActive() {
    if (layoutMode == MODE_SCENE && contentActive && sceneTypingActive())
        return true;
    return typingActive || replayTyping;
}

bool displayCursorBlinking() {
    return blinkingNow;
}
