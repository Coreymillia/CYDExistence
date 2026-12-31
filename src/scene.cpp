#include "scene.h"
#include "config.h"
#include "display.h"
#include <Arduino_GFX_Library.h>
#include <canvas/Arduino_Canvas.h>
#include <math.h>
#include <string.h>

// ---- palette ---------------------------------------------------------------
static const uint16_t S_WALL = RGB565(22, 20, 36);
static const uint16_t S_BASE = RGB565(44, 38, 58);
static const uint16_t S_FLOOR = RGB565(26, 22, 34);
static const uint16_t S_FRAME = RGB565(78, 62, 68);
static const uint16_t S_FRAME_HI = RGB565(112, 92, 88);
static const uint16_t S_MOON = RGB565(226, 232, 205);
static const uint16_t S_MOON_SH = RGB565(184, 194, 174);
static const uint16_t S_WARM_LIGHT = RGB565(255, 214, 130);
static const uint16_t S_STAR_COOL = RGB565(205, 220, 255);
static const uint16_t S_STAR_WARM = RGB565(255, 225, 170);
static const uint16_t S_STAR_BRIGHT = RGB565(244, 248, 255);
static const uint16_t S_PAPER = RGB565(246, 238, 214);
static const uint16_t S_INK = RGB565(24, 26, 40);
static const uint16_t S_PAPER_SH = RGB565(12, 10, 22);
static const uint16_t S_DESK_TOP = RGB565(96, 68, 50);
static const uint16_t S_DESK_EDGE = RGB565(120, 88, 64);
static const uint16_t S_DESK_FRONT = RGB565(58, 42, 34);
static const uint16_t S_MUG = RGB565(190, 205, 220);
static const uint16_t S_MUG_SH = RGB565(120, 145, 170);
static const uint16_t S_MUG_OUT = RGB565(18, 20, 32);
static const uint16_t S_STEAM = RGB565(170, 184, 204);
static const uint16_t S_STEAM_DIM = RGB565(108, 118, 140);
static const uint16_t S_MOTE_BODY = RGB565(196, 200, 214);
static const uint16_t S_MOTE_SHADE = RGB565(146, 152, 176);
static const uint16_t S_MOTE_OUT = RGB565(18, 20, 32);
static const uint16_t S_VISOR = RGB565(22, 28, 42);
static const uint16_t S_VISOR_BORDER = RGB565(54, 64, 88);

// ---- geometry --------------------------------------------------------------
static const int SCENE_Y = HEADER_H;
static const int SCENE_H = SCREEN_H - HEADER_H;
static const int MOTE_CX = 78;
static const int MOTE_X0 = 44, MOTE_Y0 = 130, MOTE_W = 68, MOTE_H = 78;
static const int MUG_X0 = 112, MUG_Y0 = 172, MUG_W = 26, MUG_H = 36;

static const int BUBBLE_X = 18, BUBBLE_Y = 34, BUBBLE_W = 284;
static const int BUBBLE_PAD = 8, BUBBLE_LINE_H = 18;
static const int BUBBLE_MAX_CHARS = 22, BUBBLE_MAX_LINES = 3;
static const int BUBBLE_TAIL_X = 78;
static const int BUBBLE_POP_MS = 220;

static const int S_WIN_X = 150, S_WIN_Y = 114, S_WIN_W = 158, S_WIN_H = 76;
static const int SKY_X = 155, SKY_Y = 119, SKY_W = 148, SKY_H = 66;
static const int SKY_Y1 = 135, SKY_Y2 = 151, SKY_Y3 = 168, SKY_Y4 = 185;

// ---- speech state ----------------------------------------------------------
enum ScenePhase : uint8_t {
    SC_IDLE, SC_POP, SC_TYPING, SC_HOLD, SC_FINAL
};

static Arduino_GFX* sceneGfx = nullptr;
static bool sceneActive = false;
static bool sceneAnimate = true;
static bool sceneTypewriter = true;
static bool sceneOneShot = false;
static bool sceneDue = false;
static bool sceneDueSignaled = false;
static uint16_t sceneAccent = 0xFFFF;

static String sceneThought;
static int scenePos = 0;
static String sceneLines[BUBBLE_MAX_LINES];
static uint8_t sceneLineCount = 0;
static int sceneChunkChars = 0;
static int sceneReveal = 0;

static ScenePhase scenePhase = SC_IDLE;
static uint32_t scenePopStart = 0;
static uint32_t sceneNextReveal = 0;
static uint32_t sceneHoldUntil = 0;
static uint32_t sceneFinalHoldUntil = 0;

static uint32_t lastWindowDraw = 0;
static uint32_t lastSkyCheck = 0;
static uint32_t lastMugDraw = 0;
static bool scenePresenceSignal = false;
static bool sceneWaveDrawn = false;
static uint32_t lastWaveDraw = 0;
static String sceneNextText;
static String sceneFooterLast;
static bool sceneFooterDirty = true;

// ---- window sky state ------------------------------------------------------
enum SkyPeriod : uint8_t { PERIOD_NIGHT = 0, PERIOD_DAWN, PERIOD_DAY, PERIOD_DUSK };
enum SkyCond : uint8_t {
    COND_CLEAR = 0, COND_PARTLY, COND_CLOUD, COND_RAIN,
    COND_SNOW, COND_STORM, COND_FOG, COND_WIND
};
static uint8_t scenePeriod = PERIOD_NIGHT;
static uint8_t sceneCond = COND_CLEAR;
static bool sceneWindowDirty = true;
static Arduino_Canvas* skyCanvas = nullptr;
static bool skyCanvasReady = false;
static Arduino_GFX* skyTgt = nullptr;
static int skyOX = 0, skyOY = 0;
static uint32_t nextBlinkAt = 0;
static uint32_t blinkUntil = 0;
static int lastMoteBob = 0;
static bool lastMoteBlink = false;
static int lastMouthFrame = -1;

static Arduino_GFX* tft() {
    if (!sceneGfx) sceneGfx = displayGetGfx();
    return sceneGfx;
}

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

// ---- background helpers ----------------------------------------------------
struct RGB8 {
    uint8_t r, g, b;
};

static RGB8 mixRGB(RGB8 a, RGB8 b, float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return {
        (uint8_t)(a.r + (b.r - a.r) * t),
        (uint8_t)(a.g + (b.g - a.g) * t),
        (uint8_t)(a.b + (b.b - a.b) * t),
    };
}

static RGB8 darkenRGB(RGB8 c, float t) {
    return mixRGB(c, {0, 0, 0}, t);
}

static uint16_t rgb565(const RGB8& c) {
    return RGB565(c.r, c.g, c.b);
}

