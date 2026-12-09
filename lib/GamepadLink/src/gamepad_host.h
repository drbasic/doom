#pragma once
#include "gamepad_link.h"

namespace GamepadLink {
constexpr uint32_t kStateTimeoutMs = 150;
constexpr uint32_t kBatteryTimeoutMs = 3000;

// Single-command reliable sender. State reception is independent of ACKs.
class Host {
public:
    explicit Host(uint16_t initialSequence = 0) : sequence_(initialSequence) {}

    void receive(const Frame& frame, uint32_t now) {
        if (frame.type == Hello && frame.length == 10 && frame.payload[3] >= 24) {
            const uint32_t boot = read32(frame.payload + 4);
            if (!bootSeen_ || boot != bootId_) {
                bootSeen_ = true; bootId_ = boot;
                battery_ = kBatteryUnknown;
                stateSeen_ = false; pending_ = false; rumbleQueued_ = false;
                colorDirty_ = true;
                ++boots;
            }
        } else if (frame.type == State) {
            InputState state;
            if (!readState(frame, state)) return;
            const bool wasReady = ready(now);
            state_ = state; stateSeen_ = true; stateTime_ = now;
            if (!wasReady && ready(now)) colorDirty_ = true;
            if (!wasReady || !ready(now)) battery_ = kBatteryUnknown;
            if (!ready(now)) cancelRumble();
            ++states;
        } else if (frame.type == Battery && frame.length == 1 && ready(now)) {
            const uint8_t percent = frame.payload[0];
            if (percent <= 100 || percent == kBatteryUnknown) {
                battery_ = percent;
                batteryTime_ = now;
            }
        } else if (frame.type == Ack && frame.length == 2 && pending_ &&
                   frame.sequence == request_.sequence && frame.payload[0] == request_.type) {
            lastResult = frame.payload[1];
            if (lastResult) ++failures;
            else ++acknowledged;
            pending_ = false;
        }
    }

    bool ready(uint32_t now) const {
        return stateSeen_ && uint32_t(now - stateTime_) < kStateTimeoutMs &&
            (state_.flags & (Connected | Fresh)) == (Connected | Fresh);
    }
    InputState input(uint32_t now) const { return ready(now) ? state_ : InputState{}; }
    int batteryPercent(uint32_t now) const {
        if (!ready(now) || uint32_t(now - batteryTime_) >= kBatteryTimeoutMs || battery_ == kBatteryUnknown)
            return -1;
        return battery_;
    }

    bool rumble(uint16_t duration, uint8_t weak, uint8_t strong, uint32_t now) {
        if (duration > kMaxRumbleMs || (duration && (weak || strong) && !ready(now))) return false;
        rumbleDuration_ = duration; weak_ = weak; strong_ = strong; rumbleQueued_ = true;
        return true;
    }
    void color(uint8_t red, uint8_t green, uint8_t blue) {
        if (red != red_ || green != green_ || blue != blue_) {
            red_ = red; green_ = green; blue_ = blue; colorDirty_ = true;
        }
    }

    bool poll(uint32_t now, Frame& frame) {
        if (!ready(now)) cancelRumble();
        if (pending_) {
            if (uint32_t(now - lastSend_) < 200) return false;
            if (attempts_ < 3) {
                ++attempts_; ++retries; lastSend_ = now; frame = request_; return true;
            }
            pending_ = false;
            ++failures;
        }
        Frame next;
        if (rumbleQueued_) {
            next.type = Rumble; next.length = 4;
            write16(next.payload, rumbleDuration_);
            next.payload[2] = weak_; next.payload[3] = strong_;
            rumbleQueued_ = false;
        } else if (colorDirty_ && ready(now)) {
            next.type = Color; next.length = 3;
            next.payload[0] = red_; next.payload[1] = green_; next.payload[2] = blue_;
            colorDirty_ = false;
        } else if (!sent_ || uint32_t(now - lastSend_) >= 100) next.type = Ping;
        else return false;
        next.sequence = sequence_++;
        request_ = next; pending_ = true; attempts_ = 1;
        sent_ = true; lastSend_ = now; frame = next;
        return true;
    }

    uint32_t states = 0, acknowledged = 0, retries = 0, failures = 0, boots = 0;
    uint8_t lastResult = Ok;
private:
    void cancelRumble() {
        if (rumbleQueued_ && rumbleDuration_ && (weak_ || strong_)) rumbleQueued_ = false;
        if (pending_ && request_.type == Rumble && read16(request_.payload) &&
            (request_.payload[2] || request_.payload[3])) pending_ = false;
    }
    InputState state_;
    Frame request_;
    uint16_t sequence_ = 0, rumbleDuration_ = 0;
    uint32_t stateTime_ = 0, batteryTime_ = 0, lastSend_ = 0, bootId_ = 0;
    unsigned attempts_ = 0;
    bool stateSeen_ = false, bootSeen_ = false, pending_ = false, sent_ = false;
    bool rumbleQueued_ = false, colorDirty_ = true;
    uint8_t battery_ = kBatteryUnknown;
    uint8_t weak_ = 0, strong_ = 0, red_ = 0, green_ = 40, blue_ = 160;
};
} // namespace GamepadLink
