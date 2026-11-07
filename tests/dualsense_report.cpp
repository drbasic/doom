#include <assert.h>
#include <stdio.h>
#include "dualsense_report.h"

static uint32_t bit(DoomButton button) { return uint32_t(1) << static_cast<unsigned>(button); }

int main() {
    uint8_t report[65] = {1, 128, 128, 128, 128, 0, 0, 0, 8};
    uint32_t buttons = 0;
    assert(decodeDualSenseUsb(report, 64, buttons) && buttons == 0);
    for (size_t size = 0; size <= 65; ++size) {
        if (size == 64) continue;
        buttons = 0xdeadbeef;
        assert(!decodeDualSenseUsb(report, size, buttons));
        assert(buttons == 0xdeadbeef);
    }
    assert(!decodeDualSenseUsb(nullptr, 64, buttons));
    report[0] = 0x31;
    assert(!decodeDualSenseUsb(report, 64, buttons));
    report[0] = 1;
    for (unsigned hat = 0; hat < 16; ++hat) {
        report[8] = hat;
        assert(decodeDualSenseUsb(report, 64, buttons));
        assert(bool(buttons & bit(DoomButton::Up)) == (hat == 0 || hat == 1 || hat == 7));
        assert(bool(buttons & bit(DoomButton::Down)) == (hat >= 3 && hat <= 5));
        assert(bool(buttons & bit(DoomButton::Left)) == (hat >= 5 && hat <= 7));
        assert(bool(buttons & bit(DoomButton::Right)) == (hat >= 1 && hat <= 3));
    }
    report[8] = 8;
    report[1] = 95; report[2] = 161; report[3] = 161;
    assert(decodeDualSenseUsb(report, 64, buttons));
    assert(buttons == (bit(DoomButton::StrafeLeft) | bit(DoomButton::Down) | bit(DoomButton::Right)));
    report[1] = 96; report[2] = 160; report[3] = 96;
    assert(decodeDualSenseUsb(report, 64, buttons) && buttons == 0);
    report[8] = 0x78; report[9] = 0x2b; report[10] = 2; report[5] = 65;
    assert(decodeDualSenseUsb(report, 64, buttons));
    assert(buttons == (bit(DoomButton::A) | bit(DoomButton::B) | bit(DoomButton::Start) |
                       bit(DoomButton::Select) | bit(DoomButton::PreviousWeapon) |
                       bit(DoomButton::NextWeapon) | bit(DoomButton::Map) | bit(DoomButton::Run)));
    report[8] = 8; report[9] = 0; report[10] = 0; report[5] = 0;
    assert(decodeDualSenseUsb(report, 64, buttons) && buttons == 0);
    report[6] = 65;
    assert(decodeDualSenseUsb(report, 64, buttons) && buttons == bit(DoomButton::A));
    puts("DualSense USB report tests passed");
}
