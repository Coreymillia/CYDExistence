// Stage-2 PixelJoy BLE proof of concept.
// Ported subset of the PixelJoy protocol from DaliCam's scripts/pixeljoy.
// Supports single-frame text uploads (short POC messages) to P0xx panels.

#include "pixeljoy.h"
#include <BLEDevice.h>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <BLEScan.h>
#include <BLEClient.h>
#include <BLERemoteService.h>
#include <BLERemoteCharacteristic.h>
#include <vector>
#include <string.h>

namespace {

const uint8_t HEAD_APP = 0xA0;
const uint8_t HEAD_DEV = 0xA1;
const uint8_t HEAD_GET_TIME = 0xA9;
const uint8_t HEAD_SEND_TIME = 0xAA;

const uint8_t CMD_HANDSHAKE_1 = 0x00;
const uint8_t CMD_HANDSHAKE_2 = 0x01;
const uint8_t CMD_SEND_FILE = 0x07;
const uint8_t CMD_SHOW_TEXT = 0x0A;
const uint8_t CMD_READ_PROPERTY = 0x10;

struct BleRawMsg {
    uint16_t len;
    uint8_t data[300];
};

const int MSG_SLOTS = 8;
BleRawMsg s_msgs[MSG_SLOTS];
volatile uint8_t s_msgHead = 0;
volatile uint8_t s_msgTail = 0;
portMUX_TYPE s_msgMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool s_timeRequested = false;

bool s_bleStarted = false;
BLEClient* s_client = nullptr;
BLERemoteCharacteristic* s_writeChar = nullptr;
bool s_writeNoResponse = true;

void pushMsg(const uint8_t* data, size_t len) {
    if (len > sizeof(s_msgs[0].data)) return;
    portENTER_CRITICAL(&s_msgMux);
    uint8_t next = (uint8_t)((s_msgHead + 1) % MSG_SLOTS);
    if (next != s_msgTail) {
        memcpy(s_msgs[s_msgHead].data, data, len);
        s_msgs[s_msgHead].len = (uint16_t)len;
        s_msgHead = next;
    }
    portEXIT_CRITICAL(&s_msgMux);
}

bool popMsg(BleRawMsg& out) {
    bool got = false;
    portENTER_CRITICAL(&s_msgMux);
    if (s_msgTail != s_msgHead) {
        out = s_msgs[s_msgTail];
        s_msgTail = (uint8_t)((s_msgTail + 1) % MSG_SLOTS);
        got = true;
    }
    portEXIT_CRITICAL(&s_msgMux);
    return got;
}

void onNotify(BLERemoteCharacteristic* c, uint8_t* data, size_t len,
              bool isNotify) {
    (void)c;
    (void)isNotify;
    if (len == 0) return;
    if (len <= sizeof(s_msgs[0].data)) pushMsg(data, len);
    if (data[0] == HEAD_GET_TIME) s_timeRequested = true;
}

uint16_t crc16Modbus(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++)
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001)
                            : (uint16_t)(crc >> 1);
    }
    return crc;
}

void appendLE16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back((uint8_t)(x & 0xFF));
    v.push_back((uint8_t)(x >> 8));
}

std::vector<uint8_t> makeFrame(uint8_t cmd, const uint8_t* payload,
                               size_t plen, uint8_t head = HEAD_APP) {
    std::vector<uint8_t> f;
    if (plen > 252) return f;  // single-frame limit
    f.reserve(plen + 5);
    f.push_back(head);
    f.push_back(cmd);
    f.push_back((uint8_t)(plen + 3));
    for (size_t i = 0; i < plen; i++) f.push_back(payload[i]);
    uint16_t crc = crc16Modbus(f.data(), f.size());
    appendLE16(f, crc);
    return f;
}

