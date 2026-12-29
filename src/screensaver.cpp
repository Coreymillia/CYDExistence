#include "screensaver.h"
#include "display.h"
#include "config.h"
#include <Arduino_GFX_Library.h>
#include <math.h>

static Arduino_GFX* G = nullptr;
static const int TOP = HEADER_H;
static const int CH = SCREEN_H - HEADER_H;

static inline int Y(int y) { return TOP + y; }
static inline float rndf() {
    return (float)(esp_random() & 0x00FFFFFFu) / 16777216.0f;
}
static inline int rndi(int n) {
    if (n <= 0) return 0;
    return (int)(esp_random() % (uint32_t)n);
}
static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

int saverCount() { return SAVER_COUNT; }

const char* saverName(int id) {
    static const char* NAMES[SAVER_COUNT] = {
        "DEEP STARS", "GALAXY", "SONAR", "SPOTLIGHT",
        "GEARS", "WORMHOLE", "TOASTERS"
    };
    if (id < 0 || id >= SAVER_COUNT) return "";
    return NAMES[id];
}

bool saverIsCalm(int id) {
    return id >= SAVER_DEEPSTARS && id <= SAVER_GEARS;
}

// ---- 1. Deep stars ---------------------------------------------------------
static void drawDeepStars(uint32_t elapsedMs, bool reset) {
    static float px[70], py[70], pz[70], pb[70];
    static float lastT = 0, nextShoot = 0, shootStart = -10;
    static int shootX = 0, shootY = 0;
    float t = elapsedMs * 0.001f;
    float dt = reset ? 0.016f : (t - lastT);
    if (dt < 0 || dt > 0.2f) dt = 0.016f;
    lastT = t;
    if (reset) {
        for (int i = 0; i < 70; i++) {
            px[i] = rndf() * 360.0f - 180.0f;
            py[i] = rndf() * 260.0f - 130.0f;
            pz[i] = 2.0f + rndf() * 118.0f;
            pb[i] = 0.25f + rndf() * 0.75f;
        }
        nextShoot = t + 6.0f + rndf() * 8.0f;
        shootStart = -10.0f;
    }
    G->fillRect(0, TOP, SCREEN_W, CH, G->color565(2, 3, 9));
    float cx = 160.0f, cy = (float)(TOP + 106);
    for (int i = 0; i < 70; i++) {
        pz[i] -= dt * (9.0f + 3.0f * sinf(t * 0.3f));
        if (pz[i] < 1.0f) {
            px[i] = rndf() * 360.0f - 180.0f;
            py[i] = rndf() * 260.0f - 130.0f;
            pz[i] = 80.0f + rndf() * 40.0f;
            pb[i] = 0.25f + rndf() * 0.75f;
        }
        float scale = 88.0f / pz[i];
        int x = (int)(cx + px[i] * scale);
        int y = (int)(cy + py[i] * scale);
        if (x < 0 || x >= SCREEN_W || y < TOP || y >= TOP + CH) continue;
        int b = (int)(pb[i] * (130.0f + 95.0f * (1.0f - pz[i] / 120.0f)));
        b = constrain(b, 25, 255);
        uint16_t col = G->color565(b, b, min(255, (int)(b * 1.15f)));
        int sz = (pz[i] < 18.0f) ? 2 : 1;
        G->fillRect(x, y, sz, sz, col);
    }
    if (t >= nextShoot) {
        shootStart = t;
        shootX = 20 + rndi(50);
        shootY = TOP + 12 + rndi(36);
        nextShoot = t + 8.0f + rndf() * 12.0f;
    }
    if (shootStart >= 0 && t - shootStart < 0.9f) {
        float p = (t - shootStart) / 0.9f;
        int sx = shootX + (int)(p * 230.0f);
        int sy = shootY + (int)(p * 65.0f);
        int len = 18;
        G->drawLine(sx, sy, sx - len, sy - 6, G->color565(210, 225, 255));
        G->drawLine(sx, sy, sx - len + 2, sy - 5, 0xFFFF);
    }
}

