// Diagnostic WiFi-CSI presence probe.
//
// Adapted for CYD-Existence from SquachWatch-CYD's HUMAN SENSING engine
// (src/sense_cyd/sense_cyd.cpp + room_sense.*, which in turn credits
// ESP32Marauder's CSI work). This is the bench-test stage: it pings the
// connected router and reports motion-model state on serial without changing
// Mode 7's behavior yet.
//
// It uses the existing WiFi station connection (no disconnect / no
// promiscuous mode), pings the router gateway with raw lwIP ICMP around 50
// times a second, captures CSI from the router's replies, locks to one frame
// shape/length, and feeds RoomSense's motion detector.

#include "presence_csi.h"
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <string.h>
#include <new>

#include "lwip/raw.h"
#include "lwip/tcpip.h"
#include "lwip/ip_addr.h"
#include "lwip/inet_chksum.h"
#include "lwip/prot/icmp.h"
#include "lwip/prot/ip4.h"

// ---- RoomSense: 50-tone router-path motion model ---------------------------
// Adapted from SquachWatch-CYD src/sense_cyd/room_sense.{h,cpp}.
class RoomSense {
public:
    static const int TONES = 50;
    static const uint8_t MOTION_LINE = 28;
    enum State : uint8_t { STARTING, LOW_DATA, EMPTY, HERE, MOVING };

    void reset(uint32_t now);
    void recal(uint32_t now);
    void add(const int8_t* iq, size_t len, int8_t rssi, uint32_t at);
    bool tick(uint32_t now);
    State state() const { return state_; }
    uint8_t score() const { return score_; }
    uint8_t percent(uint32_t now) const;
    bool learning() const { return calAt_ != 0; }
    uint16_t rate() const { return rate_; }
    int8_t rssi() const { return rssi_; }
    uint8_t trust() const;
    float motion() const { return motion_; }
    float still() const { return still_; }
    float motionFloor() const { return floorM_; }
    float stillFloor() const { return floorS_; }

private:
    static const int BLOCKS = 4, HALVES = 5;
    struct Block { float sum[TONES]; float sq; uint16_t n; };
    void closeQuarter(uint32_t now);
    void closeHalf();

    Block b_[BLOCKS];
    float last_[TONES];
    float half_[HALVES][TONES], acc_[TONES];
    float noise_, motion_, still_, floorM_, floorS_, slow_, calM_, calS_;
    uint32_t lastAt_, quarterAt_, startedAt_, calAt_, movedAt_, hereAt_;
    uint16_t pairs_, accN_, rate_, calN_, slowN_;
    uint8_t bi_, hi_, hn_, quarters_, score_, over_, hereFor_;
    int8_t rssi_;
    bool haveLast_, evenQuarter_, wild_;
    State state_;
};

namespace {
const uint32_t QUARTER_MS = 250, PAIR_MS = 8, CAL_MS = 10000;
const float LINE_M = 0.45f;
const float LINE_S = 0.035f;
const float LEAVE_S = 0.020f;
const uint32_t WALKED_MS = 60000, STAYED_MS = 15000;
const float WILD = 60;
const uint16_t PAIRS_READY = 12, SLOW_READY = 16;
}

void RoomSense::reset(uint32_t now) {
    memset(this, 0, sizeof *this);
    quarterAt_ = startedAt_ = movedAt_ = hereAt_ = now;
    rssi_ = -127;
    state_ = STARTING;
}

void RoomSense::recal(uint32_t now) {
    calAt_ = now ? now : 1;
    calM_ = calS_ = 0;
    calN_ = 0;
    slow_ = 0;
    slowN_ = 0;
}

uint8_t RoomSense::percent(uint32_t now) const {
    if (calAt_) {
        const uint32_t p = (now - calAt_) * 100 / CAL_MS;
        return p > 99 ? 99 : (uint8_t)p;
    }
    if (state_ != STARTING) return 100;
    return pairs_ >= PAIRS_READY ? 99 : (uint8_t)(pairs_ * 100 / PAIRS_READY);
}