bool ensureBle() {
    if (s_bleStarted) return true;
    Serial.printf("[pj] initializing BLE stack (heap %u)...\n",
                  ESP.getFreeHeap());
    // The Arduino core's default config enables Classic BT + BLE (BTDM),
    // which needs more RAM than remains after WiFi/display/SD. Release the
    // unused Classic BT memory and bring up the controller in BLE-only mode
    // before BLEDevice::init() (which detects the already-enabled stack).
    esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    cfg.mode = ESP_BT_MODE_BLE;
    cfg.ble_max_conn = 1;
    esp_err_t err = esp_bt_controller_init(&cfg);
    Serial.printf("[pj] bt ctrl init: %d (heap %u)\n", (int)err,
                  ESP.getFreeHeap());
    if (err == ESP_OK)
        err = esp_bt_controller_enable(ESP_BT_MODE_BLE);
    Serial.printf("[pj] bt ctrl enable BLE: %d (heap %u)\n", (int)err,
                  ESP.getFreeHeap());
    if (err == ESP_OK) err = esp_bluedroid_init();
    if (err == ESP_OK) err = esp_bluedroid_enable();
    if (err != ESP_OK) {
        Serial.printf("[pj] BLE-only init failed at step err=%d\n", (int)err);
        return false;
    }
    BLEDevice::init("CYD-Existence");
    BLEDevice::setMTU(512);
    s_bleStarted = true;
    Serial.printf("[pj] BLE init done (heap %u)\n", ESP.getFreeHeap());
    delay(100);
    return true;
}

BLEUUID uuidFromShort(uint16_t id) {
    char buf[40];
    snprintf(buf, sizeof(buf), "0000%04x-0000-1000-8000-00805f9b34fb",
             (unsigned)id);
    return BLEUUID(buf);
}

void modelSize(const String& pid, int& w, int& h) {
    if (pid == "P0AF") {
        w = 32;
        h = 16;
    } else if (pid == "P092") {
        w = 64;
        h = 32;
    } else if (pid == "P087") {
        w = 64;
        h = 20;
    } else {
        w = 96;
        h = 16;  // P0AD and most P0xx panels
    }
}

bool isPixelJoyName(const String& name, String& pid) {
    if (name.length() < 4) return false;
    if (name.charAt(0) != 'P' || name.charAt(1) != '0') return false;
    for (int i = 0; i < 4; i++) {
        char c = name.charAt(i);
        if (i == 0) {
            if (c != 'P' && c != 'p') return false;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                     (c >= 'A' && c <= 'F'))) {
            return false;
        }
    }
    pid = name.substring(0, 4);
    pid.toUpperCase();
    return true;
}

// Captured scan target.
bool s_found = false;
String s_foundName;
String s_foundPid;
uint8_t s_foundAddr[6] = {};
esp_ble_addr_type_t s_foundAddrType = BLE_ADDR_TYPE_PUBLIC;
int s_foundRssi = -999;

bool scanForPanel(bool scanOnly) {
    ensureBle();
    s_found = false;
    BLEScan* scan = BLEDevice::getScan();
    scan->setActiveScan(true);
    scan->setInterval(100);
    scan->setWindow(99);
    Serial.println("[pj] BLE scanning 5s...");
    BLEScanResults results = scan->start(5, false);
    int total = results.getCount();
    int matched = 0;
    for (int i = 0; i < total; i++) {
        BLEAdvertisedDevice dev = results.getDevice(i);
        String name = String(dev.getName().c_str());
        String pid;
        if (!isPixelJoyName(name, pid)) continue;
        matched++;
        std::string addr = dev.getAddress().toString();
        Serial.printf("[pj] found %s  %s  rssi=%d\n", name.c_str(),
                      addr.c_str(), dev.getRSSI());
        if (!scanOnly && (!s_found || dev.getRSSI() > s_foundRssi)) {
            s_found = true;
            s_foundName = name;
            s_foundPid = pid;
            s_foundRssi = dev.getRSSI();
            s_foundAddrType = dev.getAddressType();
            esp_bd_addr_t* native = dev.getAddress().getNative();
            if (native) memcpy(s_foundAddr, *native, 6);
        }
    }
    scan->clearResults();
    if (matched == 0) {
        Serial.printf("[pj] no PixelJoy P0xx found in %d advertisements\n",
                      total);
        // Print a few names to help diagnose naming/advertising quirks.
        int shown = 0;
        for (int i = 0; i < total && shown < 8; i++) {
            BLEAdvertisedDevice dev = results.getDevice(i);
            String name = String(dev.getName().c_str());
            if (name.length() == 0) continue;
            Serial.printf("[pj] nearby: %s  %s\n", name.c_str(),
                          dev.getAddress().toString().c_str());
            shown++;
        }
    } else {
        Serial.printf("[pj] %d PixelJoy panel(s) found\n", matched);
    }
    return matched > 0;
}

