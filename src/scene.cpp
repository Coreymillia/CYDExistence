#include "scene.h"
#include "config.h"
#include "display.h"
#include <Arduino_GFX_Library.h>
#include <math.h>
#include <string.h>

// ---- palette ---------------------------------------------------------------
static const uint16_t S_WALL = RGB565(22, 20, 36);
static const uint16_t S_BASE = RGB565(44, 38, 58);
static const uint16_t S_FLOOR = RGB565(26, 22, 34);
static const uint16_t S_FRAME = RGB565(78, 62, 68);
static const uint16_t S_FRAME_HI = RGB565(112, 92, 88);
static const uint16_t S_SKY0 = RGB565(8, 14, 36);
static const uint16_t S_SKY1 = RGB565(12, 22, 50);
static const uint16_t S_SKY2 = RGB565(22, 36, 70);
static const uint16_t S_SKY3 = RGB565(34, 46, 80);
static const uint16_t S_HILL_FAR = RGB565(14, 18, 30);
static const uint16_t S_HILL_NEAR = RGB565(12, 14, 24);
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

static uint32_t lastStarDraw = 0;
static uint32_t lastMugDraw = 0;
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
static void drawSkyArea(int x, int y, int w, int h) {
    Arduino_GFX* g = tft();
    int y0 = imax(y, SKY_Y);
    int y1 = imin(y + h, SKY_Y + SKY_H);
    if (y1 <= y0) return;
    static const int cuts[5] = {SKY_Y, SKY_Y1, SKY_Y2, SKY_Y3, SKY_Y4};
    static const uint16_t cols[4] = {S_SKY0, S_SKY1, S_SKY2, S_SKY3};
    for (int i = 0; i < 4; i++) {
        int a = imax(y0, cuts[i]);
        int b = imin(y1, cuts[i + 1]);
        if (b > a) g->fillRect(x, a, w, b - a, cols[i]);
    }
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
    {162, 123, 1, 0.7f, 0.2f, 0}, {178, 136, 2, 1.1f, 1.4f, 1},
    {196, 126, 1, 0.9f, 2.7f, 0}, {214, 141, 2, 1.4f, 0.9f, 2},
    {169, 142, 1, 1.2f, 3.1f, 1}, {238, 123, 2, 1.0f, 4.0f, 0},
    {249, 139, 1, 0.8f, 5.2f, 2}, {294, 123, 1, 0.6f, 1.8f, 1},
    {166, 158, 1, 1.3f, 2.2f, 1}, {184, 164, 2, 1.1f, 0.4f, 0},
    {242, 158, 1, 1.0f, 3.7f, 2},
};
static const int STAR_COUNT = sizeof(STARS) / sizeof(STARS[0]);

static void drawStars(uint32_t now) {
    Arduino_GFX* g = tft();
    for (int i = 0; i < STAR_COUNT; i++) {
        const StarDef& s = STARS[i];
        // Clear a small patch of sky around the star.
        drawSkyArea(s.x - 2, s.y - 2, 6, 6);
        float v = sinf((float)now * 0.001f * s.speed + s.phase);
        if (v <= -0.55f) continue;
        uint16_t c = (v > 0.55f)
                         ? S_STAR_BRIGHT
                         : (s.tint == 1 ? S_STAR_WARM
                                        : (s.tint == 2 ? S_STAR_COOL
                                                       : S_STAR_COOL));
        int sz = (s.big && v > 0.1f) ? 2 : 1;
        g->fillRect(s.x, s.y, sz, sz, c);
        if (s.big && v > 0.8f) {
            g->fillRect(s.x - 1, s.y, 1, 1, c);
            g->fillRect(s.x + sz, s.y, 1, 1, c);
            g->fillRect(s.x, s.y - 1, 1, 1, c);
            g->fillRect(s.x, s.y + sz, 1, 1, c);
        }
    }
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
    drawSkyArea(SKY_X, SKY_Y, SKY_W, SKY_H);

    // distant hills
    g->fillTriangle(155, 185, 195, 171, 238, 185, S_HILL_FAR);
    g->fillTriangle(215, 185, 267, 169, 303, 185, S_HILL_NEAR);
    // a couple of tiny far-away lights
    g->fillRect(177, 177, 2, 2, S_WARM_LIGHT);
    g->fillRect(247, 173, 2, 2, S_WARM_LIGHT);
    g->fillRect(257, 179, 1, 1, S_WARM_LIGHT);

    // moon
    g->fillCircle(276, 134, 9, S_MOON);
    g->fillCircle(279, 131, 2, S_MOON_SH);
    g->fillCircle(272, 137, 1, S_MOON_SH);

    drawStars(now);

    // mullions / crossbars over the sky
    g->fillRect(227, SKY_Y, 5, SKY_H, S_FRAME);
    g->fillRect(SKY_X, 149, SKY_W, 4, S_FRAME);
    g->fillRect(228, SKY_Y, 1, SKY_H, S_FRAME_HI);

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
    g->setTextSize(2);
}

// ---- public API ------------------------------------------------------------
void sceneStart(const String& text, const String& mood, uint32_t now,
                bool animate, bool typewriter) {
    sceneActive = true;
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
    lastStarDraw = now;
    lastMugDraw = now;

    drawSceneBackground(now);

    buildChunk();
    beginChunk(now);
}

void sceneUpdate(uint32_t now) {
    if (!sceneActive) return;
    updateSpeech(now);
    updateCharacter(now);
    if (now - lastStarDraw >= 190) {
        lastStarDraw = now;
        drawStars(now);
    }
    if (now - lastMugDraw >= 170) {
        lastMugDraw = now;
        drawMug(now);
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

bool sceneTypingActive() {
    if (!sceneActive) return false;
    return scenePhase == SC_POP || scenePhase == SC_TYPING;
}

void sceneSetOneShot(bool on) { sceneOneShot = on; }

bool sceneTakePlaybackDue() {
    if (!sceneDue) return false;
    sceneDue = false;
    return true;
}