static const RGB8 BASE_SKY[4][4] = {
    {{8, 14, 36}, {12, 22, 50}, {22, 36, 70}, {34, 46, 80}},
    {{38, 42, 82}, {78, 64, 108}, {148, 92, 112}, {220, 136, 96}},
    {{42, 104, 186}, {68, 136, 212}, {112, 174, 232}, {160, 208, 244}},
    {{44, 32, 86}, {96, 48, 104}, {182, 82, 92}, {238, 134, 78}},
};
static const RGB8 OVER_TOP[4] = {
    {22, 27, 42}, {74, 70, 94}, {88, 102, 120}, {54, 44, 78}};
static const RGB8 OVER_HOR[4] = {
    {46, 54, 72}, {150, 124, 122}, {148, 158, 168}, {122, 94, 104}};
static const RGB8 BASE_CLOUD[4] = {
    {56, 66, 92}, {210, 172, 174}, {238, 242, 247}, {198, 150, 148}};
static const RGB8 BASE_CLOUD_SH[4] = {
    {40, 48, 70}, {156, 120, 138}, {200, 212, 226}, {134, 98, 118}};
static const RGB8 BASE_HILL_F[4] = {
    {14, 18, 30}, {46, 30, 58}, {58, 104, 86}, {46, 28, 56}};
static const RGB8 BASE_HILL_N[4] = {
    {12, 14, 24}, {28, 20, 36}, {38, 78, 62}, {28, 18, 34}};

struct SkyPalette {
    uint16_t sky[4];
    uint16_t hillFar, hillNear;
    uint16_t cloud, cloudShade;
    uint16_t precip;
    uint16_t fogBand, fogLight;
    uint16_t sun, sunGlow;
    uint16_t moon, moonShade;
    uint16_t lightning;
    uint16_t snowCap;
    bool showStars, dimStars;
    bool showMoon, showSun, sunLow;
    uint8_t cloudCount;
    float cloudSpeed;
    bool showRain;
    uint8_t rainCount;
    float rainSpeed;
    bool showSnow;
    uint8_t snowCount;
    bool showFog;
    bool showLightning;
    bool snowCaps;
};

static void buildSkyPalette(uint8_t period, uint8_t cond, SkyPalette& p) {
    bool over = cond == COND_CLOUD || cond == COND_RAIN ||
                cond == COND_STORM || cond == COND_SNOW ||
                cond == COND_FOG;
    RGB8 overTop = OVER_TOP[period];
    RGB8 overHor = OVER_HOR[period];
    if (cond == COND_RAIN) {
        overTop = mixRGB(overTop, {18, 26, 42}, 0.28f);
        overHor = mixRGB(overHor, {44, 58, 82}, 0.28f);
    } else if (cond == COND_STORM) {
        overTop = mixRGB(overTop, {8, 10, 22}, 0.50f);
        overHor = mixRGB(overHor, {20, 24, 44}, 0.45f);
    } else if (cond == COND_SNOW) {
        overTop = mixRGB(overTop, {160, 178, 198}, 0.42f);
        overHor = mixRGB(overHor, {212, 222, 234}, 0.42f);
    } else if (cond == COND_FOG) {
        overTop = mixRGB(overTop, {176, 180, 184}, 0.42f);
        overHor = mixRGB(overHor, {204, 206, 208}, 0.42f);
    }
    if (over) {
        static const float fr[4] = {0.0f, 0.38f, 0.72f, 1.0f};
        for (int i = 0; i < 4; i++)
            p.sky[i] = rgb565(mixRGB(overTop, overHor, fr[i]));
    } else {
        for (int i = 0; i < 4; i++) p.sky[i] = rgb565(BASE_SKY[period][i]);
    }

    RGB8 hf = BASE_HILL_F[period], hn = BASE_HILL_N[period];
    if (cond == COND_SNOW) {
        hf = mixRGB(hf, {190, 206, 222}, 0.58f);
        hn = mixRGB(hn, {144, 166, 192}, 0.48f);
    } else if (over) {
        float g = period == PERIOD_DAY ? 0.38f
                                       : (period == PERIOD_NIGHT ? 0.18f : 0.30f);
        hf = mixRGB(hf, {82, 88, 92}, g);
        hn = mixRGB(hn, {54, 58, 64}, g);
        if (cond == COND_STORM) {
            hf = darkenRGB(hf, 0.18f);
            hn = darkenRGB(hn, 0.18f);
        }
    }
    p.hillFar = rgb565(hf);
    p.hillNear = rgb565(hn);

    RGB8 cl = BASE_CLOUD[period], cs = BASE_CLOUD_SH[period];
    if (cond == COND_CLOUD) {
        cl = mixRGB(cl, overHor, 0.40f);
        cs = mixRGB(cs, overTop, 0.45f);
    } else if (cond == COND_RAIN) {
        cl = darkenRGB(mixRGB(cl, overHor, 0.55f), 0.16f);
        cs = darkenRGB(mixRGB(cs, overTop, 0.55f), 0.16f);
    } else if (cond == COND_STORM) {
        cl = darkenRGB(mixRGB(cl, overHor, 0.70f), 0.36f);
        cs = darkenRGB(mixRGB(cs, overTop, 0.70f), 0.36f);
    } else if (cond == COND_SNOW) {
        cl = mixRGB(cl, {214, 224, 236}, 0.55f);
        cs = mixRGB(cs, {164, 180, 200}, 0.55f);
    } else if (cond == COND_FOG) {
        cl = mixRGB(cl, overHor, 0.45f);
        cs = mixRGB(cs, overTop, 0.45f);
    }
    p.cloud = rgb565(cl);
    p.cloudShade = rgb565(cs);

    bool clearish = cond == COND_CLEAR || cond == COND_PARTLY ||
                    cond == COND_WIND;
    p.showStars = clearish &&
                  (period == PERIOD_NIGHT || period == PERIOD_DAWN ||
                   period == PERIOD_DUSK);
    p.dimStars = period != PERIOD_NIGHT;
    p.showMoon = clearish && period == PERIOD_NIGHT;
    p.showSun = clearish && period != PERIOD_NIGHT;
    p.sunLow = period == PERIOD_DAWN || period == PERIOD_DUSK;
    RGB8 sunC = p.sunLow ? RGB8{255, 182, 106} : RGB8{255, 242, 184};
    p.sun = rgb565(sunC);
    p.sunGlow = rgb565(mixRGB(sunC, BASE_SKY[period][2], 0.45f));
    p.moon = S_MOON;
    p.moonShade = S_MOON_SH;

    p.cloudCount = 0;
    p.cloudSpeed = 2.2f;
    if (cond == COND_PARTLY) {
        p.cloudCount = 2;
        p.cloudSpeed = 2.4f;
    } else if (cond == COND_WIND) {
        p.cloudCount = 2;
        p.cloudSpeed = 7.0f;
    } else if (cond == COND_CLOUD) {
        p.cloudCount = 3;
        p.cloudSpeed = 1.6f;
    } else if (cond == COND_RAIN) {
        p.cloudCount = 3;
        p.cloudSpeed = 2.8f;
    } else if (cond == COND_SNOW) {
        p.cloudCount = 3;
        p.cloudSpeed = 1.4f;
    } else if (cond == COND_STORM) {
        p.cloudCount = 3;
        p.cloudSpeed = 4.8f;
    }

    p.showRain = cond == COND_RAIN || cond == COND_STORM;
    p.rainCount = cond == COND_STORM ? 32 : 22;
    p.rainSpeed = cond == COND_STORM ? 110.0f : 75.0f;
    p.showSnow = cond == COND_SNOW;
    p.snowCount = 24;
    p.showFog = cond == COND_FOG;
    p.showLightning = cond == COND_STORM;
    p.snowCaps = cond == COND_SNOW;

    if (p.showRain) {
        RGB8 rc = period == PERIOD_NIGHT
                      ? RGB8{96, 146, 214}
                      : (period == PERIOD_DAY ? RGB8{126, 190, 244}
                                              : RGB8{150, 170, 220});
        if (cond == COND_STORM) rc = {132, 178, 232};
        p.precip = rgb565(rc);
    } else if (p.showSnow) {
        RGB8 sc = period == PERIOD_NIGHT ? RGB8{204, 218, 240}
                                         : RGB8{238, 246, 255};
        p.precip = rgb565(sc);
    } else {
        p.precip = 0xFFFF;
    }

    if (period == PERIOD_NIGHT) {
        p.fogBand = rgb565({52, 58, 72});
        p.fogLight = rgb565({66, 74, 88});
    } else if (period == PERIOD_DAY) {
        p.fogBand = rgb565({182, 188, 194});
        p.fogLight = rgb565({204, 208, 212});
    } else {
        p.fogBand = rgb565({160, 150, 158});
        p.fogLight = rgb565({188, 176, 176});
    }
    p.lightning = RGB565(255, 250, 214);
    p.snowCap = RGB565(232, 240, 250);
}