void serviceTimeRequest() {
    if (!s_timeRequested) return;
    s_timeRequested = false;
    uint64_t ms = (uint64_t)time(nullptr) * 1000ULL;
    if (ms == 0) ms = (uint64_t)millis();
    uint8_t payload[8];
    for (int i = 0; i < 8; i++) payload[i] = (uint8_t)(ms >> (8 * i));
    std::vector<uint8_t> f = makeFrame(0x01, payload, 8, HEAD_SEND_TIME);
    if (!f.empty() && s_writeChar) {
        uint16_t mtu = s_client ? s_client->getMTU() : 23;
        size_t step = mtu > 23 ? (size_t)(mtu - 3) : 20;
        if (step > 512) step = 512;
        if (step < 20) step = 20;
        for (size_t i = 0; i < f.size(); i += step) {
            size_t n = f.size() - i;
            if (n > step) n = step;
            s_writeChar->writeValue(&f[i], n, !s_writeNoResponse);
        }
    }
}

bool writeRaw(const std::vector<uint8_t>& data) {
    if (!s_writeChar || data.empty()) return false;
    uint16_t mtu = s_client ? s_client->getMTU() : 23;
    size_t step = mtu > 23 ? (size_t)(mtu - 3) : 20;
    if (step > 512) step = 512;
    if (step < 20) step = 20;
    for (size_t i = 0; i < data.size(); i += step) {
        size_t n = data.size() - i;
        if (n > step) n = step;
        s_writeChar->writeValue((uint8_t*)&data[i], n, !s_writeNoResponse);
        delay(4);
    }
    return true;
}

bool waitReply(uint8_t wantCmd, std::vector<uint8_t>& payload,
               uint32_t timeoutMs) {
    uint32_t start = millis();
    while (millis() - start < timeoutMs) {
        serviceTimeRequest();
        BleRawMsg msg;
        if (popMsg(msg)) {
            if (msg.len >= 5 && msg.data[0] == HEAD_DEV) {
                if (msg.data[2] != msg.len - 2) {
                    Serial.println("[pj] bad A1 length");
                    continue;
                }
                uint16_t crc = (uint16_t)(msg.data[msg.len - 2] |
                                          (msg.data[msg.len - 1] << 8));
                if (crc != crc16Modbus(msg.data, msg.len - 2)) {
                    Serial.println("[pj] bad A1 CRC");
                    continue;
                }
                uint8_t cmd = msg.data[1];
                if (cmd == wantCmd) {
                    payload.assign(msg.data + 3, msg.data + msg.len - 2);
                    return true;
                }
            } else if (msg.data[0] == HEAD_GET_TIME) {
                s_timeRequested = true;
            }
        }
        delay(10);
    }
    return false;
}

bool doHandshake() {
    const uint8_t magic[5] = {'C', 'C', 'H', 'I', 'P'};
    std::vector<uint8_t> p1 = makeFrame(CMD_HANDSHAKE_1, magic, 5);
    std::vector<uint8_t> r1;
    bool got1 = false;
    for (int attempt = 0; attempt < 3 && !got1; attempt++) {
        if (!writeRaw(p1)) return false;
        got1 = waitReply(CMD_HANDSHAKE_1, r1, 1200);
    }
    if (!got1) {
        Serial.println("[pj] handshake 1 timeout");
        return false;
    }
    if (r1.size() < 7) {
        Serial.println("[pj] handshake 1 reply too short");
        return false;
    }
    uint8_t second[7] = {'C', 'C', 'H', 'I', 'P',
                         (uint8_t)(r1[5] ^ 0x24),
                         (uint8_t)(r1[6] ^ 0x4C)};
    std::vector<uint8_t> p2 = makeFrame(CMD_HANDSHAKE_2, second, 7);
    if (!writeRaw(p2)) return false;
    std::vector<uint8_t> r2;
    if (!waitReply(CMD_HANDSHAKE_2, r2, 3000)) {
        Serial.println("[pj] handshake 2 timeout");
        return false;
    }
    if (r2.size() <= 5 || r2[5] != 0) {
        Serial.println("[pj] handshake rejected");
        return false;
    }
    Serial.println("[pj] handshake OK");
    return true;
}

