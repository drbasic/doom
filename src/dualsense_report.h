#pragma once

#include <stddef.h>
#include <stdint.h>
#include <IDoomInput.h>

// DualSense USB input report 0x01, 64 bytes. Layout documented by Sony's
// Linux driver: drivers/hid/hid-playstation.c (dualsense_input_report).
inline bool decodeDualSenseUsb(const uint8_t* data, size_t size, uint32_t& buttons) {
    if (!data || size != 64 || data[0] != 0x01) return false;
    uint32_t state = 0;
    const auto set = [&state](DoomButton button, bool held) {
        if (held) state |= uint32_t(1) << static_cast<unsigned>(button);
    };
    const unsigned hat = data[8] & 15;
    set(DoomButton::Up, data[2] < 96 || hat == 0 || hat == 1 || hat == 7);
    set(DoomButton::Down, data[2] > 160 || (hat >= 3 && hat <= 5));
    set(DoomButton::Left, data[3] < 96 || (hat >= 5 && hat <= 7));
    set(DoomButton::Right, data[3] > 160 || (hat >= 1 && hat <= 3));
    set(DoomButton::StrafeLeft, data[1] < 96);
    set(DoomButton::StrafeRight, data[1] > 160);
    set(DoomButton::A, data[6] > 64 || (data[9] & 8)); // R2: fire
    set(DoomButton::B, data[8] & 0x10); // Square: use
    set(DoomButton::Start, data[8] & 0x20); // Cross: confirm
    set(DoomButton::Select, (data[8] & 0x40) || (data[9] & 0x20));
    set(DoomButton::Run, data[5] > 64 || (data[9] & 0x44)); // L2 / L3
    set(DoomButton::Map, data[10] & 2); // Touchpad click
    set(DoomButton::PreviousWeapon, data[9] & 1);
    set(DoomButton::NextWeapon, data[9] & 2);
    buttons = state;
    return true;
}
