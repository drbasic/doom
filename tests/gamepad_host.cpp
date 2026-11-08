#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <gamepad_host.h>
#include "gamepad_buttons.h"

namespace L = GamepadLink;

static L::Frame hello(uint32_t boot) {
    L::Frame f;
    f.type = L::Hello; f.length = 10; f.payload[3] = 32;
    L::write32(f.payload + 4, boot);
    return f;
}
static void state(L::Host& h, uint32_t now, bool fresh = true) {
    L::InputState s;
    s.flags = fresh ? L::Connected | L::Fresh : 0;
    s.lx = -512; s.r2 = 1023; s.buttons = 0x81;
    h.receive(L::stateFrame(s, 0), now);
}
static void ack(L::Host& h, const L::Frame& f, uint32_t now, uint8_t result = 0) {
    L::Frame a;
    a.type = L::Ack; a.length = 2; a.sequence = f.sequence;
    a.payload[0] = f.type; a.payload[1] = result;
    h.receive(a, now);
}
static void prime(L::Host& h, uint32_t now) {
    h.receive(hello(123), now); state(h, now);
    L::Frame frame;
    assert(h.poll(now, frame) && frame.type == L::Color);
    ack(h, frame, now);
}
static uint32_t mask(DoomButton b) { return uint32_t(1) << static_cast<unsigned>(b); }