struct PjProps {
    bool valid = false;
    bool support600 = false;
    bool supportPackV2 = false;
    uint8_t packV2Num = 1;
};

PjProps readProperties() {
    PjProps pr;
    uint8_t payload[1] = {0x01};
    std::vector<uint8_t> f = makeFrame(CMD_READ_PROPERTY, payload, 1);
    if (!writeRaw(f)) return pr;
    std::vector<uint8_t> r;
    if (!waitReply(CMD_READ_PROPERTY, r, 3000)) {
        Serial.println("[pj] property read timeout");
        return pr;
    }
    Serial.printf("[pj] properties %u bytes:", (unsigned)r.size());
    for (size_t i = 0; i < r.size() && i < 16; i++)
        Serial.printf(" %02X", r[i]);
    Serial.println();
    if (r.size() < 11) return pr;
    uint8_t f1 = r[8];
    pr.valid = true;
    pr.supportPackV2 = (f1 & 0x04) != 0;
    pr.support600 = (f1 & 0x80) != 0;
    pr.packV2Num = r[9] ? r[9] : 1;
    Serial.printf("[pj] support600Txt=%s packV2=%s packNum=%u\n",
                  pr.support600 ? "yes" : "no",
                  pr.supportPackV2 ? "yes" : "no",
                  (unsigned)pr.packV2Num);
    return pr;
}

