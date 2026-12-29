#include "touch_sense.h"
#include "config.h"
#include <SPI.h>
#include <XPT2046_Touchscreen.h>

static SPIClass touchSPI(VSPI);
static XPT2046_Touchscreen ts(TOUCH_CS, TOUCH_IRQ);

static bool contact = false;
static bool longFired = false;
static uint8_t onSamples = 0;
static uint8_t offSamples = 0;
static uint32_t pressStart = 0;

void touchBegin() {
    touchSPI.begin(TOUCH_SCK, TOUCH_MISO, TOUCH_MOSI, TOUCH_CS);
    ts.begin(touchSPI);
    ts.setRotation(1);
}

TouchEvents touchPoll(uint32_t now) {
    TouchEvents ev;
    bool nowTouched = ts.tirqTouched() && ts.touched();

    if (!contact) {
        if (nowTouched) {
            if (++onSamples >= 2) {
                contact = true;
                longFired = false;
                pressStart = now;
                onSamples = 0;
                offSamples = 0;
            }
        } else {
            onSamples = 0;
            offSamples = 0;
        }
        return ev;
    }

    if (nowTouched) {
        offSamples = 0;
        if (!longFired && now - pressStart >= 3000) {
            longFired = true;
            ev.longHold = true;
        }
    } else {
        if (++offSamples >= 2) {
            uint32_t dur = now - pressStart;
            if (!longFired && dur >= 80 && dur <= 2200) {
                ev.taps = 1;
            }
            contact = false;
            offSamples = 0;
            onSamples = 0;
        }
    }
    return ev;
}
