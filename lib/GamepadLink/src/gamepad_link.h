#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace GamepadLink {
constexpr uint8_t kVersion = 1;
constexpr size_t kMaxPayload = 32;
constexpr size_t kMaxRaw = 5 + kMaxPayload + 2;
constexpr size_t kMaxWire = kMaxRaw + 2;
constexpr uint32_t kStatePeriodMs = 10;
constexpr uint32_t kInputTimeoutMs = 250;
constexpr uint32_t kHostTimeoutMs = 500;
constexpr uint32_t kCommandLifetimeMs = 2000;
constexpr uint16_t kMaxRumbleMs = 2000;

enum Type : uint8_t { Hello = 1, State = 2, Battery = 3, Ping = 0x10, Rumble = 0x11, Color = 0x12, Ack = 0x80 };
enum Result : uint8_t { Ok = 0, Unsupported = 1, BadLength = 2, NotConnected = 3,
                        BadValue = 4, SequenceConflict = 5 };
enum StateFlags : uint8_t { Connected = 1, Fresh = 2 };
constexpr uint8_t kBatteryUnknown = 255;

inline uint16_t read16(const uint8_t* p) { return uint16_t(p[0]) | uint16_t(p[1]) << 8; }
inline uint32_t read32(const uint8_t* p) { return uint32_t(read16(p)) | uint32_t(read16(p + 2)) << 16; }
inline void write16(uint8_t* p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
inline void write32(uint8_t* p, uint32_t v) { write16(p, v); write16(p + 2, v >> 16); }
inline int16_t readSigned16(const uint8_t* p) {
    const uint16_t v = read16(p);
    return v < 0x8000 ? int16_t(v) : int16_t(int32_t(v) - 65536);
}

inline uint16_t crc16(const uint8_t* data, size_t size) {
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < size; ++i) {
        crc ^= uint16_t(data[i]) << 8;
        for (unsigned b = 0; b < 8; ++b)
            crc = crc & 0x8000 ? uint16_t((crc << 1) ^ 0x1021) : uint16_t(crc << 1);
    }
    return crc;
}

struct Frame {
    uint8_t type = 0;
    uint16_t sequence = 0;
    uint8_t length = 0;
    uint8_t payload[kMaxPayload] = {};
};

// COBS plus a zero delimiter. No packed structs, heap allocation or native endian assumptions.
inline size_t encode(const Frame& frame, uint8_t* wire, size_t capacity) {
    if (frame.length > kMaxPayload || capacity < size_t(frame.length) + 9) return 0;
    uint8_t raw[kMaxRaw] = {kVersion, frame.type, 0, 0, frame.length};
    write16(raw + 2, frame.sequence);
    memcpy(raw + 5, frame.payload, frame.length);
    const size_t rawSize = 7 + frame.length;
    write16(raw + rawSize - 2, crc16(raw, rawSize - 2));
    size_t codeAt = 0, out = 1;
    uint8_t code = 1;
    for (size_t i = 0; i < rawSize; ++i) {
        if (raw[i]) { wire[out++] = raw[i]; ++code; }
        else { wire[codeAt] = code; codeAt = out++; code = 1; }
    }
    wire[codeAt] = code;
    wire[out++] = 0;
    return out;
}

inline bool decode(const uint8_t* wire, size_t size, Frame& frame) {
    if (!wire || !size || size > kMaxRaw + 1) return false;
    uint8_t raw[kMaxRaw];
    size_t in = 0, out = 0;
    while (in < size) {
        const uint8_t code = wire[in++];
        if (!code || in + code - 1 > size) return false;
        for (unsigned i = 1; i < code; ++i) {
            if (out == sizeof(raw) || !wire[in]) return false;
            raw[out++] = wire[in++];
        }
        if (code < 255 && in < size) {
            if (out == sizeof(raw)) return false;
            raw[out++] = 0;
        }
    }
    if (out < 7 || raw[0] != kVersion || raw[4] > kMaxPayload ||
        out != size_t(raw[4]) + 7 || read16(raw + out - 2) != crc16(raw, out - 2)) return false;
    frame.type = raw[1];
    frame.sequence = read16(raw + 2);
    frame.length = raw[4];
    memcpy(frame.payload, raw + 5, frame.length);
    return true;
}

class Parser {
public:
    bool feed(uint8_t byte, Frame& frame) {
        if (!byte) {
            const bool candidate = size_ || overflow_;
            const bool valid = !overflow_ && size_ && decode(bytes_, size_, frame);
            if (candidate && !valid) ++rejected;
            reset();
            return valid;
        }
        if (size_ < sizeof(bytes_) && !overflow_) bytes_[size_++] = byte;
        else overflow_ = true;
        return false;
    }
    void reset() { size_ = 0; overflow_ = false; }
    uint32_t rejected = 0;
private:
    uint8_t bytes_[kMaxRaw + 1] = {};
    size_t size_ = 0;
    bool overflow_ = false;
};