// One reply: 64 tones, imaginary then real, 0..31 then -32..-1; use the 50
// data-bearing tones.
void RoomSense::add(const int8_t* iq, size_t len, int8_t rssi, uint32_t at) {
    float x[TONES], total = 0;
    if (!iq || len < 128) return;
    int n = 0;
    for (int s = 2; s <= 62; s++) {
        if (s > 26 && s < 38) continue;
        const int im = iq[s * 2], re = iq[s * 2 + 1];
        total += x[n++] = sqrtf((float)(re * re + im * im));
    }
    if (total < TONES) return;
    const float k = TONES / total;
    float sq = 0, diff = 0;
    for (int i = 0; i < TONES; i++) {
        x[i] *= k;
        const float d = x[i] - last_[i];
        diff += d * d;
    }
    if (haveLast_ && pairs_ >= PAIRS_READY && !wild_ && at - lastAt_ < 200 &&
        diff > noise_ * WILD) {
        wild_ = true;
        return;
    }
    wild_ = false;
    Block& b = b_[bi_];
    for (int i = 0; i < TONES; i++) {
        const float v = x[i];
        b.sum[i] += v;
        acc_[i] += v;
        last_[i] = v;
        sq += v * v;
    }
    b.sq += sq;
    b.n++;
    accN_++;
    if (haveLast_ && at - lastAt_ <= PAIR_MS) {
        if (pairs_ < 600) pairs_++;
        noise_ += (diff * 0.5f - noise_) / pairs_;
    }
    haveLast_ = true;
    lastAt_ = at;
    rssi_ = rssi;
}

bool RoomSense::tick(uint32_t now) {
    if (now - quarterAt_ < QUARTER_MS) return false;
    if (now - quarterAt_ > QUARTER_MS * 4)
        quarterAt_ = now;
    else
        quarterAt_ += QUARTER_MS;
    closeQuarter(now);
    return true;
}

void RoomSense::closeQuarter(uint32_t now) {
    uint16_t n = 0;
    float sq = 0, mean = 0;
    for (const Block& b : b_) {
        n += b.n;
        sq += b.sq;
    }
    rate_ = n;
    if (n > 1)
        for (int i = 0; i < TONES; i++) {
            float s = 0;
            for (const Block& b : b_) s += b.sum[i];
            mean += s * s;
        }
    if (quarters_ < 255) quarters_++;
    const bool ready = pairs_ >= PAIRS_READY && quarters_ >= BLOCKS,
               enough = n >= 6;
    if (ready && enough) motion_ = (sq - mean / n) / (n - 1) / noise_ - 1.0f;
    bi_ = (uint8_t)((bi_ + 1) % BLOCKS);
    memset(&b_[bi_], 0, sizeof(Block));
    evenQuarter_ = !evenQuarter_;
    if (!ready) {
        state_ = STARTING;
        score_ = 0;
        if (evenQuarter_) closeHalf();
        return;
    }
    if (!enough) {
        state_ = LOW_DATA;
        score_ = 0;
        over_ = 0;
        slowN_ = 0;
        hn_ = 0;
        if (evenQuarter_) closeHalf();
        return;
    }

    const float over = motion_ - floorM_;
    over_ = over > LINE_M ? (over_ < 9 ? over_ + 1 : 9) : 0;
    const bool moving = over_ >= 2 || (over_ && state_ == MOVING) ||
                        over > LINE_M * 4;
    if (evenQuarter_) closeHalf();

    if (calAt_) {
        calM_ += motion_;
        if (motion_ > calS_) calS_ = motion_;
        calN_++;
        if (now - calAt_ >= CAL_MS) {
            const float m = calM_ / calN_;
            floorM_ = m + (calS_ - m) * 0.5f;
            if (floorM_ < 0) floorM_ = 0;
            floorS_ = slowN_ ? slow_ : 0;
            if (floorS_ < 0) floorS_ = 0;
            calAt_ = 0;
            over_ = 0;
        }
    } else {
        const float dm = motion_ - floorM_;
        floorM_ += dm < 0 ? dm * 0.02f : (dm < 0.0002f ? dm : 0.0002f);
        if (floorM_ < 0) floorM_ = 0;
    }

    const float r = over / LINE_M;
    const float s =
        r <= 0 ? 0 : r <= 1 ? r * MOTION_LINE : MOTION_LINE + log2f(r) * (72.0f / 5.64f);
    score_ = (uint8_t)(s > 100 ? 100 : s + 0.5f);

    if (moving) {
        state_ = MOVING;
        movedAt_ = now;
        slowN_ = 0;
        slow_ = 0;
        hereFor_ = 0;
        return;
    }
    if (slowN_ < SLOW_READY) {
        if (state_ == MOVING)
            state_ = HERE;
        else if (state_ != HERE)
            state_ = EMPTY;
        return;
    }
    still_ = slow_ - floorS_;
    if (still_ > (state_ == HERE ? LEAVE_S : LINE_S) &&
        (now - movedAt_ < WALKED_MS || now - hereAt_ < STAYED_MS)) {
        if (hereFor_ < 8) hereFor_++;
        if (hereFor_ >= 8) {
            state_ = HERE;
            hereAt_ = now;
        }
    } else {
        hereFor_ = 0;
        state_ = EMPTY;
    }
}