// All window drawing uses 148x66 glass-local coordinates through skyTgt:
// an off-screen canvas normally, or the panel fallback if allocation failed.
static void wRect(int x, int y, int w, int h, uint16_t c) {
    if (skyTgt) skyTgt->fillRect(x + skyOX, y + skyOY, w, h, c);
}
static void wCircle(int cx, int cy, int r, uint16_t c) {
    if (skyTgt) skyTgt->fillCircle(cx + skyOX, cy + skyOY, r, c);
}
static void wTriangle(int x0, int y0, int x1, int y1, int x2, int y2,
                      uint16_t c) {
    if (skyTgt)
        skyTgt->fillTriangle(x0 + skyOX, y0 + skyOY, x1 + skyOX, y1 + skyOY,
                             x2 + skyOX, y2 + skyOY, c);
}
static void wLine(int x0, int y0, int x1, int y1, uint16_t c) {
    if (skyTgt)
        skyTgt->drawLine(x0 + skyOX, y0 + skyOY, x1 + skyOX, y1 + skyOY, c);
}

static void fillRectClip(int x, int y, int w, int h, uint16_t c) {
    int x0 = imax(x, 0);
    int x1 = imin(x + w, SKY_W);
    int y0 = imax(y, 0);
    int y1 = imin(y + h, SKY_H);
    if (x1 > x0 && y1 > y0) wRect(x0, y0, x1 - x0, y1 - y0, c);
}

static void fillCircleClip(int cx, int cy, int r, uint16_t c) {
    for (int dy = -r; dy <= r; dy++) {
        int y = cy + dy;
        if (y < 0 || y >= SKY_H) continue;
        int dx = (int)sqrtf((float)(r * r - dy * dy));
        fillRectClip(cx - dx, y, dx * 2 + 1, 1, c);
    }
}

static uint8_t skyPeriodNow() {
    time_t t = time(nullptr);
    if (t <= 1700000000) return PERIOD_NIGHT;
    struct tm* lt = localtime(&t);
    if (!lt) return PERIOD_NIGHT;
    int h = lt->tm_hour;
    if (h >= 20 || h < 6) return PERIOD_NIGHT;
    if (h < 8) return PERIOD_DAWN;
    if (h >= 18) return PERIOD_DUSK;
    return PERIOD_DAY;
}

static uint8_t skyCondFromKind(bool valid, const String& kind) {
    if (!valid) return COND_CLEAR;
    String k = kind;
    k.toLowerCase();
    if (k == "storm") return COND_STORM;
    if (k == "snow") return COND_SNOW;
    if (k == "rain") return COND_RAIN;
    if (k == "fog") return COND_FOG;
    if (k == "wind") return COND_WIND;
    if (k == "cloud") return COND_CLOUD;
    if (k == "partly") return COND_PARTLY;
    return COND_CLEAR;
}

// Restores the flat wall / baseboard behind the animated character and mug.
static void redrawBackdrop(int x, int y, int w, int h) {
    Arduino_GFX* g = tft();
    int yEnd = y + h;
    int wallEnd = imin(yEnd, 202);
    if (wallEnd > y) g->fillRect(x, y, w, wallEnd - y, S_WALL);
    int b0 = imax(y, 202);
    int b1 = imin(yEnd, 208);
    if (b1 > b0) g->fillRect(x, b0, w, b1 - b0, S_BASE);
}

struct StarDef {
    int x, y;
    uint8_t big;
    float speed, phase;
    uint8_t tint;
};

static const StarDef STARS[] = {
    {7, 4, 1, 0.7f, 0.2f, 0}, {23, 17, 2, 1.1f, 1.4f, 1},
    {41, 7, 1, 0.9f, 2.7f, 0}, {59, 22, 2, 1.4f, 0.9f, 2},
    {14, 23, 1, 1.2f, 3.1f, 1}, {83, 4, 2, 1.0f, 4.0f, 0},
    {94, 20, 1, 0.8f, 5.2f, 2}, {139, 4, 1, 0.6f, 1.8f, 1},
    {11, 39, 1, 1.3f, 2.2f, 1}, {29, 45, 2, 1.1f, 0.4f, 0},
    {87, 39, 1, 1.0f, 3.7f, 2},
};
static const int STAR_COUNT = sizeof(STARS) / sizeof(STARS[0]);

