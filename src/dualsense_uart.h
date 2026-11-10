#pragma once
#include <Arduino.h>
#include <IDoomInput.h>
#include <gamepad_host.h>
#include "gamepad_buttons.h"
#include "volume_control.h"

class DualSenseUart final : public IDoomInput {
public:
    void begin() override;
    void service();
    void update() override;
    bool down(DoomButton b) override { return current_ & mask(b); }
    bool pressed(DoomButton b) override { return ((current_ & ~previous_) | repeated_) & mask(b); }
    bool released(DoomButton b) override { return (previous_ & ~current_) & mask(b); }
    bool ready() const { return host_.ready(millis()); }
    int analogTurn() const { return GamepadButtons::analogTurn(host_.input(millis()).rx); }
    unsigned volumeLevel() const { return volume_.level(); }
    bool active() const { return GamepadButtons::activity(host_.input(millis())); }
    bool hasUserActivity() const { return userActivity_; }
    void rumble(uint16_t duration, uint8_t weak, uint8_t strong) { host_.rumble(duration, weak, strong, millis()); }
    void color(uint8_t red, uint8_t green, uint8_t blue) { host_.color(red, green, blue); }
private:
    static uint32_t mask(DoomButton b) { return uint32_t(1) << static_cast<unsigned>(b); }
    HardwareSerial uart_{1};
    GamepadLink::Host host_;
    GamepadLink::Parser parser_;
    GamepadButtons buttons_;
    MenuButtonRepeat menuRepeat_;
    VolumeControl volume_;
    uint32_t current_ = 0, previous_ = 0, lastByte_ = 0, lastReport_ = 0;
    uint32_t repeated_ = 0;
    bool wasReady_ = false;
    bool userActivity_ = false;
};
