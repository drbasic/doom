#pragma once
#include <stdint.h>

// Only the initial unattended startup may replace a game with demos.
class StartupDemoTimer {
public:
    void start(uint32_t now) { start_ = now; armed_ = true; }
    void cancel() { armed_ = false; }
    bool poll(uint32_t now, bool usedController) {
        if (usedController) armed_ = false;
        if (!armed_ || uint32_t(now - start_) < 30000) return false;
        armed_ = false;
        return true;
    }
private:
    uint32_t start_ = 0;
    bool armed_ = false;
};