static void drawStars(uint32_t now, const SkyPalette& pal) {
    for (int i = 0; i < STAR_COUNT; i++) {
        if (pal.dimStars && (i & 1)) continue;
        const StarDef& s = STARS[i];
        float v = sinf((float)now * 0.001f * s.speed + s.phase);
        if (v <= -0.55f) continue;
        uint16_t c;
        if (pal.dimStars) {
            c = (v > 0.55f) ? RGB565(180, 188, 220)
                            : RGB565(126, 134, 168);
        } else {
            c = (v > 0.55f)
                    ? S_STAR_BRIGHT
                    : (s.tint == 1 ? S_STAR_WARM : S_STAR_COOL);
        }
        int sz = (s.big && v > 0.1f) ? 2 : 1;
        wRect(s.x, s.y, sz, sz, c);
        if (s.big && v > 0.8f) {
            wRect(s.x - 1, s.y, 1, 1, c);
            wRect(s.x + sz, s.y, 1, 1, c);
            wRect(s.x, s.y - 1, 1, 1, c);
            wRect(s.x, s.y + sz, 1, 1, c);
        }
    }
}

static void drawCloudShape(int cx, int cy, uint16_t c) {
    fillCircleClip(cx - 11, cy + 1, 6, c);
    fillCircleClip(cx, cy - 3, 8, c);
    fillCircleClip(cx + 12, cy + 1, 6, c);
    fillRectClip(cx - 16, cy + 2, 34, 5, c);
}

static void drawCloud(int cx, int cy, const SkyPalette& pal) {
    drawCloudShape(cx, cy + 2, pal.cloudShade);
    drawCloudShape(cx, cy, pal.cloud);
}

static void drawSun(uint32_t now, const SkyPalette& pal) {
    int cx = pal.sunLow ? 87 : 119;
    int cy = pal.sunLow ? 43 : 17;
    int r = pal.sunLow ? 10 : 7;
    wCircle(cx, cy, r + 4, pal.sunGlow);
    wCircle(cx, cy, r, pal.sun);
    if (!pal.sunLow) {
        int len = 3 + (int)((sinf((float)now * 0.0015f) * 0.5f + 0.5f) * 2.0f);
        for (int i = 0; i < 8; i++) {
            float a = (float)i * 3.14159265f / 4.0f;
            int x0 = cx + (int)(cosf(a) * (r + 3));
            int y0 = cy + (int)(sinf(a) * (r + 3));
            int x1 = cx + (int)(cosf(a) * (r + 3 + len));
            int y1 = cy + (int)(sinf(a) * (r + 3 + len));
            wLine(x0, y0, x1, y1, pal.sun);
            wLine(x0, y0 + 1, x1, y1 + 1, pal.sun);
        }
    }
}

static void drawRain(uint32_t now, const SkyPalette& pal) {
    for (int i = 0; i < pal.rainCount; i++) {
        float fall = (float)now * 0.001f * pal.rainSpeed +
                     (float)i * 29.0f + (float)(i * i) * 7.0f;
        int y = (int)fall % SKY_H;
        int x = (i * 37 + 13 + (int)(fall * 0.25f)) % SKY_W;
        fillRectClip(x, y, 1, 4, pal.precip);
        fillRectClip(x - 1, y + 3, 1, 2, pal.precip);
    }
}

static void drawSnow(uint32_t now, const SkyPalette& pal) {
    for (int i = 0; i < pal.snowCount; i++) {
        float fall = (float)now * 0.001f * 18.0f + (float)i * 23.0f +
                     (float)(i * i) * 5.0f;
        int y = (int)fall % SKY_H;
        int baseX = (i * 41 + 7) % SKY_W;
        int x = baseX + (int)(sinf((float)now * 0.0012f + i * 1.7f) * 3.0f);
        int s = (i % 3 == 0) ? 2 : 1;
        fillRectClip(x, y, s, s, pal.precip);
    }
}

static void drawFog(uint32_t now, const SkyPalette& pal) {
    for (int i = 0; i < 6; i++) {
        int bw = 70 + ((i * 23 + 11) % 70);
        float drift = (float)now * 0.001f * ((i & 1) ? 3.0f : -2.2f) +
                      (float)i * 37.0f;
        float span = (float)(SKY_W + 80);
        float pos = fmodf(drift, span);
        if (pos < 0) pos += span;
        int x = -40 + (int)pos;
        int y = 32 + (i % 4) * 8;
        fillRectClip(x, y, bw, (i & 1) ? 4 : 6,
                     (i % 3 == 0) ? pal.fogLight : pal.fogBand);
    }
}

static void drawLightning(uint32_t now, const SkyPalette& pal) {
    uint32_t slot = now / 6500UL;
    uint32_t h = slot * 2654435761u;
    if ((h & 7u) != 0) return;
    uint32_t ph = now % 6500UL;
    if (!(ph < 110UL || (ph > 190UL && ph < 280UL))) return;
    int baseX = 18 + (int)((h >> 8) % 100);
    int baseY = 30;
    int x = baseX, y = baseY;
    for (int k = 0; k < 5; k++) {
        int nx = baseX + (((k & 1) ? -1 : 1) * (4 + (int)((h >> (k * 3)) & 7)));
        int ny = baseY + (k + 1) * 7;
        wLine(x, y, nx, ny, pal.lightning);
        wLine(x + 1, y, nx + 1, ny, pal.lightning);
        x = nx;
        y = ny;
    }
}

static void drawShootingStar(uint32_t now) {
    uint32_t slot = now / 11000UL;
    uint32_t h = slot * 2246822519u;
    if ((h & 3u) != 0) return;
    uint32_t ph = now % 11000UL;
    if (ph >= 500UL) return;
    float t = (float)ph / 500.0f;
    int sx = 12 + (int)((h >> 8) % 60);
    int sy = 8 + (int)((h >> 16) % 10);
    int x = sx + (int)(t * 22.0f);
    int y = sy + (int)(t * 10.0f);
    wLine(x - 10, y - 4, x, y, S_STAR_BRIGHT);
    wLine(x - 10, y - 3, x, y + 1, S_STAR_COOL);
}

