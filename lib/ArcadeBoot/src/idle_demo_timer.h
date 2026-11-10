#pragma once
#include <stdint.h>

class IdleDemoTimer {
public:
    void start(uint32_t now) { last_ = now; fired_ = false; }
    bool poll(uint32_t now, bool active, bool showingDemo) {
        if (active || showingDemo) { last_ = now; fired_ = false; return false; }
        if (fired_ || uint32_t(now-last_) < 30000) return false;
        fired_ = true;
        return true;
    }
private:
    uint32_t last_ = 0;
    bool fired_ = false;
};

class ArcadeExitHold {
public:
    bool update(bool pressed, uint32_t now) {
        if (!pressed) { held_ = fired_ = false; return false; }
        if (!held_) { held_ = true; since_ = now; }
        if (!fired_ && uint32_t(now-since_) >= 2000) { fired_ = true; return true; }
        return false;
    }
private:
    uint32_t since_ = 0;
    bool held_ = false, fired_ = false;
};