void RoomSense::closeHalf() {
    if (accN_ < 4) {
        hn_ = 0;
    } else {
        float* h = half_[hi_];
        const float k = 1.0f / accN_;
        for (int i = 0; i < TONES; i++) h[i] = acc_[i] * k;
        if (hn_ >= HALVES - 1 && noise_ > 0) {
            const float* a = half_[(hi_ + HALVES - 1) % HALVES];
            const float* z = half_[(hi_ + 1) % HALVES];
            float near = 0, far = 0;
            for (int i = 0; i < TONES; i++) {
                const float p = h[i] - a[i], q = h[i] - z[i];
                near += p * p;
                far += q * q;
            }
            const float v = (far - near) * 0.5f / noise_;
            if (slowN_ < 1000) slowN_++;
            slow_ += (v - slow_) / (slowN_ < 30 ? slowN_ : 30);
            if (!calAt_) {
                const float d = slow_ - floorS_;
                floorS_ += d < 0 ? d * 0.01f : (d < 5e-6f ? d : 5e-6f);
                if (floorS_ < 0) floorS_ = 0;
            }
        }
        if (hn_ < HALVES) hn_++;
        hi_ = (uint8_t)((hi_ + 1) % HALVES);
    }
    memset(acc_, 0, sizeof acc_);
    accN_ = 0;
}

uint8_t RoomSense::trust() const {
    if (state_ == STARTING) return 0;
    const int r = rate_ >= 40 ? 60 : rate_ * 3 / 2,
              s = rssi_ > -70 ? 40 : rssi_ > -80 ? 25 : 10;
    return (uint8_t)(r + s);
}

// ---- CSI capture queue / shape lock ----------------------------------------
static const uint8_t QUEUE_SIZE = 32;
static const uint16_t MAX_CSI_BYTES = 128;

struct CsiSample {
    uint16_t length;
    int8_t rssi;
    uint8_t shape;
    uint16_t frameLen;
    uint32_t at;
    int8_t iq[MAX_CSI_BYTES];
};

enum {
    SHAPE_11B = 0, SHAPE_11G, SHAPE_HT20, SHAPE_HT20_STBC,
    SHAPE_HT40, SHAPE_HT40_STBC, SHAPES
};
static const char* const SHAPE_NAME[SHAPES] = {
    "11b", "11g", "HT20", "HT20-STBC", "HT40", "HT40-STBC"
};

static inline uint8_t csiShape(const wifi_pkt_rx_ctrl_t& r) {
    if (r.sig_mode == 0) return r.rate < 8 ? SHAPE_11B : SHAPE_11G;
    return (uint8_t)(SHAPE_HT20 + (r.cwb ? 2 : 0) + (r.stbc ? 1 : 0));
}

static inline uint16_t kindOf(uint8_t shape, uint16_t len) {
    return (uint16_t)((shape << 12) | (len & 0x0FFF));
}
static const uint16_t KIND_NONE = 0xFFFF;