static void drawWindowScene(uint32_t now) {
    if (!skyCanvas) {
        skyCanvas = new Arduino_Canvas(SKY_W, SKY_H, nullptr);
        if (skyCanvas && skyCanvas->begin()) {
            skyCanvasReady = true;
        } else {
            if (skyCanvas) {
                delete skyCanvas;
                skyCanvas = nullptr;
            }
            skyCanvasReady = false;
            Serial.println("[scene] window canvas allocation failed");
        }
    }
    bool useCanvas = skyCanvasReady && skyCanvas;
    skyTgt = useCanvas ? (Arduino_GFX*)skyCanvas : tft();
    skyOX = useCanvas ? 0 : SKY_X;
    skyOY = useCanvas ? 0 : SKY_Y;

    SkyPalette pal;
    buildSkyPalette(scenePeriod, sceneCond, pal);

    static const int cuts[5] = {0, 16, 32, 49, 66};
    for (int i = 0; i < 4; i++) {
        int y0 = cuts[i], y1 = cuts[i + 1];
        if (y1 > y0) wRect(0, y0, SKY_W, y1 - y0, pal.sky[i]);
    }

    if (pal.showStars) drawStars(now, pal);
    if (pal.showMoon) {
        wCircle(121, 15, 9, pal.moon);
        wCircle(124, 12, 2, pal.moonShade);
        wCircle(117, 18, 1, pal.moonShade);
    }
    if (pal.showSun) drawSun(now, pal);
    if (pal.showStars && scenePeriod == PERIOD_NIGHT) drawShootingStar(now);

    for (int i = 0; i < pal.cloudCount; i++) {
        float span = (float)(SKY_W + 60);
        float drift = (float)now * 0.001f * pal.cloudSpeed +
                      (float)i * 53.0f + (float)(i * i) * 17.0f;
        float pos = fmodf(drift, span);
        if (pos < 0) pos += span;
        int cx = -30 + (int)pos;
        int cy = 14 + i * 13;
        drawCloud(cx, cy, pal);
    }

    // hills
    wTriangle(0, 65, 40, 51, 83, 65, pal.hillFar);
    wTriangle(60, 65, 112, 49, 147, 65, pal.hillNear);
    if (pal.snowCaps) {
        wTriangle(31, 56, 40, 51, 49, 56, pal.snowCap);
        wTriangle(103, 54, 112, 49, 121, 54, pal.snowCap);
    }
    wRect(22, 57, 2, 2, S_WARM_LIGHT);
    wRect(92, 53, 2, 2, S_WARM_LIGHT);
    wRect(102, 59, 1, 1, S_WARM_LIGHT);

    if (pal.showRain) drawRain(now, pal);
    if (pal.showSnow) drawSnow(now, pal);
    if (pal.showFog) drawFog(now, pal);
    if (pal.showLightning) drawLightning(now, pal);

    // mullions / crossbars over the sky
    wRect(72, 0, 5, SKY_H, S_FRAME);
    wRect(0, 30, SKY_W, 4, S_FRAME);
    wRect(73, 0, 1, SKY_H, S_FRAME_HI);

    if (useCanvas)
        displayBlitRGB565(SKY_X, SKY_Y, skyCanvas->getFramebuffer(), SKY_W,
                          SKY_H);
}

static void drawSceneFooter() {
    Arduino_GFX* g = tft();
    g->fillRect(146, 212, 174, 18, S_FLOOR);
    if (sceneNextText.length() == 0) return;
    String s = sceneNextText;
    if (s.indexOf("under a minute") >= 0)
        s = "Next thought in <1 min";
    s.toUpperCase();
    if (s.length() > 24) s = s.substring(0, 24);
    int w = (int)s.length() * 6;
    int x = 146 + (174 - w) / 2;
    if (x < 148) x = 148;
    g->setTextSize(1);
    g->setTextColor(RGB565(255, 220, 90));
    g->setCursor(x, 217);
    g->print(s);
    g->setTextSize(2);
    sceneFooterLast = sceneNextText;
    sceneFooterDirty = false;
}

static void drawMug(uint32_t now) {
    Arduino_GFX* g = tft();
    redrawBackdrop(MUG_X0, MUG_Y0, MUG_W, MUG_H);

    // handle, then body
    g->drawCircle(133, 201, 4, S_MUG_OUT);
    g->drawCircle(133, 201, 3, S_MUG_OUT);
    g->fillRoundRect(118, 194, 14, 14, 3, S_MUG_OUT);
    g->fillRoundRect(119, 195, 12, 12, 2, S_MUG);
    g->drawFastHLine(120, 196, 10, S_MUG_SH);
    g->fillRect(128, 202, 2, 4, S_MUG_SH);

    // steam wisps
    for (int i = 0; i < 2; i++) {
        int sx = 122 + i * 6;
        for (int k = 0; k < 3; k++) {
            int sy = 190 - k * 5;
            int off = (int)(sinf((float)now * 0.0022f + i * 1.7f +
                                 k * 0.7f) *
                            2.0f);
            g->fillRect(sx + off, sy, 1, 3,
                        k == 0 ? S_STEAM_DIM : S_STEAM);
        }
    }
}

// ---- Mote character --------------------------------------------------------
static void drawMouth(Arduino_GFX* g, uint32_t now, bool talking, int bob) {
    const int cx = MOTE_CX;
    const int mouthY = 146 + bob + 24;
    if (talking) {
        int m = (int)((now / 85) % 4);
        int mh = (m == 0) ? 2 : (m == 1) ? 5 : (m == 2) ? 3 : 5;
        g->fillRoundRect(cx - 4, mouthY - mh / 2 + 1, 8, mh, 2,
                         sceneAccent);
    } else {
        g->fillRoundRect(cx - 3, mouthY, 6, 2, 1, sceneAccent);
    }
}

// Only the mouth area inside the visor, so talking does not repaint the body.
static void drawMouthPatch(uint32_t now, bool talking, int bob) {
    Arduino_GFX* g = tft();
    g->fillRect(MOTE_CX - 7, 146 + bob + 21, 14, 8, S_VISOR);
    drawMouth(g, now, talking, bob);
}