// ---- 2. Spiral galaxy ------------------------------------------------------
static const int GAL_N = 85;
static void drawGalaxy(uint32_t elapsedMs, bool reset) {
    static float gr[GAL_N], garm[GAL_N], gph[GAL_N], gb[GAL_N];
    static float bgx[28], bgy[28], bgp[28];
    float t = elapsedMs * 0.001f;
    if (reset) {
        for (int i = 0; i < GAL_N; i++) {
            gr[i] = 5.0f + powf(rndf(), 1.35f) * 86.0f;
            garm[i] = (float)rndi(4);
            gph[i] = rndf() * 6.283f;
            gb[i] = 0.35f + rndf() * 0.65f;
        }
        for (int i = 0; i < 28; i++) {
            bgx[i] = 8.0f + rndf() * (SCREEN_W - 16);
            bgy[i] = 6.0f + rndf() * (CH - 12);
            bgp[i] = rndf() * 6.283f;
        }
    }
    G->fillRect(0, TOP, SCREEN_W, CH, G->color565(1, 1, 7));
    float cx = 160.0f, cy = (float)(TOP + 106);
    G->fillCircle((int)cx, (int)cy, 17, G->color565(38, 21, 10));
    G->fillCircle((int)cx, (int)cy, 10, G->color565(88, 52, 18));
    G->fillCircle((int)cx, (int)cy, 5, G->color565(165, 112, 42));
    G->fillCircle((int)cx, (int)cy, 2, 0x0000);

    for (int i = 0; i < 28; i++) {
        float tw = 0.55f + 0.45f * sinf(t * 1.3f + bgp[i]);
        int b = (int)(tw * 110.0f);
        int x = (int)bgx[i], y = Y((int)bgy[i]);
        if (y < TOP || y >= TOP + CH) continue;
        G->fillRect(x, y, 1, 1, G->color565(b / 2, b / 2, b));
    }
    for (int i = 0; i < GAL_N; i++) {
        float r = gr[i];
        float a = garm[i] * 1.5708f + r * 0.055f + t * 0.20f;
        int x = (int)(cx + cosf(a) * r);
        int y = (int)(cy + sinf(a) * r * 0.62f);
        if (x < 0 || x >= SCREEN_W || y < TOP || y >= TOP + CH) continue;
        float ratio = r / 95.0f;
        float tw = 0.65f + 0.35f * sinf(t * 1.7f + gph[i]);
        int bright = (int)(gb[i] * tw * 230.0f);
        int rc = 150 + (int)((1.0f - ratio) * 105.0f);
        int gc = 150 + (int)(ratio * 55.0f);
        int bc = 210 + (int)(ratio * 45.0f);
        uint16_t col = G->color565(constrain(rc, 0, 255), constrain(gc, 0, 255),
                                   constrain(bc, 0, 255));
        int sz = (r < 22.0f) ? 2 : 1;
        G->fillRect(x, y, sz, sz, col);
        (void)bright;
    }
}

