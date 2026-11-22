#pragma once
#include <stdint.h>

enum { kDefaultAudioVolume = 1, kDefaultAudioGainQ15 = 33 };

#ifdef __cplusplus
class VolumeControl {
public:
    static constexpr unsigned kMaxLevel = 20;
    unsigned level() const { return level_; }

    bool update(uint8_t dpad, bool gameplay, uint32_t now) {
        const int direction = (dpad & 1) && !(dpad & 2) ? 1 : (dpad & 2) && !(dpad & 1) ? -1 : 0;
        if (!gameplay) {
            held_ = 0;
            blocked_ = direction != 0;
            return false;
        }
        if (!direction) { held_ = 0; blocked_ = false; return false; }
        if (blocked_) return false; // Require a release after leaving menu navigation.
        if (direction != held_) {
            held_ = direction; pressedAt_ = lastStep_ = now;
        } else {
            if (uint32_t(now - pressedAt_) < 400 || uint32_t(now - lastStep_) < 100) return false;
            lastStep_ = now;
        }
        const unsigned before = level_;
        if (direction > 0 && level_ < kMaxLevel) ++level_;
        if (direction < 0 && level_ > 0) --level_;
        return before != level_;
    }

    static int32_t gainQ15(unsigned level) {
        // 0=mute, 1≈-60 dB (the previous quiet startup level), 20=unity.
        static constexpr int32_t gains[] = {
            0, kDefaultAudioGainQ15, 47, 68, 98, 140, 202, 290, 416, 599, 861,
            1238, 1781, 2561, 3684, 5299, 7622, 10964, 15771, 22687, 32767
        };
        return gains[level > kMaxLevel ? kMaxLevel : level];
    }
private:
    unsigned level_ = kDefaultAudioVolume;
    int held_ = 0;
    bool blocked_ = false;
    uint32_t pressedAt_ = 0, lastStep_ = 0;
};
#endif