static void drawMote(Arduino_GFX* g, uint32_t now, bool talking, bool blink,
                     int bob) {
    const int cx = MOTE_CX;
    const int bodyTop = 146 + bob;

    // antenna
    g->fillRect(cx - 1, 143 + bob, 3, 6, S_MOTE_OUT);
    g->fillCircle(cx, 139 + bob, 5, S_MOTE_OUT);
    g->fillCircle(cx, 139 + bob, 4, sceneAccent);
    g->fillRect(cx - 1, 137 + bob, 2, 2, 0xFFFF);

    // feet (stay planted while the body breathes)
    g->fillRoundRect(cx - 19, 199, 15, 9, 4, S_MOTE_OUT);
    g->fillRoundRect(cx + 4, 199, 15, 9, 4, S_MOTE_OUT);
    g->fillRoundRect(cx - 17, 200, 11, 6, 3, S_MOTE_SHADE);
    g->fillRoundRect(cx + 6, 200, 11, 6, 3, S_MOTE_SHADE);

    // arms behind the body
    g->fillRoundRect(cx - 30, bodyTop + 20, 10, 22, 5, S_MOTE_OUT);
    g->fillRoundRect(cx - 28, bodyTop + 22, 6, 18, 3, S_MOTE_BODY);
    g->fillRoundRect(cx + 20, bodyTop + 20, 10, 22, 5, S_MOTE_OUT);
    g->fillRoundRect(cx + 22, bodyTop + 22, 6, 18, 3, S_MOTE_BODY);

    // body
    g->fillRoundRect(cx - 24, bodyTop, 48, 54, 18, S_MOTE_OUT);
    g->fillRoundRect(cx - 21, bodyTop + 3, 42, 48, 15, S_MOTE_BODY);
    g->fillRoundRect(cx - 15, bodyTop + 34, 30, 13, 6, S_MOTE_SHADE);

    // visor face
    g->fillRoundRect(cx - 17, bodyTop + 8, 34, 22, 8, S_VISOR);
    g->drawRoundRect(cx - 17, bodyTop + 8, 34, 22, 8, S_VISOR_BORDER);

    const int eyeY = bodyTop + 17;
    if (blink) {
        g->fillRoundRect(cx - 13, eyeY - 1, 8, 3, 1, sceneAccent);
        g->fillRoundRect(cx + 5, eyeY - 1, 8, 3, 1, sceneAccent);
    } else {
        g->fillRoundRect(cx - 12, eyeY - 3, 7, 7, 3, sceneAccent);
        g->fillRoundRect(cx + 5, eyeY - 3, 7, 7, 3, sceneAccent);
        g->fillRect(cx - 10, eyeY - 2, 2, 2, 0xFFFF);
        g->fillRect(cx + 7, eyeY - 2, 2, 2, 0xFFFF);
    }
    drawMouth(g, now, talking, bob);
}

// ---- antenna radio-wave indicator (presence/CSI running) -------------------
static void clearAntennaWaves() {
    if (!sceneWaveDrawn) return;
    tft()->fillRect(84, 122, 26, 24, S_WALL);
    sceneWaveDrawn = false;
}

static void drawAntennaWaves(uint32_t now, int bob) {
    if (!scenePresenceSignal) {
        clearAntennaWaves();
        return;
    }
    tft()->fillRect(84, 122, 26, 24, S_WALL);
    int cx = MOTE_CX, cy = 139 + bob;
    uint32_t step = (now / 130UL) % 12UL;
    for (int k = 0; k < 3; k++) {
        int r = 8 + (int)((step + k * 4UL) % 12UL);
        // Partial arc up and to the right of the antenna, away from the face.
        static float lastDeg = -999.0f;
        static int px = 0, py = 0;
        lastDeg = -999.0f;
        for (int i = 0; i <= 6; i++) {
            float deg = -38.0f + i * (36.0f / 6.0f);
            float a = deg * 3.14159265f / 180.0f;
            int x = cx + (int)(cosf(a) * (float)r);
            int y = cy + (int)(sinf(a) * (float)r);
            if (i > 0) tft()->drawLine(px, py, x, y, sceneAccent);
            px = x;
            py = y;
            lastDeg = deg;
        }
    }
    sceneWaveDrawn = true;
}

static void updateCharacter(uint32_t now) {
    if (now >= nextBlinkAt) {
        blinkUntil = now + 130;
        nextBlinkAt = now + 2200 + (esp_random() % 2600);
    }
    bool blink = now < blinkUntil;
    bool talking = (scenePhase == SC_TYPING);
    int bob = (sinf((float)now * 0.0030f) > 0.55f) ? 1 : 0;
    int mouthFrame = talking ? (int)((now / 85) % 4) : -1;

    if (blink != lastMoteBlink || bob != lastMoteBob) {
        lastMoteBlink = blink;
        lastMoteBob = bob;
        lastMouthFrame = mouthFrame;
        redrawBackdrop(MOTE_X0, MOTE_Y0, MOTE_W, MOTE_H);
        drawMote(tft(), now, talking, blink, bob);
        if (scenePresenceSignal) {
            lastWaveDraw = now;
            drawAntennaWaves(now, bob);
        } else {
            clearAntennaWaves();
        }
        return;
    }
    if (mouthFrame != lastMouthFrame) {
        lastMouthFrame = mouthFrame;
        drawMouthPatch(now, talking, bob);
    }
}

// ---- speech bubble ---------------------------------------------------------
static int bubbleHeight() {
    int n = sceneLineCount > 0 ? sceneLineCount : 1;
    return 14 + n * BUBBLE_LINE_H;
}

static void clearBubbleArea() {
    Arduino_GFX* g = tft();
    // Window top is y=114, so this safe rectangle stays above it.
    g->fillRect(10, SCENE_Y, 300, 86, S_WALL);
    g->fillRect(60, SCENE_Y, 36, 90, S_WALL);
}

static void drawBubbleBox(bool withTail) {
    Arduino_GFX* g = tft();
    int bh = bubbleHeight();
    int bx = BUBBLE_X, by = BUBBLE_Y, bw = BUBBLE_W;

    g->fillRoundRect(bx + 2, by + 2, bw, bh, 8, S_PAPER_SH);
    g->fillRoundRect(bx, by, bw, bh, 8, S_PAPER);
    g->drawRoundRect(bx, by, bw, bh, 8, S_INK);

    if (withTail) {
        int yb = by + bh;
        g->fillTriangle(BUBBLE_TAIL_X - 8, yb - 1, BUBBLE_TAIL_X + 8, yb - 1,
                        BUBBLE_TAIL_X, yb + 10, S_INK);
        g->fillTriangle(BUBBLE_TAIL_X - 5, yb - 1, BUBBLE_TAIL_X + 5, yb - 1,
                        BUBBLE_TAIL_X, yb + 6, S_PAPER);
        g->fillRect(BUBBLE_TAIL_X - 5, yb - 1, 11, 4, S_PAPER);
    }
}

static void drawBubblePop(uint32_t elapsed) {
    Arduino_GFX* g = tft();
    int bh = bubbleHeight();
    float u = (float)elapsed / (float)BUBBLE_POP_MS;
    if (u > 1.0f) u = 1.0f;
    float k = (u < 0.75f) ? (u / 0.75f) * 1.12f
                          : 1.12f - 0.12f * ((u - 0.75f) / 0.25f);
    int pw = (int)(BUBBLE_W * k);
    int ph = (int)(bh * k);
    if (pw < 8) pw = 8;
    if (ph < 6) ph = 6;
    int px = BUBBLE_X + (BUBBLE_W - pw) / 2;
    int py = BUBBLE_Y + (bh - ph) / 2;
    if (py < BUBBLE_Y) py = BUBBLE_Y;
    if (px < 4) px = 4;
    g->fillRoundRect(px, py, pw, ph, 6, S_PAPER);
    g->drawRoundRect(px, py, pw, ph, 6, S_INK);
}