int main() {
    L::Host host(100);
    assert(!host.ready(0) && !host.rumble(100, 50, 50, 0));
    prime(host, 0);
    assert(host.ready(149));
    assert(!host.ready(150) && host.input(150).buttons == 0 && host.input(150).r2 == 0);
    state(host, 150);
    assert(host.ready(150) && host.input(150).lx == -512);
    state(host, 151, false);
    assert(!host.ready(151) && host.input(151).flags == 0);

    // ACK type/sequence matching, byte-identical retries and a bounded retry count.
    L::Host retry(65535);
    prime(retry, 0);
    assert(retry.rumble(1000, 20, 30, 0));
    L::Frame first, frame;
    assert(retry.poll(1, first) && first.type == L::Rumble && first.sequence == 0);
    L::Frame wrong = first; ++wrong.sequence;
    ack(retry, wrong, 2);
    state(retry, 100);
    state(retry, 200);
    assert(!retry.poll(200, frame));
    state(retry, 201);
    assert(retry.poll(201, frame) && frame.sequence == first.sequence &&
           frame.type == first.type && !memcmp(frame.payload, first.payload, 4));
    state(retry, 300);
    state(retry, 401);
    assert(retry.poll(401, frame) && frame.sequence == first.sequence);
    state(retry, 500);
    state(retry, 601);
    assert(retry.poll(601, frame) && frame.type == L::Ping && frame.sequence != first.sequence);
    assert(retry.retries == 2 && retry.failures == 1);
    ack(retry, frame, 602, L::BadLength);
    assert(retry.lastResult == L::BadLength && retry.failures == 2);

    // A receiver reboot drops old effects and invalidates old held controls.
    L::Host boot;
    prime(boot, 0);
    assert(boot.rumble(100, 60, 60, 1));
    boot.receive(hello(124), 2);
    assert(!boot.ready(2));
    state(boot, 3);
    assert(boot.poll(3, frame) && frame.type == L::Color);
    assert(boot.boots == 2);
    ack(boot, frame, 4);
    assert(boot.rumble(100, 60, 60, 5));
    assert(boot.poll(5, frame) && frame.type == L::Rumble);
    state(boot, 6, false);
    assert(!boot.poll(7, frame)); // Cancel pending rumble; never retry on reconnect.
    state(boot, 8);
    assert(boot.poll(8, frame) && frame.type == L::Color);

    L::Host wrap;
    prime(wrap, 0xfffffff0u);
    assert(wrap.ready(100) && !wrap.ready(134));
    assert(wrap.rumble(0, 0, 0, 134)); // STOP is allowed without a live controller.
    assert(!wrap.rumble(2001, 1, 1, 134));

    // Mapping includes neutral-stick bias, hysteresis, diagonals and emergency release.
    GamepadButtons buttons;
    L::InputState s;
    s.flags = L::Connected | L::Fresh;
    s.lx = 20; s.ly = -12; s.rx = 8; s.ry = -100;
    assert(buttons.update(s) == 0);
    s.lx = -160;
    assert(buttons.update(s, false) == mask(DoomButton::StrafeLeft));
    s.lx = -130;
    assert(buttons.update(s, false) == mask(DoomButton::StrafeLeft));
    s.lx = -112;
    assert(buttons.update(s) == 0);
    s.lx = 0; s.ly = -512; s.rx = 512;
    assert(buttons.update(s, false) == mask(DoomButton::Up)); // RX is analog in game.
    s.flags = 0;
    assert(buttons.update(s) == 0);
    s = {}; s.flags = L::Connected | L::Fresh;
    s.buttons = 0x3ff; s.misc = 6; s.dpad = 9;
    const uint32_t mapped = buttons.update(s);
    assert(mapped & mask(DoomButton::Start));
    assert(mapped & mask(DoomButton::Select));
    assert(mapped & mask(DoomButton::A));
    assert(mapped & mask(DoomButton::B));
    assert(mapped & mask(DoomButton::Run));
    assert(mapped & mask(DoomButton::Map));
    assert(mapped & mask(DoomButton::PreviousWeapon));
    assert(mapped & mask(DoomButton::NextWeapon));
    assert(mapped & mask(DoomButton::Up));
    assert(mapped & mask(DoomButton::Left));
    s = {}; s.flags = L::Connected | L::Fresh; s.lx = -512;
    assert(buttons.update(s, true) == mask(DoomButton::Left));
    s.lx = 0; s.rx = 512;
    assert(buttons.update(s, true) == mask(DoomButton::Right));
    assert(buttons.update(s, false) == 0); // The same axis never emits digital turn in game.
    s.rx = 0; s.dpad = 1;
    assert(buttons.update(s, false) == 0); // D-pad up/down control volume during gameplay.
    assert(buttons.update(s, true) == mask(DoomButton::Up));
    MenuButtonRepeat repeat;
    assert(repeat.update(mask(DoomButton::Right), true, 0) == 0);
    assert(repeat.update(mask(DoomButton::Right), true, 399) == 0);
    assert(repeat.update(mask(DoomButton::Right), true, 400) == mask(DoomButton::Right));
    assert(repeat.update(mask(DoomButton::Right), true, 499) == 0);
    assert(repeat.update(mask(DoomButton::Right), true, 500) == mask(DoomButton::Right));
    assert(repeat.update(mask(DoomButton::Right), false, 600) == 0);
    assert(repeat.update(mask(DoomButton::Right), true, 700) == 0);
    assert(GamepadButtons::analogTurn(8) == 0);
    assert(GamepadButtons::analogTurn(-64) == 0);
    assert(GamepadButtons::analogTurn(64) == 0);
    assert(GamepadButtons::analogTurn(65) > 0);
    assert(GamepadButtons::analogTurn(128) < GamepadButtons::analogTurn(256));
    assert(GamepadButtons::analogTurn(256) < GamepadButtons::analogTurn(512));
    assert(GamepadButtons::analogTurn(512) == 32767);
    assert(GamepadButtons::analogTurn(-512) == -32767);
    assert(GamepadButtons::analogTurn(-32768) == -32767);
    assert(GamepadButtons::analogTurn(INT_MIN) == -32767);
    assert(GamepadButtons::analogTurn(INT_MAX) == 32767);
    for (int value = 0; value <= 512; ++value)
        assert(GamepadButtons::analogTurn(-value) == -GamepadButtons::analogTurn(value));
    puts("Gamepad host: timeout/reboot release, retries, ACK matching and controls passed");
}
