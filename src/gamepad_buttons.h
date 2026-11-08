#pragma once
#include <IDoomInput.h>
#include <gamepad_link.h>

class GamepadButtons {
public:
    static bool activity(const GamepadLink::InputState& s) {
        if ((s.flags & 3) != 3) return false;
        return s.buttons || s.misc || s.dpad || s.l2 >= 256 || s.r2 >= 256 ||
            s.lx <= -160 || s.lx >= 160 || s.ly <= -160 || s.ly >= 160 ||
            analogTurn(s.rx) != 0 || s.ry <= -160 || s.ry >= 160;
    }
    uint32_t update(const GamepadLink::InputState& s, bool navigation = true) {
        using namespace GamepadLink;
        if ((s.flags & (Connected | Fresh)) != (Connected | Fresh)) {
            horizontal_ = vertical_ = menuTurn_ = 0;
            return 0;
        }
        horizontal_ = axis(s.lx, horizontal_);
        vertical_ = axis(s.ly, vertical_);
        menuTurn_ = navigation ? axis(s.rx, menuTurn_) : 0;
        uint32_t held = 0;
        const auto set = [&held](DoomButton b, bool active) {
            if (active) held |= uint32_t(1) << static_cast<unsigned>(b);
        };
        set(DoomButton::Up, vertical_ < 0 || (navigation && (s.dpad & 1)));
        set(DoomButton::Down, vertical_ > 0 || (navigation && (s.dpad & 2)));
        set(DoomButton::Left, (s.dpad & 8) || (navigation && (horizontal_ < 0 || menuTurn_ < 0)));
        set(DoomButton::Right, (s.dpad & 4) || (navigation && (horizontal_ > 0 || menuTurn_ > 0)));
        set(DoomButton::StrafeLeft, !navigation && horizontal_ < 0);
        set(DoomButton::StrafeRight, !navigation && horizontal_ > 0);
        set(DoomButton::A, s.r2 >= 256 || (s.buttons & (1 << 7)));
        set(DoomButton::B, s.buttons & (1 << 2));
        set(DoomButton::Start, s.buttons & 1);
        set(DoomButton::Select, (s.buttons & 2) || (s.misc & 4));
        set(DoomButton::Run, s.l2 >= 256 || (s.buttons & ((1 << 6) | (1 << 8))));
        set(DoomButton::Map, s.misc & 2);
        set(DoomButton::PreviousWeapon, s.buttons & (1 << 4));
        set(DoomButton::NextWeapon, s.buttons & (1 << 5));
        return held;
    }
    static int analogTurn(int value) {
        // Keep the resting bias out; rescale the remaining travel continuously.
        if (value <= -512) return -32767;
        if (value >= 512) return 32767;
        const int magnitude = value < 0 ? -value : value;
        if (magnitude <= 64) return 0;
        const int normalized = (magnitude - 64) * 32767 / (512 - 64);
        return value < 0 ? -normalized : normalized;
    }
private:
    static int axis(int value, int previous) {
        if (value <= -160) return -1;
        if (value >= 160) return 1;
        if (previous < 0 && value < -112) return -1;
        if (previous > 0 && value > 112) return 1;
        return 0;
    }
    int horizontal_ = 0, vertical_ = 0, menuTurn_ = 0;
};

class MenuButtonRepeat {
public:
    uint32_t update(uint32_t buttons, bool navigation, uint32_t now) {
        const uint32_t arrows = navigation ? buttons & 15u : 0;
        if (arrows != held_) {
            held_ = arrows; pressedAt_ = lastRepeat_ = now;
            return 0; // Initial keydowns come from the ordinary button edges.
        }
        if (!arrows || uint32_t(now - pressedAt_) < 400 || uint32_t(now - lastRepeat_) < 100) return 0;
        lastRepeat_ = now;
        return arrows;
    }
private:
    uint32_t held_ = 0, pressedAt_ = 0, lastRepeat_ = 0;
};