static bool locateChunkChar(int index, int& line, int& col) {
    for (uint8_t i = 0; i < sceneLineCount; i++) {
        int n = sceneLines[i].length();
        if (index < n) {
            line = i;
            col = index;
            return true;
        }
        index -= n;
    }
    return false;
}

static void drawChunkChar(int index) {
    int line = 0, col = 0;
    if (!locateChunkChar(index, line, col)) return;
    char c = sceneLines[line].charAt(col);
    if (c == ' ') return;
    Arduino_GFX* g = tft();
    int x = BUBBLE_X + BUBBLE_PAD + col * 12;
    int y = BUBBLE_Y + BUBBLE_PAD + line * BUBBLE_LINE_H;
    g->fillRect(x, y, 12, 16, S_PAPER);
    g->setTextSize(2);
    g->setTextColor(S_INK);
    g->setCursor(x, y);
    char b[2] = {c, '\0'};
    g->print(b);
}

static void drawAllChunkChars() {
    for (int i = 0; i < sceneChunkChars; i++) drawChunkChar(i);
}

static uint32_t revealDelay(char c) {
    if (c == '.' || c == '!' || c == '?') return 110;
    if (c == ',' || c == ';' || c == ':') return 65;
    return 32;
}

static uint32_t chunkHoldMs() {
    if (!sceneAnimate || !sceneTypewriter) {
        uint32_t ms = 3500 + (uint32_t)sceneChunkChars * 35;
        return ms > 7000 ? 7000 : ms;
    }
    uint32_t ms = 1200 + (uint32_t)sceneChunkChars * 18;
    return ms > 2800 ? 2800 : ms;
}

// Pulls the next <= 3-line chunk from sceneThought starting at scenePos.
static void buildChunk() {
    sceneLineCount = 0;
    sceneChunkChars = 0;
    int len = sceneThought.length();
    int pos = scenePos;
    while (pos < len && sceneThought.charAt(pos) == ' ') pos++;
    if (pos >= len) {
        scenePos = len;
        return;
    }
    int start = pos;
    int lineStart[BUBBLE_MAX_LINES];
    int lineEnd[BUBBLE_MAX_LINES];
    int n = 0;

    for (int l = 0; l < BUBBLE_MAX_LINES && pos < len; l++) {
        while (pos < len && sceneThought.charAt(pos) == ' ') pos++;
        if (pos >= len) break;
        int end;
        if (len - pos <= BUBBLE_MAX_CHARS) {
            end = len;
        } else {
            end = pos + BUBBLE_MAX_CHARS;
            int sp = -1;
            for (int k = end - 1; k > pos; k--) {
                if (sceneThought.charAt(k) == ' ') {
                    sp = k;
                    break;
                }
            }
            if (sp > pos) end = sp;
        }
        lineStart[n] = pos;
        lineEnd[n] = end;
        n++;
        pos = end;
        if (pos < len && sceneThought.charAt(pos) == ' ') pos++;
    }

    int endCut = n > 0 ? lineEnd[n - 1] : start;
    if (n > 0 && endCut < len) {
        int minIdx = imax(start + 20, lineStart[n - 1]);
        for (int idx = endCut - 1; idx >= minIdx; idx--) {
            char c = sceneThought.charAt(idx);
            if ((c == '.' || c == '!' || c == '?') &&
                (idx + 1 >= len || sceneThought.charAt(idx + 1) == ' ')) {
                endCut = idx + 1;
                break;
            }
        }
    }

    int nextPos = endCut;
    while (nextPos < len && sceneThought.charAt(nextPos) == ' ') nextPos++;
    scenePos = nextPos;

    String chunk = sceneThought.substring(start, endCut);
    chunk.trim();
    int cp = 0, clen = chunk.length();
    for (int l = 0; l < BUBBLE_MAX_LINES && cp < clen; l++) {
        while (cp < clen && chunk.charAt(cp) == ' ') cp++;
        if (cp >= clen) break;
        int end;
        if (clen - cp <= BUBBLE_MAX_CHARS) {
            end = clen;
        } else {
            end = cp + BUBBLE_MAX_CHARS;
            int sp = -1;
            for (int k = end - 1; k > cp; k--) {
                if (chunk.charAt(k) == ' ') {
                    sp = k;
                    break;
                }
            }
            if (sp > cp) end = sp;
        }
        String s = chunk.substring(cp, end);
        s.trim();
        if (s.length()) {
            sceneLines[sceneLineCount++] = s;
            sceneChunkChars += s.length();
        }
        cp = end;
    }
    if (sceneLineCount == 0) {
        scenePos = len;
    }
}

static void finishChunkReveal(uint32_t now) {
    if (scenePos >= sceneThought.length()) {
        scenePhase = SC_FINAL;
        uint32_t hold = 3500 + (uint32_t)sceneThought.length() * 25;
        if (hold > 9000) hold = 9000;
        sceneFinalHoldUntil = now + hold;
    } else {
        scenePhase = SC_HOLD;
        sceneHoldUntil = now + chunkHoldMs();
    }
}

static void beginChunk(uint32_t now) {
    clearBubbleArea();
    if (!sceneAnimate) {
        drawBubbleBox(true);
        drawAllChunkChars();
        finishChunkReveal(now);
        return;
    }
    scenePhase = SC_POP;
    scenePopStart = now;
    sceneReveal = 0;
    drawBubblePop(0);
}