// ---- 3. Sonar --------------------------------------------------------------
static void drawSonar(uint32_t elapsedMs, bool reset) {
    static float tang[4], tdist[4], pulseT[4];
    float t = elapsedMs * 0.001f;
    if (reset) {
        for (int i = 0; i < 4; i++) {
            tang[i] = 0.7f + i * 1.45f + rndf() * 0.4f;
            tdist[i] = 26.0f + rndf() * 48.0f;
            pulseT[i] = -99.0f;
        }
    }
    G->fillRect(0, TOP, SCREEN_W, CH, G->color565(0, 5, 2));
    int cx = 160, cy = TOP + 106;
    for (int r = 22; r <= 85; r += 21)
        G->drawCircle(cx, cy, r, G->color565(0, 46, 12));
    G->drawFastHLine(cx - 85, cy, 170, G->color565(0, 28, 8));
    G->drawFastVLine(cx, cy - 85, 170, G->color565(0, 28, 8));

    float sweep = t * 1.25f;
    for (int k = 13; k >= 1; k--) {
        float a = sweep - k * 0.075f;
        int g = 95 - k * 6;
        if (g < 12) g = 12;
        G->drawLine(cx, cy, cx + (int)(cosf(a) * 85.0f),
                    cy + (int)(sinf(a) * 85.0f), G->color565(0, g, (int)(g * 0.35f)));
    }
    G->drawLine(cx, cy, cx + (int)(cosf(sweep) * 85.0f),
                cy + (int)(sinf(sweep) * 85.0f), G->color565(0, 235, 80));

    for (int i = 0; i < 4; i++) {
        float a = tang[i] + sinf(t * 0.08f + i) * 0.04f;
        int x = cx + (int)(cosf(a) * tdist[i]);
        int y = cy + (int)(sinf(a) * tdist[i]);
        float diff = sweep - a;
        while (diff > 3.14159f) diff -= 6.28318f;
        while (diff < -3.14159f) diff += 6.28318f;
        if (fabsf(diff) < 0.11f && t - pulseT[i] > 1.2f) pulseT[i] = t;
        if (t - pulseT[i] < 2.4f) {
            float age = t - pulseT[i];
            G->fillCircle(x, y, 3, G->color565(255, 240, 120));
            int rr = 5 + (int)(age * 10.0f);
            int g = 180 - (int)(age * 60.0f);
            if (g < 20) g = 20;
            G->drawCircle(x, y, rr, G->color565(g, g, 0));
        } else {
            G->fillRect(x - 1, y - 1, 3, 3, G->color565(0, 110, 35));
        }
    }
}

// ---- 4. Spotlight ----------------------------------------------------------
struct SpotObj { int x, y, r, cr, cg, cb; };
static const SpotObj SPOT_OBJS[5] = {
    {72, 66, 13, 190, 70, 70},
    {238, 82, 16, 70, 170, 95},
    {118, 168, 11, 80, 120, 200},
    {252, 162, 15, 190, 170, 70},
    {48, 154, 12, 170, 85, 190},
};
static void drawSpotlight(uint32_t elapsedMs, bool reset) {
    (void)reset;
    float t = elapsedMs * 0.001f;
    G->fillRect(0, TOP, SCREEN_W, CH, G->color565(3, 3, 6));
    int sx = 160 + (int)(sinf(t * 0.36f) * 104.0f);
    int sy = TOP + 106 + (int)(cosf(t * 0.27f) * 28.0f);
    int radius = 74;
    for (int r = radius; r >= 8; r -= 6) {
        float p = 1.0f - (float)r / radius;
        int rr = (int)(18 + 118 * p);
        int gg = (int)(16 + 105 * p);
        int bb = (int)(10 + 70 * p);
        G->fillCircle(sx, sy, r, G->color565(rr, gg, bb));
    }
    for (int i = 0; i < 5; i++) {
        int x = SPOT_OBJS[i].x;
        int y = TOP + SPOT_OBJS[i].y;
        float d = sqrtf((float)(x - sx) * (x - sx) + (float)(y - sy) * (y - sy));
        if (d < radius) {
            float p = 1.0f - d / radius;
            int rr = (int)(SPOT_OBJS[i].cr * (0.35f + 0.65f * p));
            int gg = (int)(SPOT_OBJS[i].cg * (0.35f + 0.65f * p));
            int bb = (int)(SPOT_OBJS[i].cb * (0.35f + 0.65f * p));
            G->fillCircle(x, y, SPOT_OBJS[i].r, G->color565(rr, gg, bb));
        } else {
            G->drawCircle(x, y, SPOT_OBJS[i].r, G->color565(26, 26, 32));
        }
    }
}

