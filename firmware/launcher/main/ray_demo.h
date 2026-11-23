#pragma once

#include <stdint.h>

class RayDemo {
public:
    ~RayDemo();
    bool start();
    void stop();
    void draw(uint16_t* wire, uint32_t* palette);

private:
    struct Scene;
    Scene* scene_ = nullptr;
};