static void updateSpeech(uint32_t now) {
    switch (scenePhase) {
        case SC_POP: {
            uint32_t elapsed = now - scenePopStart;
            if (elapsed >= (uint32_t)BUBBLE_POP_MS) {
                clearBubbleArea();
                drawBubbleBox(true);
                sceneReveal = 0;
                if (!sceneTypewriter) {
                    drawAllChunkChars();
                    finishChunkReveal(now);
                } else {
                    scenePhase = SC_TYPING;
                    sceneNextReveal = now;
                }
            } else {
                clearBubbleArea();
                drawBubblePop(elapsed);
            }
            break;
        }
        case SC_TYPING:
            if (now >= sceneNextReveal) {
                if (sceneReveal < sceneChunkChars) {
                    int idx = sceneReveal;
                    sceneReveal++;
                    drawChunkChar(idx);
                    char c = ' ';
                    int line = 0, col = 0;
                    if (locateChunkChar(idx, line, col))
                        c = sceneLines[line].charAt(col);
                    sceneNextReveal = now + revealDelay(c);
                    if (sceneReveal >= sceneChunkChars)
                        finishChunkReveal(now);
                } else {
                    finishChunkReveal(now);
                }
            }
            break;
        case SC_HOLD:
            if (now >= sceneHoldUntil) {
                if (scenePos < sceneThought.length()) {
                    buildChunk();
                    beginChunk(now);
                } else {
                    finishChunkReveal(now);
                }
            }
            break;
        case SC_FINAL:
            if (now >= sceneFinalHoldUntil) {
                if (sceneOneShot) {
                    if (!sceneDueSignaled) {
                        sceneDue = true;
                        sceneDueSignaled = true;
                    }
                } else {
                    // Replay from the top after the final pause, like Modes 2-5.
                    scenePos = 0;
                    buildChunk();
                    sceneAnimate = true;
                    beginChunk(now);
                }
            }
            break;
        default:
            break;
    }
}

// ---- static room / window --------------------------------------------------
static void drawSceneBackground(uint32_t now) {
    Arduino_GFX* g = tft();

    g->fillRect(0, SCENE_Y, SCREEN_W, SCENE_H, S_WALL);
    g->fillRect(0, 202, SCREEN_W, 6, S_BASE);
    g->fillRect(0, 208, SCREEN_W, SCREEN_H - 208, S_FLOOR);

    // window frame and glass
    g->fillRoundRect(S_WIN_X, S_WIN_Y, S_WIN_W, S_WIN_H, 3, S_FRAME);
    drawWindowScene(now);

    // sill
    g->fillRect(138, 190, 180, 6, S_FRAME_HI);
    g->fillRect(138, 196, 180, 2, S_FRAME);

    // desk
    g->fillRect(8, 208, 138, 1, S_DESK_EDGE);
    g->fillRect(8, 209, 138, 5, S_DESK_TOP);
    g->fillRect(8, 214, 138, 6, S_DESK_FRONT);
    g->fillRect(14, 220, 8, 20, S_DESK_FRONT);
    g->fillRect(130, 220, 8, 20, S_DESK_FRONT);

    drawMug(now);
    drawMote(g, now, false, false, 0);
    if (scenePresenceSignal) {
        lastWaveDraw = now;
        drawAntennaWaves(now, 0);
    }
    g->setTextSize(2);
    drawSceneFooter();
}

// ---- public API ------------------------------------------------------------
void sceneStart(const String& text, const String& mood, uint32_t now,
                bool animate, bool typewriter) {
    sceneActive = true;
    scenePeriod = skyPeriodNow();
    sceneWindowDirty = false;
    sceneAnimate = animate;
    sceneTypewriter = typewriter;
    sceneAccent = displayMoodColor(mood);

    // Normalize whitespace so wrapping and chunk positions are simple.
    String norm;
    norm.reserve(text.length() + 1);
    bool lastSpace = true;
    for (int i = 0; i < text.length(); i++) {
        char c = text.charAt(i);
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        if (c == ' ') {
            if (!lastSpace && norm.length()) {
                norm += ' ';
                lastSpace = true;
            }
        } else {
            norm += c;
            lastSpace = false;
        }
    }
    norm.trim();
    if (norm.length() == 0)
        norm = "I am here. The night is quiet outside the window.";
    sceneThought = norm;

    scenePos = 0;
    sceneReveal = 0;
    sceneLineCount = 0;
    sceneChunkChars = 0;
    scenePhase = SC_IDLE;
    sceneDue = false;
    sceneDueSignaled = false;

    nextBlinkAt = now + 1800 + (esp_random() % 2200);
    blinkUntil = 0;
    lastMoteBob = 0;
    lastMoteBlink = false;
    lastMouthFrame = -1;
    lastWindowDraw = now;
    lastSkyCheck = now;
    lastMugDraw = now;
    sceneWaveDrawn = false;
    lastWaveDraw = now;

    drawSceneBackground(now);

    buildChunk();
    beginChunk(now);
}

void sceneUpdate(uint32_t now) {
    if (!sceneActive) return;
    updateSpeech(now);
    updateCharacter(now);
    if (now - lastSkyCheck >= 15000UL) {
        lastSkyCheck = now;
        uint8_t p = skyPeriodNow();
        if (p != scenePeriod) {
            scenePeriod = p;
            sceneWindowDirty = true;
        }
    }
    if (sceneWindowDirty || now - lastWindowDraw >= 220UL) {
        sceneWindowDirty = false;
        lastWindowDraw = now;
        drawWindowScene(now);
    }
    if (now - lastMugDraw >= 170) {
        lastMugDraw = now;
        drawMug(now);
    }
    if (sceneFooterDirty || sceneNextText != sceneFooterLast) {
        drawSceneFooter();
    }
    if (scenePresenceSignal || sceneWaveDrawn) {
        if (lastWaveDraw == 0 || now - lastWaveDraw >= 140UL) {
            lastWaveDraw = now;
            drawAntennaWaves(now, lastMoteBob);
        }
    }
}

void sceneStop() {
    sceneActive = false;
    scenePhase = SC_IDLE;
    sceneThought = "";
    scenePos = 0;
    sceneLineCount = 0;
    sceneChunkChars = 0;
    sceneReveal = 0;
    sceneDue = false;
    sceneDueSignaled = false;
}

void sceneReleaseCanvas() {
    sceneStop();
    if (skyCanvas) {
        delete skyCanvas;
        skyCanvas = nullptr;
    }
    skyCanvasReady = false;
    skyTgt = nullptr;
}

bool sceneTypingActive() {
    if (!sceneActive) return false;
    return scenePhase == SC_POP || scenePhase == SC_TYPING;
}

// Called by display.cpp whenever NWS weather data is refreshed.
void sceneSetWeather(bool valid, const String& kind) {
    uint8_t c = skyCondFromKind(valid, kind);
    if (c != sceneCond) {
        sceneCond = c;
        sceneWindowDirty = true;
    }
}

void sceneSetNextThoughtText(const String& text) {
    if (text == sceneNextText) return;
    sceneNextText = text;
    sceneFooterDirty = true;
}

void sceneSetPresenceSignal(bool on) {
    if (on == scenePresenceSignal) return;
    scenePresenceSignal = on;
    lastWaveDraw = 0;
    if (!on && sceneActive) clearAntennaWaves();
}

void sceneSetOneShot(bool on) { sceneOneShot = on; }

bool sceneTakePlaybackDue() {
    if (!sceneDue) return false;
    sceneDue = false;
    return true;
}