// 5x7 column font (bit 0 = top row), uppercase/digits/basic punctuation.
const uint8_t* font5x7(char in) {
    static const uint8_t SPACE[5] = {0, 0, 0, 0, 0};
    static const uint8_t A[5] = {0x7C, 0x12, 0x11, 0x12, 0x7C};
    static const uint8_t B[5] = {0x7F, 0x49, 0x49, 0x49, 0x36};
    static const uint8_t C[5] = {0x3E, 0x41, 0x41, 0x41, 0x22};
    static const uint8_t D[5] = {0x7F, 0x41, 0x41, 0x22, 0x1C};
    static const uint8_t E[5] = {0x7F, 0x49, 0x49, 0x49, 0x41};
    static const uint8_t F[5] = {0x7F, 0x09, 0x09, 0x09, 0x01};
    static const uint8_t G[5] = {0x3E, 0x41, 0x49, 0x49, 0x7A};
    static const uint8_t H[5] = {0x7F, 0x08, 0x08, 0x08, 0x7F};
    static const uint8_t I[5] = {0x00, 0x41, 0x7F, 0x41, 0x00};
    static const uint8_t J[5] = {0x20, 0x40, 0x41, 0x3F, 0x01};
    static const uint8_t K[5] = {0x7F, 0x08, 0x14, 0x22, 0x41};
    static const uint8_t L[5] = {0x7F, 0x40, 0x40, 0x40, 0x40};
    static const uint8_t M[5] = {0x7F, 0x02, 0x0C, 0x02, 0x7F};
    static const uint8_t N[5] = {0x7F, 0x04, 0x08, 0x10, 0x7F};
    static const uint8_t O[5] = {0x3E, 0x41, 0x41, 0x41, 0x3E};
    static const uint8_t P[5] = {0x7F, 0x09, 0x09, 0x09, 0x06};
    static const uint8_t Q[5] = {0x3E, 0x41, 0x51, 0x21, 0x5E};
    static const uint8_t R[5] = {0x7F, 0x09, 0x19, 0x29, 0x46};
    static const uint8_t S[5] = {0x46, 0x49, 0x49, 0x49, 0x31};
    static const uint8_t T[5] = {0x01, 0x01, 0x7F, 0x01, 0x01};
    static const uint8_t U[5] = {0x3F, 0x40, 0x40, 0x40, 0x3F};
    static const uint8_t V[5] = {0x1F, 0x20, 0x40, 0x20, 0x1F};
    static const uint8_t W[5] = {0x3F, 0x40, 0x38, 0x40, 0x3F};
    static const uint8_t X[5] = {0x63, 0x14, 0x08, 0x14, 0x63};
    static const uint8_t Y[5] = {0x07, 0x08, 0x70, 0x08, 0x07};
    static const uint8_t Z[5] = {0x61, 0x51, 0x49, 0x45, 0x43};
    static const uint8_t N0[5] = {0x3E, 0x51, 0x49, 0x45, 0x3E};
    static const uint8_t N1[5] = {0x00, 0x42, 0x7F, 0x40, 0x00};
    static const uint8_t N2[5] = {0x42, 0x61, 0x51, 0x49, 0x46};
    static const uint8_t N3[5] = {0x21, 0x41, 0x45, 0x4B, 0x31};
    static const uint8_t N4[5] = {0x18, 0x14, 0x12, 0x7F, 0x10};
    static const uint8_t N5[5] = {0x27, 0x45, 0x45, 0x45, 0x39};
    static const uint8_t N6[5] = {0x3C, 0x4A, 0x49, 0x49, 0x30};
    static const uint8_t N7[5] = {0x01, 0x71, 0x09, 0x05, 0x03};
    static const uint8_t N8[5] = {0x36, 0x49, 0x49, 0x49, 0x36};
    static const uint8_t N9[5] = {0x06, 0x49, 0x49, 0x29, 0x1E};
    static const uint8_t DOT[5] = {0x00, 0x00, 0x60, 0x00, 0x00};
    static const uint8_t COMMA[5] = {0x00, 0x00, 0x50, 0x30, 0x00};
    static const uint8_t EXCL[5] = {0x00, 0x00, 0x5F, 0x00, 0x00};
    static const uint8_t QUES[5] = {0x02, 0x01, 0x51, 0x09, 0x06};
    static const uint8_t DASH[5] = {0x08, 0x08, 0x08, 0x08, 0x08};
    static const uint8_t APOS[5] = {0x00, 0x04, 0x03, 0x00, 0x00};
    static const uint8_t COLON[5] = {0x00, 0x36, 0x36, 0x00, 0x00};
    static const uint8_t SLASH[5] = {0x20, 0x10, 0x08, 0x04, 0x02};
    static const uint8_t LP[5] = {0x00, 0x1C, 0x22, 0x41, 0x00};
    static const uint8_t RP[5] = {0x00, 0x41, 0x22, 0x1C, 0x00};
    static const uint8_t PLUS[5] = {0x08, 0x08, 0x3E, 0x08, 0x08};
    char c = in;
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    switch (c) {
        case ' ': return SPACE;
        case 'A': return A; case 'B': return B; case 'C': return C;
        case 'D': return D; case 'E': return E; case 'F': return F;
        case 'G': return G; case 'H': return H; case 'I': return I;
        case 'J': return J; case 'K': return K; case 'L': return L;
        case 'M': return M; case 'N': return N; case 'O': return O;
        case 'P': return P; case 'Q': return Q; case 'R': return R;
        case 'S': return S; case 'T': return T; case 'U': return U;
        case 'V': return V; case 'W': return W; case 'X': return X;
        case 'Y': return Y; case 'Z': return Z;
        case '0': return N0; case '1': return N1; case '2': return N2;
        case '3': return N3; case '4': return N4; case '5': return N5;
        case '6': return N6; case '7': return N7; case '8': return N8;
        case '9': return N9;
        case '.': return DOT; case ',': return COMMA; case '!': return EXCL;
        case '?': return QUES; case '-': return DASH; case '\'': return APOS;
        case ':': return COLON; case '/': return SLASH;
        case '(': return LP; case ')': return RP; case '+': return PLUS;
        default: return QUES;
    }
}

