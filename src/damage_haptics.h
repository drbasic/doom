#pragma once
#include <stdint.h>

struct DamagePulse {
    bool send = false;
    bool newHit = false;
    uint16_t durationMs = 0;
    uint8_t weak = 0;   // DualSense right motor in Bluepad32 4.1.
    uint8_t strong = 0; // DualSense left motor.
    uint16_t damage = 0;
};

// Collect every damage event, including several hits between rendered frames.
// No pointers into game actors are retained after the damage callback returns.
class DamageHaptics {
public:
    void hit(int healthLost, uint32_t relativeAngle, bool directional) {
        if (healthLost <= 0) return;
        // Bound the aggregate before multiplication, including pathological overkill.
        const int room = 1000 - damage_;
        const int amount = healthLost < room ? healthLost : room;
        if (!amount) return;
        int pan = 0;
        const unsigned phase = relativeAngle >> 22; // 0..1023, counterclockwise; +90 degrees is left.
        if (directional) {
            // Continuous triangular pan: front=0, left=+256, rear=0, right=-256.
            pan = phase < 256 ? int(phase) : phase < 768 ? 512 - int(phase) : int(phase) - 1024;
            if (phase > 256 && phase < 768) rearDamage_ += amount;
        }
        weightedPan_ += amount * pan;
        damage_ += amount;
    }

    DamagePulse poll(uint32_t now) {
        DamagePulse pulse;
        if (playing_ && uint32_t(now - start_) >= totalDuration_) playing_ = false;
        if (damage_) {
            const int pan = weightedPan_ / damage_;
            const int amplitude = damage_ >= 50 ? 255 : 56 + damage_ * 4;
            const int bounded = damage_ < 60 ? damage_ : 60;
            const unsigned duration = 100 + bounded * 6;
            weak_ = pan <= 0 ? amplitude : amplitude * (256 - pan) / 256;
            strong_ = pan >= 0 ? amplitude : amplitude * (256 + pan) / 256;
            second_ = rearDamage_ > 0 && rearDamage_ * 2 >= damage_;
            firstDuration_ = second_ ? duration / 2 : duration;
            secondAt_ = firstDuration_ + 60;
            totalDuration_ = second_ ? secondAt_ + duration - firstDuration_ : duration;
            start_ = now;
            playing_ = true;
            pulse.send = pulse.newHit = true;
            pulse.durationMs = firstDuration_; pulse.weak = weak_; pulse.strong = strong_;
            pulse.damage = damage_;
            damage_ = rearDamage_ = weightedPan_ = 0;
        } else if (second_) {
            const uint32_t elapsed = now - start_;
            if (elapsed >= secondAt_) {
                second_ = false;
                if (elapsed < totalDuration_) {
                    pulse.send = true;
                    pulse.durationMs = totalDuration_ - elapsed;
                    pulse.weak = weak_; pulse.strong = strong_;
                }
            }
        }
        return pulse;
    }

    bool active(uint32_t now) const {
        return damage_ || (playing_ && uint32_t(now - start_) < totalDuration_);
    }
    void clear() { damage_ = rearDamage_ = weightedPan_ = 0; second_ = playing_ = false; }

private:
    int damage_ = 0, rearDamage_ = 0, weightedPan_ = 0;
    uint32_t start_ = 0;
    unsigned firstDuration_ = 0, secondAt_ = 0, totalDuration_ = 0;
    uint8_t weak_ = 0, strong_ = 0;
    bool second_ = false, playing_ = false;
};

class PickupHaptics {
public:
    void pickedUp() { pending_ = true; }
    bool poll(uint32_t now, bool allowed) {
        const bool requested = pending_;
        pending_ = false; // Suppressed effects are dropped, never replayed after a hit or pause.
        if (!allowed || !requested || (sent_ && uint32_t(now - last_) < 120)) return false;
        last_ = now; sent_ = true;
        return true;
    }
    void clear() { pending_ = sent_ = false; }
private:
    bool pending_ = false, sent_ = false;
    uint32_t last_ = 0;
};