struct InputState {
    uint8_t flags = 0, dpad = 0;
    uint16_t buttons = 0, misc = 0;
    int16_t lx = 0, ly = 0, rx = 0, ry = 0;
    uint16_t l2 = 0, r2 = 0;
    uint32_t sampleMs = 0;
    uint16_t sampleSequence = 0;
};

inline Frame stateFrame(const InputState& state, uint16_t sequence) {
    Frame f;
    f.type = State; f.sequence = sequence; f.length = 24;
    uint8_t* p = f.payload;
    p[0] = state.flags; p[1] = state.dpad;
    write16(p + 2, state.buttons); write16(p + 4, state.misc);
    write16(p + 6, uint16_t(state.lx)); write16(p + 8, uint16_t(state.ly));
    write16(p + 10, uint16_t(state.rx)); write16(p + 12, uint16_t(state.ry));
    write16(p + 14, state.l2); write16(p + 16, state.r2);
    write32(p + 18, state.sampleMs); write16(p + 22, state.sampleSequence);
    return f;
}

inline bool readState(const Frame& f, InputState& state) {
    if (f.type != State || f.length != 24) return false;
    const uint8_t* p = f.payload;
    state.flags = p[0]; state.dpad = p[1];
    state.buttons = read16(p + 2); state.misc = read16(p + 4);
    state.lx = readSigned16(p + 6); state.ly = readSigned16(p + 8);
    state.rx = readSigned16(p + 10); state.ry = readSigned16(p + 12);
    state.l2 = read16(p + 14); state.r2 = read16(p + 16);
    state.sampleMs = read32(p + 18); state.sampleSequence = read16(p + 22);
    return true;
}

inline Frame batteryFrame(uint8_t percent, uint16_t sequence) {
    Frame f;
    f.type = Battery;
    f.sequence = sequence;
    f.length = 1;
    f.payload[0] = percent;
    return f;
}

struct Action {
    uint8_t type = 0;
    uint16_t durationMs = 0;
    uint8_t weak = 0, strong = 0, red = 0, green = 0, blue = 0;
};

// Transport-independent command validation, duplicate suppression and output watchdog.
class Commands {
public:
    Frame handle(const Frame& request, bool available, uint32_t now, Action& action) {
        action = {};
        Frame ack;
        ack.type = Ack; ack.sequence = request.sequence; ack.length = 2;
        ack.payload[0] = request.type;
        for (const auto& entry : recent_) {
            if (!entry.valid || uint32_t(now - entry.time) > kCommandLifetimeMs ||
                entry.request.sequence != request.sequence) continue;
            const bool same = request.type == entry.request.type && request.length == entry.request.length &&
                request.length <= kMaxPayload && !memcmp(request.payload, entry.request.payload, request.length);
            ack.payload[1] = same ? entry.result : SequenceConflict;
            if (same && entry.result == Ok) touch(now);
            return ack;
        }
        Result result = Ok;
        if (request.type == Ping) {
            if (request.length) result = BadLength;
        } else if (request.type == Rumble) {
            if (request.length != 4) result = BadLength;
            else {
                const uint16_t duration = read16(request.payload);
                if (duration > kMaxRumbleMs) result = BadValue;
                else if (duration && (request.payload[2] || request.payload[3]) && !available)
                    result = NotConnected;
                else {
                    action.type = Rumble;
                    action.durationMs = duration;
                    action.weak = request.payload[2]; action.strong = request.payload[3];
                    rumbling_ = duration && (action.weak || action.strong);
                    rumbleStart_ = now; rumbleDuration_ = duration;
                }
            }
        } else if (request.type == Color) {
            if (request.length != 3) result = BadLength;
            else if (!available) result = NotConnected;
            else {
                action.type = Color;
                action.red = request.payload[0]; action.green = request.payload[1]; action.blue = request.payload[2];
            }
        } else result = Unsupported;
        if (result == Ok) touch(now);
        ack.payload[1] = result;
        recent_[next_] = {true, request, result, now};
        next_ = (next_ + 1) % 8;
        return ack;
    }
    bool shouldStop(uint32_t now, bool available) {
        if (!rumbling_) return false;
        if (available && hostAlive(now) && uint32_t(now - rumbleStart_) < rumbleDuration_) return false;
        rumbling_ = false;
        return true;
    }
    bool hostAlive(uint32_t now) const { return seen_ && uint32_t(now - lastHost_) < kHostTimeoutMs; }
    void disconnected() { rumbling_ = false; }
private:
    struct Entry { bool valid; Frame request; Result result; uint32_t time; };
    Entry recent_[8] = {};
    unsigned next_ = 0;
    bool seen_ = false, rumbling_ = false;
    uint32_t lastHost_ = 0, rumbleStart_ = 0;
    uint16_t rumbleDuration_ = 0;
    void touch(uint32_t now) { seen_ = true; lastHost_ = now; }
};
} // namespace GamepadLink