void appendGlyph(std::vector<uint8_t>& out, char c, int panelH,
                 bool support600) {
    const uint8_t* cols = font5x7(c);
    int w = (c == ' ') ? 3 : 5;
    out.push_back(0x01);
    out.push_back((uint8_t)w);
    out.push_back((uint8_t)panelH);
    if (support600) {
        out.push_back(0x01);
        out.push_back(0x00);
    } else {
        out.push_back(0x01);
    }
    int top = (panelH - 7) / 2;
    if (top < 0) top = 0;
    int bytesPerRow = (w + 7) / 8;
    for (int y = 0; y < panelH; y++) {
        int fy = y - top;
        for (int bx = 0; bx < bytesPerRow; bx++) {
            uint8_t bits = 0;
            if (fy >= 0 && fy < 7 && c != ' ') {
                for (int k = 0; k < 8; k++) {
                    int x = bx * 8 + k;
                    if (x < w && ((cols[x] >> fy) & 1))
                        bits |= (uint8_t)(0x80 >> k);
                }
            }
            out.push_back(bits);
        }
    }
}

std::vector<uint8_t> buildShowTextPayload(const String& fileName,
                                          int nChars, bool support600) {
    std::vector<uint8_t> p;
    // color run tag 0x02: white text for all chars
    size_t runLen = support600 ? 7 : 5;
    p.push_back(0x02);
    appendLE16(p, (uint16_t)runLen);
    if (support600) {
        appendLE16(p, 0);
        appendLE16(p, (uint16_t)(nChars > 0 ? nChars - 1 : 0));
    } else {
        p.push_back(0);
        p.push_back((uint8_t)(nChars > 0 ? nChars - 1 : 0));
    }
    p.push_back(0xFF);
    p.push_back(0xFF);
    p.push_back(0xFF);
    // fixed style tags: rotate, spacing, font_mode=1(marquee), speed=25,
    // moving_spacing, border_type, border_effect, border_speed
    const uint8_t vals[8] = {0, 1, 1, 25, 0, 0, 0, 0};
    for (int i = 0; i < 8; i++) {
        p.push_back((uint8_t)(0x03 + i));
        p.push_back(1);
        p.push_back(vals[i]);
    }
    // file name tag 0x0B
    p.push_back(0x0B);
    p.push_back((uint8_t)fileName.length());
    for (unsigned i = 0; i < fileName.length(); i++)
        p.push_back((uint8_t)fileName.charAt(i));
    return p;
}

void disconnectAndCleanup() {
    if (s_client) {
        if (s_client->isConnected()) s_client->disconnect();
        delay(150);
        delete s_client;
        s_client = nullptr;
    }
    s_writeChar = nullptr;
    s_writeNoResponse = true;
}

}  // namespace

bool pixelJoyBleActive() { return s_bleStarted; }

void pixelJoyScan() {
    if (!ensureBle()) return;
    scanForPanel(true);
}

