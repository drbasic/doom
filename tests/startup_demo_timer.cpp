#include <cassert>
#include <cstdio>
#include "startup_demo_timer.h"
#include "gamepad_buttons.h"

int main() {
    StartupDemoTimer timer;
    assert(!timer.poll(60000, false));
    timer.start(100);
    assert(!timer.poll(30099, false));
    assert(timer.poll(30100, false));
    assert(!timer.poll(60100, false));
    timer.start(0);
    assert(!timer.poll(20, true));
    assert(!timer.poll(60000, false));
    timer.start(0);
    assert(!timer.poll(30000, true)); // Activity wins at the boundary.
    timer.start(UINT32_MAX - 9999);
    assert(!timer.poll(19999, false));
    assert(timer.poll(20000, false));
    timer.start(0); timer.cancel();
    assert(!timer.poll(30000, false));

    GamepadLink::InputState input{};
    input.flags = GamepadLink::Connected | GamepadLink::Fresh;
    input.ry = -100; // Resting bias observed on this controller.
    assert(!GamepadButtons::activity(input));
    input.buttons = 1;
    assert(GamepadButtons::activity(input));
    input.buttons = 0; input.lx = 160;
    assert(GamepadButtons::activity(input));
    input.lx = 0; input.rx = 65;
    assert(GamepadButtons::activity(input));
    input.rx = 0; input.r2 = 256;
    assert(GamepadButtons::activity(input));
    input.flags = GamepadLink::Connected;
    assert(!GamepadButtons::activity(input));
    std::puts("Startup demo timer and controller activity passed");
}
