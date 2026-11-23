#pragma once

#include <stdint.h>

class ModelDemo {
public:
    ModelDemo() = default;
    ~ModelDemo();
    bool start();
    void stop();
    void next(int direction, uint32_t age);
    void togglePoints() { points_ = !points_; }
    void draw(uint8_t* wire, uint32_t* palette, uint32_t age);
    using TriangleSink = void (*)(void*, const float (&vertices)[3][3], const uint8_t (&rgb)[3]);
    static bool readPose(const char* name, unsigned frame, TriangleSink sink, void* context);

private:
    struct Asset;
    Asset* current_ = nullptr;
    Asset* next_ = nullptr;
    uint16_t* depth_ = nullptr;
    void* projection_ = nullptr;
    uint16_t map_[2][512]{};
    uint32_t colors_[256]{};
    uint32_t changedAt_ = 0;
    uint32_t since_ = 0;
    int index_ = 0, nextIndex_ = 0;
    bool points_ = true;
};