bool pixelJoySendText(const String& input) {
    if (!ensureBle()) return false;
    if (!scanForPanel(false) || !s_found) {
        Serial.println("[pj] no panel selected");
        return false;
    }
    int panelW = 96, panelH = 16;
    modelSize(s_foundPid, panelW, panelH);
    Serial.printf("[pj] connecting to %s (%s) %dx%d...\n",
                  s_foundName.c_str(), s_foundPid.c_str(), panelW, panelH);
    s_msgHead = s_msgTail = 0;
    s_timeRequested = false;
    s_client = BLEDevice::createClient();
    if (!s_client->connect(BLEAddress(s_foundAddr), s_foundAddrType)) {
        Serial.println("[pj] connect failed");
        delete s_client;
        s_client = nullptr;
        return false;
    }
    delay(150);
    uint16_t mtu = s_client->getMTU();
    if (s_client->setMTU(512)) {
        delay(100);
        mtu = s_client->getMTU();
    }
    Serial.printf("[pj] connected, mtu=%u\n", (unsigned)mtu);

    // Derive UUIDs from P0xx PID (e.g. P0AD -> E0AD/A0AD/F0AD).
    unsigned long base = strtoul(s_foundPid.substring(1).c_str(), nullptr, 16);
    uint16_t svcShort = (uint16_t)(0xE000 | (base & 0x0FFF));
    uint16_t writeShort = (uint16_t)(0xA000 | (base & 0x0FFF));
    uint16_t notifyShort = (uint16_t)(0xF000 | (base & 0x0FFF));
    BLERemoteService* svc = s_client->getService(uuidFromShort(svcShort));
    if (!svc) {
        Serial.printf("[pj] service %04X not found\n", svcShort);
        disconnectAndCleanup();
        return false;
    }
    s_writeChar = svc->getCharacteristic(uuidFromShort(writeShort));
    BLERemoteCharacteristic* notifyChar =
        svc->getCharacteristic(uuidFromShort(notifyShort));
    if (!s_writeChar || !notifyChar) {
        Serial.println("[pj] write/notify characteristic missing");
        disconnectAndCleanup();
        return false;
    }
    s_writeNoResponse = s_writeChar->canWriteNoResponse();
    Serial.printf("[pj] chars ok, writeNoResponse=%s\n",
                  s_writeNoResponse ? "yes" : "no");
    notifyChar->registerForNotify(onNotify);

    if (!doHandshake()) {
        disconnectAndCleanup();
        return false;
    }
    PjProps props = readProperties();
    bool support600 = props.valid && props.support600;

    // Single A0 SEND_FILE frame limit: payload <= 247 bytes. Limit text POC
    // accordingly (multi-packet upload comes in a later stage).
    String text = input;
    text.trim();
    if (text.length() == 0) text = "MOTE TEST";
    String fileName;
    char fn[16];
    snprintf(fn, sizeof(fn), "txt%06lu", (unsigned long)(millis() % 1000000));
    fileName = String(fn);
    int nameLen = fileName.length();
    int maxPayload = 247;
    int perGlyph = 3 + (support600 ? 2 : 1) + panelH;  // width<=5 -> 1 byte/row
    int maxChars = (maxPayload - 1 - nameLen) / perGlyph;
    if (maxChars < 1) maxChars = 1;
    if ((int)text.length() > maxChars) {
        Serial.printf("[pj] POC limit %d chars; truncating '%s'\n", maxChars,
                      text.c_str());
        text = text.substring(0, maxChars);
    }
    std::vector<uint8_t> fileData;
    fileData.reserve(text.length() * perGlyph);
    for (unsigned i = 0; i < text.length(); i++)
        appendGlyph(fileData, text.charAt(i), panelH, support600);
    std::vector<uint8_t> uploadPayload;
    uploadPayload.push_back((uint8_t)nameLen);
    for (int i = 0; i < nameLen; i++)
        uploadPayload.push_back((uint8_t)fileName.charAt(i));
    uploadPayload.insert(uploadPayload.end(), fileData.begin(), fileData.end());
    Serial.printf("[pj] uploading '%s' (%u glyph bytes, payload %u)\n",
                  text.c_str(), (unsigned)fileData.size(),
                  (unsigned)uploadPayload.size());
    std::vector<uint8_t> sendFrame =
        makeFrame(CMD_SEND_FILE, uploadPayload.data(), uploadPayload.size());
    if (sendFrame.empty()) {
        Serial.println("[pj] POC upload frame too large");
        disconnectAndCleanup();
        return false;
    }
    if (!writeRaw(sendFrame)) {
        disconnectAndCleanup();
        return false;
    }
    std::vector<uint8_t> fileReply;
    if (!waitReply(CMD_SEND_FILE, fileReply, 10000)) {
        Serial.println("[pj] upload reply timeout");
        disconnectAndCleanup();
        return false;
    }
    bool fileOk = fileReply.size() > 0 && fileReply[0] == 1;
    Serial.printf("[pj] upload reply: %s\n", fileOk ? "OK" : "FAILED");
    if (!fileOk) {
        disconnectAndCleanup();
        return false;
    }

    std::vector<uint8_t> showPayload =
        buildShowTextPayload(fileName, (int)text.length(), support600);
    std::vector<uint8_t> showFrame =
        makeFrame(CMD_SHOW_TEXT, showPayload.data(), showPayload.size());
    if (showFrame.empty() || !writeRaw(showFrame)) {
        Serial.println("[pj] show_text write failed");
        disconnectAndCleanup();
        return false;
    }
    delay(1200);
    Serial.println("[pj] show_text sent");
    disconnectAndCleanup();
    return true;
}