// ---- 5. Gears --------------------------------------------------------------
struct GearDef { int x, y, r, teeth; float speed; int cr, cg, cb; };
static const GearDef GEARS[5] = {
    { 92,  72, 27, 10,  0.70f, 70,  96, 122},
    {188,  88, 33, 12, -0.55f, 122, 96,  62},
    { 66, 158, 21,  8, -0.88f, 54, 104,  98},
    {238, 162, 24,  9,  0.80f, 84,  88, 120},
    {152, 154, 17,  7,  1.12f, 112, 98,  70},
};
static void drawGears(uint32_t elapsedMs, bool reset) {
    (void)reset;
    float t = elapsedMs * 0.001f;
    G->fillRect(0, TOP, SCREEN_W, CH, G->color565(5, 7, 11));
    for (int gi = 0; gi < 5; gi++) {
        const GearDef& g = GEARS[gi];
        float ang = t * g.speed;
        int cx = g.x, cy = TOP + g.y;
        uint16_t body = G->color565(g.cr, g.cg, g.cb);
        uint16_t edge = G->color565(min(255, g.cr + 65), min(255, g.cg + 65),
                                    min(255, g.cb + 65));
        G->fillCircle(cx, cy, g.r, body);
        G->drawCircle(cx, cy, g.r, edge);
        for (int k = 0; k < g.teeth; k++) {
            float a = ang + k * 6.28318f / g.teeth;
            int tx = cx + (int)(cosf(a) * (g.r + 3));
            int ty = cy + (int)(sinf(a) * (g.r + 3));
            G->fillRect(tx - 2, ty - 2, 4, 4, edge);
        }
        G->fillCircle(cx, cy, max(4, g.r / 3), G->color565(22, 26, 32));
        G->fillCircle(cx, cy, max(2, g.r / 7), edge);
    }
}

// ---- 6. Wormhole -----------------------------------------------------------
static void drawWormhole(uint32_t elapsedMs, bool reset) {
    (void)reset;
    float t = elapsedMs * 0.001f;
    G->fillRect(0, TOP, SCREEN_W, CH, 0x0000);
    float cx = 160.0f, cy = (float)(TOP + 106);
    const int RINGS = 8, SEGS = 12;
    for (int ring = 0; ring < RINGS; ring++) {
        float phase = fmodf(t * 0.24f + (float)ring / RINGS, 1.0f);
        float radius = 6.0f + phase * 82.0f;
        int rc = (int)(90 + 120 * sinf(t * 0.7f + ring * 0.5f));
        int gc = (int)(70 + 120 * phase);
        int bc = (int)(170 + 80 * phase);
        uint16_t col = G->color565(constrain(rc, 0, 255), constrain(gc, 0, 255),
                                   constrain(bc, 0, 255));
        int fx = 0, fy = 0, px = 0, py = 0;
        for (int seg = 0; seg <= SEGS; seg++) {
            float a = seg * 6.28318f / SEGS + t * 0.45f + phase * 1.6f;
            float rr = radius + 4.5f * sinf(t * 2.0f + seg * 0.8f + ring * 0.9f);
            int x = (int)(cx + cosf(a) * rr);
            int y = (int)(cy + sinf(a) * rr);
            if (seg == 0) { fx = x; fy = y; }
            else G->drawLine(px, py, x, y, col);
            px = x;
            py = y;
        }
        G->drawLine(px, py, fx, fy, col);
    }
    for (int i = 0; i < 6; i++) {
        float a = t * 2.4f + i * 1.047f;
        int r = 5 + i * 2;
        int x = (int)(cx + cosf(a) * r);
        int y = (int)(cy + sinf(a) * r);
        G->fillRect(x - 1, y - 1, 3, 3, G->color565(235, 235, 255));
    }
}