static void kindName(uint16_t k, char* out, size_t n) {
    if (k == KIND_NONE) {
        snprintf(out, n, "none yet");
        return;
    }
    const uint8_t sh = k >> 12;
    const uint16_t len = k & 0x0FFF;
    if (len)
        snprintf(out, n, "%s %u B", sh < SHAPES ? SHAPE_NAME[sh] : "?",
                 (unsigned)len);
    else
        snprintf(out, n, "%s", sh < SHAPES ? SHAPE_NAME[sh] : "?");
}

struct KindLock {
    static const uint8_t kSlots = 8;
    uint16_t key[kSlots], n[kSlots];
    uint16_t locked;
    void reset() {
        memset(n, 0, sizeof n);
        for (uint8_t i = 0; i < kSlots; i++) key[i] = KIND_NONE;
        locked = KIND_NONE;
    }
    void note(uint16_t k) {
        uint8_t low = 0;
        for (uint8_t i = 0; i < kSlots; i++) {
            if (n[i] && key[i] == k) {
                if (n[i] < 60000) n[i]++;
                return;
            }
            if (n[i] < n[low]) low = i;
        }
        if (n[low] <= 1) {
            key[low] = k;
            n[low] = 1;
        }
    }
    bool accept(uint16_t k) const { return k == locked; }
    uint16_t countOf(uint16_t k) const {
        for (uint8_t i = 0; i < kSlots; i++)
            if (n[i] && key[i] == k) return n[i];
        return 0;
    }
    bool review() {
        int best = -1;
        for (uint8_t i = 0; i < kSlots; i++)
            if (n[i] && (key[i] >> 12) != SHAPE_11B &&
                (best < 0 || n[i] > n[best]))
                best = i;
        if (best < 0)
            for (uint8_t i = 0; i < kSlots; i++)
                if (n[i] && (best < 0 || n[i] > n[best])) best = i;
        bool moved = false;
        if (best >= 0 && key[best] != locked && n[best] >= 8) {
            const uint16_t have = locked == KIND_NONE ? 0 : countOf(locked);
            if (locked == KIND_NONE || n[best] >= 3 * have) {
                moved = locked != KIND_NONE;
                locked = key[best];
            }
        }
        for (uint8_t i = 0; i < kSlots; i++) n[i] -= n[i] / 4;
        return moved;
    }
};

// ---- engine state ----------------------------------------------------------
static volatile CsiSample* s_queue = nullptr;
static volatile uint8_t s_wr = 0, s_rd = 0;
static volatile uint32_t s_seen = 0, s_accepted = 0, s_dropped = 0;
static volatile uint32_t s_shapeOther = 0;
static uint8_t s_apMac[6];
static volatile bool s_haveAp = false;
static RoomSense* s_model = nullptr;
static KindLock s_shape;
static bool s_running = false;
static bool s_csiOn = false;
static uint32_t s_lastReadingAt = 0;
static uint32_t s_lastPrintAt = 0;
static uint32_t s_lastReviewAt = 0;
static uint32_t s_otherAt = 0;
static bool s_verbose = false;
static bool s_event = false;
static bool s_presence = false;
static bool s_prevPresence = false;
static uint32_t s_lastMotionAt = 0;

static volatile uint32_t s_pingOk = 0, s_pingSent = 0;
static const uint32_t PING_PAIR_MS = 40;
static raw_pcb* s_pcb = nullptr;   // only touched on lwIP's tcpip task
static uint32_t s_pingGw = 0, s_pingAt = 0;
static uint16_t s_pingSeq = 0;
static const uint16_t PING_ID = 0x4359;   // "CY"

// ---- CSI callback / setup --------------------------------------------------
static void IRAM_ATTR csiCb(void* ctx, wifi_csi_info_t* info) {
    (void)ctx;
    CsiSample* const q = (CsiSample*)s_queue;
    if (!q || !info || !info->buf || info->len < 16) return;
    s_seen++;
    if (!s_haveAp || memcmp(info->mac, s_apMac, 6) != 0) return;
    const uint8_t next = (uint8_t)((s_wr + 1) % QUEUE_SIZE);
    if (next == s_rd) {
        s_dropped++;
        return;
    }
    CsiSample& s = q[s_wr];
    s.length = info->len > MAX_CSI_BYTES ? MAX_CSI_BYTES : info->len;
    s.rssi = info->rx_ctrl.rssi;
    s.shape = csiShape(info->rx_ctrl);
    s.frameLen = (uint16_t)info->rx_ctrl.sig_len;
    s.at = millis();
    memcpy(s.iq, info->buf, s.length);
    s_wr = next;
}

