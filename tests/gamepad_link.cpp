#include <assert.h>
#include <stdio.h>
#include <gamepad_link.h>

namespace L = GamepadLink;

static L::Frame rumble(uint16_t seq, uint16_t duration = 1000) {
    L::Frame f;
    f.type = L::Rumble; f.sequence = seq; f.length = 4;
    L::write16(f.payload, duration); f.payload[2] = 60; f.payload[3] = 120;
    return f;
}

static void framing() {
    assert(L::crc16(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0x29b1);
    // Independently generated with Python struct + binascii.crc_hqx.
    L::Frame ping;
    ping.type = L::Ping;
    const uint8_t golden[] = {3, 1, 0x10, 1, 1, 3, 0xfa, 0xa0, 0};
    uint8_t encoded[L::kMaxWire];
    assert(L::encode(ping, encoded, sizeof(encoded)) == sizeof(golden));
    assert(!memcmp(encoded, golden, sizeof(golden)));
    uint32_t random = 42;
    for (unsigned trial = 0; trial < 10000; ++trial) {
        L::Frame f, got;
        f.type = trial % 256; f.sequence = trial; f.length = trial % 33;
        for (unsigned i = 0; i < f.length; ++i) {
            random = random * 1664525 + 1013904223;
            f.payload[i] = trial % 3 ? random >> 24 : 0;
        }
        uint8_t wire[L::kMaxWire];
        const size_t size = L::encode(f, wire, sizeof(wire));
        assert(size == size_t(f.length) + 9 && wire[size - 1] == 0);
        for (size_t i = 0; i + 1 < size; ++i) assert(wire[i] != 0);
        assert(L::decode(wire, size - 1, got));
        assert(f.type == got.type && f.sequence == got.sequence && f.length == got.length);
        assert(!memcmp(f.payload, got.payload, f.length));
        L::Parser parser;
        for (size_t i = 0; i < size; ++i) assert(parser.feed(wire[i], got) == (i + 1 == size));
        assert(!L::encode(f, wire, size - 1));
    }
    L::Frame f = rumble(0x1234), got;
    uint8_t wire[L::kMaxWire];
    const size_t size = L::encode(f, wire, sizeof(wire));
    for (size_t i = 0; i + 1 < size; ++i) {
        for (unsigned bit = 0; bit < 8; ++bit) {
            uint8_t corrupt[L::kMaxWire]; memcpy(corrupt, wire, size);
            corrupt[i] ^= 1 << bit;
            assert(!L::decode(corrupt, size - 1, got));
        }
    }
    L::Parser parser;
    for (unsigned i = 0; i < 1000; ++i) assert(!parser.feed(0xff, got));
    assert(!parser.feed(0, got) && parser.rejected == 1);
    for (size_t i = 0; i < size; ++i) assert(parser.feed(wire[i], got) == (i + 1 == size));
    // A lost delimiter discards the concatenated candidates; the next packet recovers.
    for (size_t i = 0; i + 1 < size; ++i) assert(!parser.feed(wire[i], got));
    for (size_t i = 0; i < size; ++i) assert(!parser.feed(wire[i], got));
    for (size_t i = 0; i < size; ++i) assert(parser.feed(wire[i], got) == (i + 1 == size));
    assert(!L::decode(nullptr, 1, got));
    f.length = 33;
    assert(!L::encode(f, wire, sizeof(wire)));
    // Untrusted traffic, including empty, oversized and invalid COBS candidates.
    for (unsigned i = 0; i < 200000; ++i) {
        random = random * 1664525 + 1013904223;
        parser.feed(random >> 24, got);
    }
}

static void commands() {
    L::Commands c;
    L::Action action;
    L::Frame f = rumble(1);
    auto ack = c.handle(f, true, 100, action);
    assert(ack.type == L::Ack && ack.sequence == 1 && ack.payload[0] == L::Rumble && ack.payload[1] == L::Ok);
    assert(action.type == L::Rumble && action.durationMs == 1000);
    ack = c.handle(f, true, 300, action);
    assert(ack.payload[1] == L::Ok && action.type == 0); // Retry refreshes heartbeat, not the effect.
    assert(!c.shouldStop(799, true));
    assert(c.shouldStop(800, true)); // No host heartbeat for 500 ms.
    assert(!c.shouldStop(801, true));
    f.payload[3]++;
    assert(c.handle(f, true, 802, action).payload[1] == L::SequenceConflict && !action.type);
    assert(c.handle(f, true, 2101, action).payload[1] == L::Ok && action.type == L::Rumble);
    assert(c.shouldStop(2102, false)); // Bluetooth disconnect / stale data.
    f = rumble(2, 2001);
    assert(c.handle(f, true, 2200, action).payload[1] == L::BadValue && !action.type);
    f = rumble(3);
    assert(c.handle(f, false, 2300, action).payload[1] == L::NotConnected && !action.type);
    f = rumble(4, 0);
    assert(c.handle(f, false, 2400, action).payload[1] == L::Ok && action.type == L::Rumble);
    f = rumble(5); f.length = 3;
    assert(c.handle(f, true, 2500, action).payload[1] == L::BadLength && !action.type);
    f.type = 0x70;
    assert(c.handle(f, true, 2600, action).payload[1] == L::SequenceConflict);
    f.sequence = 6;
    assert(c.handle(f, true, 2700, action).payload[1] == L::Unsupported);
    f = {}; f.type = L::Color; f.sequence = 7; f.length = 3;
    f.payload[0] = 20; f.payload[1] = 40; f.payload[2] = 80;
    assert(c.handle(f, true, 2800, action).payload[1] == L::Ok && action.type == L::Color && action.blue == 80);
    f.sequence = 8;
    assert(c.handle(f, false, 2900, action).payload[1] == L::NotConnected);
    f.sequence = 9; f.length = 0; f.type = L::Ping;
    assert(c.handle(f, false, 3000, action).payload[1] == L::Ok && !action.type);
    assert(c.hostAlive(3499) && !c.hostAlive(3500));
    // Effect duration is a separate deadline, even when the host keeps pinging.
    f = rumble(10, 100);
    c.handle(f, true, 4000, action);
    assert(!c.shouldStop(4099, true) && c.shouldStop(4100, true));
    // Both clocks and sequence numbers may wrap.
    L::Commands wrap;
    f = rumble(65535, 200);
    wrap.handle(f, true, 0xfffffff0u, action);
    assert(wrap.hostAlive(20) && !wrap.shouldStop(20, true));
    assert(wrap.shouldStop(200, true));
}

static void states() {
    L::InputState in, out;
    in.flags = L::Connected | L::Fresh; in.dpad = 4; in.buttons = 0x123; in.misc = 7;
    in.lx = -512; in.ly = 512; in.rx = -1; in.ry = 0; in.l2 = 1023; in.r2 = 0;
    in.sampleMs = 0xfedcba98; in.sampleSequence = 65535;
    L::Frame frame = L::stateFrame(in, 1234);
    assert(L::readState(frame, out));
    assert(out.flags == in.flags && out.dpad == 4 && out.buttons == 0x123 && out.misc == 7);
    assert(out.lx == -512 && out.ly == 512 && out.rx == -1 && out.ry == 0);
    assert(out.l2 == 1023 && out.r2 == 0 && out.sampleMs == in.sampleMs && out.sampleSequence == 65535);
    frame.length = 23;
    assert(!L::readState(frame, out));
}

int main() { framing(); commands(); states(); puts("GamepadLink: framing, corruption recovery, commands and watchdogs passed"); }