// ---- 7. Flying toasters ----------------------------------------------------
struct Toaster { float x, y, speed, phase; };
static void drawToasters(uint32_t elapsedMs, bool reset) {
    static Toaster ts[5];
    static float lastT = 0;
    float t = elapsedMs * 0.001f;
    float dt = reset ? 0.016f : (t - lastT);
    if (dt < 0 || dt > 0.2f) dt = 0.016f;
    lastT = t;
    if (reset) {
        for (int i = 0; i < 5; i++) {
            ts[i].x = SCREEN_W + 20.0f + rndf() * 120.0f;
            ts[i].y = 34.0f + rndf() * 118.0f;
            ts[i].speed = 18.0f + rndf() * 16.0f;
            ts[i].phase = rndf() * 6.283f;
        }
    }
    G->fillRect(0, TOP, SCREEN_W, CH, G->color565(7, 11, 24));
    // slow clouds
    for (int i = 0; i < 4; i++) {
        float cx = fmodf(i * 97.0f + t * (i % 2 ? 5.0f : -4.0f), 390.0f) - 35.0f;
        int cy = TOP + 24 + i * 44;
        uint16_t cc = G->color565(20, 28, 48);
        G->fillCircle((int)cx, cy, 12, cc);
        G->fillCircle((int)cx + 11, cy + 2, 9, cc);
        G->fillCircle((int)cx - 11, cy + 3, 8, cc);
    }
    uint16_t body = G->color565(190, 196, 204);
    uint16_t edge = G->color565(115, 122, 132);
    uint16_t slot = G->color565(48, 52, 60);
    for (int i = 0; i < 5; i++) {
        ts[i].x -= ts[i].speed * dt;
        if (ts[i].x < -44.0f) {
            ts[i].x = SCREEN_W + 24.0f + rndf() * 90.0f;
            ts[i].y = 34.0f + rndf() * 118.0f;
            ts[i].speed = 18.0f + rndf() * 16.0f;
        }
        float bob = sinf(t * 2.3f + ts[i].phase) * 6.0f;
        int x = (int)ts[i].x;
        int y = Y((int)(ts[i].y + bob));
        G->fillRect(x, y, 26, 17, body);
        G->drawRect(x, y, 26, 17, edge);
        G->fillRect(x + 4, y + 3, 5, 11, slot);
        G->fillRect(x + 11, y + 3, 5, 11, slot);
        G->fillRect(x + 18, y + 3, 5, 11, slot);
        G->fillCircle(x + 23, y + 5, 2, edge);
        G->fillCircle(x + 23, y + 12, 2, edge);
        int flap = (int)(sinf(t * 8.0f + ts[i].phase) * 5.0f);
        uint16_t wing = 0xFFFF;
        G->drawLine(x - 2, y + 5, x - 12, y - 3 + flap, wing);
        G->drawLine(x - 2, y + 9, x - 12, y + 3 + flap, wing);
        G->drawLine(x - 12, y - 3 + flap, x - 12, y + 3 + flap, wing);
        G->drawLine(x + 28, y + 5, x + 38, y - 3 + flap, wing);
        G->drawLine(x + 28, y + 9, x + 38, y + 3 + flap, wing);
        G->drawLine(x + 38, y - 3 + flap, x + 38, y + 3 + flap, wing);
        if (sinf(t * 2.7f + ts[i].phase) > 0.86f) {
            G->fillRect(x + 11, y - 7, 7, 5, G->color565(205, 155, 100));
            G->drawRect(x + 11, y - 7, 7, 5, G->color565(130, 85, 45));
        }
    }
}

// ---- dispatcher ------------------------------------------------------------
void saverDraw(int id, uint32_t elapsedMs, bool reset) {
    if (!G) G = displayGetGfx();
    if (!G) return;
    switch (id) {
        case SAVER_DEEPSTARS: drawDeepStars(elapsedMs, reset); break;
        case SAVER_GALAXY: drawGalaxy(elapsedMs, reset); break;
        case SAVER_SONAR: drawSonar(elapsedMs, reset); break;
        case SAVER_SPOTLIGHT: drawSpotlight(elapsedMs, reset); break;
        case SAVER_GEARS: drawGears(elapsedMs, reset); break;
        case SAVER_WORMHOLE: drawWormhole(elapsedMs, reset); break;
        case SAVER_TOASTERS: drawToasters(elapsedMs, reset); break;
        default: break;
    }
}