static bool csiStart() {
    wifi_csi_config_t c = {};
    c.lltf_en = true;
    c.htltf_en = false;
    c.stbc_htltf2_en = false;
    c.ltf_merge_en = false;
    c.channel_filter_en = false;
    c.manu_scale = false;
    c.shift = 0;
    esp_err_t e;
    if ((e = esp_wifi_set_csi_rx_cb(csiCb, nullptr)) != ESP_OK) {
        Serial.printf("[csi] csi rx cb failed: %s\n", esp_err_to_name(e));
        return false;
    }
    if ((e = esp_wifi_set_csi_config(&c)) != ESP_OK) {
        Serial.printf("[csi] csi config failed: %s\n", esp_err_to_name(e));
        return false;
    }
    if ((e = esp_wifi_set_csi(true)) != ESP_OK) {
        Serial.printf("[csi] csi on failed: %s\n", esp_err_to_name(e));
        return false;
    }
    s_csiOn = true;
    return true;
}

static void csiStop() {
    if (!s_csiOn) return;
    esp_wifi_set_csi(false);
    esp_wifi_set_csi_rx_cb(nullptr, nullptr);
    s_csiOn = false;
}

// ---- router pings ----------------------------------------------------------
static void stopPing() {
    s_pingGw = 0;
    tcpip_try_callback(
        [](void*) {
            if (s_pcb) raw_remove(s_pcb);
            s_pcb = nullptr;
        },
        nullptr);
}

static uint8_t pingReply(void*, raw_pcb*, pbuf* p, const ip_addr_t*) {
    const uint8_t* b = (const uint8_t*)p->payload;
    const int ihl = (b[0] & 0x0f) * 4;
    if (p->len < (u16_t)(ihl + sizeof(icmp_echo_hdr))) return 0;
    const icmp_echo_hdr* h = (const icmp_echo_hdr*)(b + ihl);
    if (h->type != ICMP_ER || h->id != lwip_htons(PING_ID)) return 0;
    s_pingOk++;
    pbuf_free(p);
    return 1;
}

static void pingPair(void*) {
    if (!s_running || !s_pingGw) return;
    if (!s_pcb) {
        s_pcb = raw_new(IP_PROTO_ICMP);
        if (!s_pcb) return;
        raw_recv(s_pcb, pingReply, nullptr);
    }
    ip_addr_t to = IPADDR4_INIT(s_pingGw);
    for (int k = 0; k < 2 && s_pingGw; k++) {
        pbuf* p = pbuf_alloc(PBUF_IP, sizeof(icmp_echo_hdr) + 1, PBUF_RAM);
        if (!p) return;
        icmp_echo_hdr* h = (icmp_echo_hdr*)p->payload;
        memset(h, 0, p->len);
        h->type = ICMP_ECHO;
        h->id = lwip_htons(PING_ID);
        h->seqno = lwip_htons(++s_pingSeq);
        h->chksum = inet_chksum(h, p->len);
        if (raw_sendto(s_pcb, p, &to) == ERR_OK) s_pingSent++;
        pbuf_free(p);
    }
}

static void pingTick(uint32_t now) {
    if (!s_pingGw) {
        s_pingGw = (uint32_t)WiFi.gatewayIP();
        if (!s_pingGw) return;
        s_pingAt = now;
        Serial.printf("[csi] pinging router %s every %lu ms (pair)\n",
                      WiFi.gatewayIP().toString().c_str(),
                      (unsigned long)PING_PAIR_MS);
    }
    if ((int32_t)(now - s_pingAt) < 0) return;
    s_pingAt = (int32_t)(now - s_pingAt) > 100 ? now : s_pingAt + PING_PAIR_MS;
    tcpip_try_callback(pingPair, nullptr);
}

static const char* stateName(RoomSense::State s) {
    switch (s) {
        case RoomSense::STARTING: return "STARTING";
        case RoomSense::LOW_DATA: return "LOW_DATA";
        case RoomSense::EMPTY: return "EMPTY";
        case RoomSense::HERE: return "HERE";
        case RoomSense::MOVING: return "MOVING";
    }
    return "?";
}

static void printStatus(uint32_t now) {
    if (!s_model) return;
    RoomSense& m = *s_model;
    uint16_t n = 0;
    char line[180];
    int o = 0;
    for (uint8_t k = 0; k < KindLock::kSlots; k++) {
        if (!s_shape.n[k]) continue;
        char nm[24];
        kindName(s_shape.key[k], nm, sizeof nm);
        o += snprintf(line + o, sizeof(line) - o, "%s %u ", nm,
                      (unsigned)s_shape.n[k]);
        if (o >= (int)sizeof(line) - 24) break;
    }
    char locked[24];
    kindName(s_shape.locked, locked, sizeof locked);
    (void)n;
    Serial.printf(
        "[csi] state=%s score=%u rate=%u rssi=%d trust=%u motion=%.2f "
        "floor=%.2f still=%.3f sfloor=%.3f ping=%lu/%lu seen=%lu acc=%lu "
        "other=%lu drop=%lu kind=%s frames=[%s] heap=%lu\n",
        stateName(m.state()), m.score(), m.rate(), m.rssi(), m.trust(),
        m.motion(), m.motionFloor(), m.still(), m.stillFloor(),
        (unsigned long)s_pingOk, (unsigned long)s_pingSent,
        (unsigned long)s_seen, (unsigned long)s_accepted,
        (unsigned long)s_shapeOther, (unsigned long)s_dropped, locked,
        o ? line : "none ", (unsigned long)ESP.getFreeHeap());
    s_lastPrintAt = now;
}

// ---- public API ------------------------------------------------------------
bool presenceCsiRunning() { return s_running; }

void presenceCsiStart() {
    if (s_running) {
        Serial.println("[csi] already running");
        return;
    }
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("[csi] WiFi not connected");
        return;
    }
    const uint8_t* bssid = WiFi.BSSID();
    IPAddress gw = WiFi.gatewayIP();
    if (!bssid || (uint32_t)gw == 0) {
        Serial.println("[csi] no BSSID/gateway yet");
        return;
    }
    memcpy(s_apMac, bssid, 6);
    s_haveAp = true;
    s_queue = (CsiSample*)malloc(sizeof(CsiSample) * QUEUE_SIZE);
    s_model = new (std::nothrow) RoomSense();
    if (!s_queue || !s_model) {
        Serial.printf("[csi] no memory (queue %s, model %s, heap %lu)\n",
                      s_queue ? "ok" : "no", s_model ? "ok" : "no",
                      (unsigned long)ESP.getFreeHeap());
        if (s_queue) free((void*)s_queue);
        s_queue = nullptr;
        if (s_model) delete s_model;
        s_model = nullptr;
        s_haveAp = false;
        return;
    }
    s_wr = s_rd = 0;
    s_seen = s_accepted = s_dropped = s_shapeOther = 0;
    s_pingOk = s_pingSent = 0;
    s_pingGw = 0;
    s_pingSeq = 0;
    s_shape.reset();
    uint32_t now = millis();
    s_model->reset(now);
    s_lastReadingAt = now;
    s_lastPrintAt = now - 1000;
    s_lastReviewAt = now;
    s_otherAt = now;
    s_event = false;
    s_presence = false;
    s_prevPresence = false;
    s_lastMotionAt = 0;
    s_running = true;

    bool csiOk = csiStart();
    Serial.printf(
        "[csi] started: router %s ch=%u rssi=%d csi=%s heap=%lu largest=%lu\n",
        WiFi.BSSIDstr().c_str(), (unsigned)WiFi.channel(), WiFi.RSSI(),
        csiOk ? "on" : "FAILED", (unsigned long)ESP.getFreeHeap(),
        (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    if (!csiOk) {
        presenceCsiStop();
        return;
    }
    s_pingGw = (uint32_t)gw;
    s_pingAt = now;
    Serial.println("[csi] diagnostic running; type csistat/csical/csistop");
}

void presenceCsiStop() {
    bool was = s_running;
    s_running = false;
    s_haveAp = false;
    stopPing();
    csiStop();
    s_event = false;
    s_presence = false;
    s_prevPresence = false;
    s_lastMotionAt = 0;
    if (s_queue) {
        CsiSample* q = (CsiSample*)s_queue;
        s_queue = nullptr;
        free(q);
    }
    if (s_model) {
        delete s_model;
        s_model = nullptr;
    }
    if (was) Serial.println("[csi] stopped");
}

void presenceCsiTick() {
    if (!s_running || !s_model) return;
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("[csi] WiFi disconnected; stopping diagnostic");
        presenceCsiStop();
        return;
    }
    const uint32_t now = millis();
    pingTick(now);

    // Drain queued CSI samples and feed the locked frame kind to RoomSense.
    while (s_rd != s_wr) {
        CsiSample& s = ((CsiSample*)s_queue)[s_rd];
        s_lastReadingAt = now;
        const uint16_t kind = kindOf(s.shape, s.frameLen);
        s_shape.note(kind);
        if (!s_shape.accept(kind)) {
            s_shapeOther++;
        } else {
            s_model->add(s.iq, s.length, s.rssi, s.at);
            s_accepted++;
        }
        s_rd = (uint8_t)((s_rd + 1) % QUEUE_SIZE);
        if (s_shapeOther < 60000) { /* cumulative */ }
    }

    if (now - s_lastReviewAt >= 1000UL) {
        s_lastReviewAt = now;
        const uint16_t was = s_shape.locked;
        if (s_shape.review()) {
            char a[24], b[24];
            kindName(was, a, sizeof a);
            kindName(s_shape.locked, b, sizeof b);
            Serial.printf("[csi] frame lock %s -> %s; resetting model\n", a, b);
            s_model->reset(now);
            s_event = false;
            s_presence = false;
            s_prevPresence = false;
            s_lastMotionAt = 0;
            s_wr = s_rd = 0;
            s_accepted = s_dropped = 0;
        } else if (was == KIND_NONE && s_shape.locked != KIND_NONE) {
            char b[24];
            kindName(s_shape.locked, b, sizeof b);
            Serial.printf("[csi] locked to router frame kind: %s\n", b);
        }
    }
    s_model->tick(now);
    RoomSense::State st = s_model->state();
    bool moving = st == RoomSense::MOVING;
    bool here = st == RoomSense::HERE;
    if (moving) s_lastMotionAt = now;
    bool pres = moving || here ||
                (s_lastMotionAt && now - s_lastMotionAt < 15000UL);
    if (pres && !s_prevPresence) {
        s_event = true;
        if (s_verbose) Serial.println("[csi] presence event");
    }
    s_prevPresence = pres;
    s_presence = pres;
    if (s_verbose && now - s_lastPrintAt >= 1000UL) {
        printStatus(now);
    }
}

void presenceCsiSetVerbose(bool on) { s_verbose = on; }

bool presenceCsiTakeEvent() {
    if (!s_event) return false;
    s_event = false;
    return true;
}

bool presenceCsiPresent() { return s_presence; }

void presenceCsiCommand(const String& raw) {
    String cmd = raw;
    cmd.trim();
    cmd.toLowerCase();
    if (cmd == "start" || cmd == "test") {
        s_verbose = true;
        presenceCsiStart();
    } else if (cmd == "stop") {
        presenceCsiStop();
    } else if (cmd == "stat") {
        if (!s_running || !s_model)
            Serial.println("[csi] not running (send csitest to start)");
        else
            printStatus(millis());
    } else if (cmd == "cal") {
        if (!s_running || !s_model)
            Serial.println("[csi] not running");
        else {
            s_model->recal(millis());
            Serial.println("[csi] learning current room as quiet for 10 s");
        }
    } else {
        Serial.println(
            "[csi] commands: csitest | csistat | csical | csistop");
    }
}
