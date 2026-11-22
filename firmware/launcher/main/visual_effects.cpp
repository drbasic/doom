#include "visual_effects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include "launcher_screen.h"
#include "morph_points.h"
#include "portrait_panel_layout.h"

namespace {

constexpr uint32_t EffectMs = 60000;
constexpr uint32_t FadeMs = 400;
constexpr float Pi = 3.14159265358979323846f;
constexpr float MorphCameraDistance = 180.0f;

constexpr struct {
    const char* title;
    const char* command;
} Effects[] = {
    {"FLAME", "flame"}, {"AURORA", "aurora"}, {"PLASMA", "plasma"},
    {"STARFIELD", "starfield"}, {"NEON TUNNEL", "tunnel"},
    {"LIQUID METAL", "metal"}, {"JELLYFISH", "jellyfish"}, {"MAGNETIC STORM", "magnetic"},
    {"NEON SURF", "surf"}, {"KALEIDOSCOPE", "kaleidoscope"},
    {"NEON RAIN", "rain"}, {"LUNAR ECLIPSE", "eclipse"},
    {"INK IN WATER", "ink"}, {"CIRCUIT PULSE", "circuit"},
    {"3D MORPH", "morph"},
};
static_assert(sizeof(Effects) / sizeof(Effects[0]) == EffectCount, "Effect metadata must match VisualEffect");

using Rgb = LauncherScreen::Rgb;
struct Stop { int at; Rgb color; };

uint32_t randomStep(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

struct MorphPose {
    int shape, next;
    float progress, earthTurn;
    int64_t start, transition, end;
};

using MorphOrder = std::array<uint8_t, MorphGeometry::ShapeCount>;

MorphOrder shuffledMorphOrder(uint32_t seed, uint32_t round) {
    uint32_t rng = seed + 0x9e3779b9u * (round + 1);
    if (!rng) rng = 1;
    MorphOrder order;
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    for (size_t i = order.size() - 1; i > 0; --i)
        std::swap(order[i], order[randomStep(rng) % (i + 1)]);
    return order;
}

MorphOrder morphOrder(uint32_t seed, uint32_t round) {
    static_assert(MorphGeometry::ShapeCount >= 3);
    auto order = shuffledMorphOrder(seed, round);
    // Swap only the first two entries so the previous round's last entry stays predictable.
    if (order.front() == shuffledMorphOrder(seed, round - 1).back())
        std::swap(order[0], order[1]);
    return order;
}

float smootherStep(float t) {
    return std::clamp(t * t * t * (t * (6 * t - 15) + 10), 0.0f, 1.0f);
}

MorphPose morphPose(int64_t timeMs, uint32_t seed) {
    constexpr int holdMs = 1500, transitionMs = 1800, periodMs = holdMs + transitionMs;
    constexpr int earthExtraMs = 2800;
    constexpr int roundMs = MorphGeometry::ShapeCount * periodMs + earthExtraMs;
    const int64_t round = (timeMs >= 0 ? timeMs : timeMs - roundMs + 1) / roundMs;
    const auto order = morphOrder(seed, round);
    const int earthSlot = std::find(order.begin(), order.end(), MorphGeometry::EarthShape) - order.begin();
    const int time = timeMs - round * roundMs;
    const int earthStart = earthSlot * periodMs;
    const int earthEnd = earthStart + periodMs + earthExtraMs;
    const bool onEarth = time >= earthStart && time < earthEnd;
    const int adjusted = time >= earthEnd ? time - earthExtraMs : time;
    const int slot = onEarth ? earthSlot : adjusted / periodMs;
    const int hold = holdMs + (onEarth ? earthExtraMs : 0);
    const int phase = onEarth ? time - earthStart : adjusted % periodMs;
    const float progress = std::max(0, phase - hold) / float(transitionMs);
    const float turn = onEarth ? smootherStep(std::min(phase, hold) / float(hold)) : 0;
    const int next = slot + 1 < MorphGeometry::ShapeCount ? order[slot + 1] : morphOrder(seed, round + 1).front();
    const int64_t start = timeMs - phase;
    return {order[slot], next, progress, turn, start, start + hold, start + hold + transitionMs};
}


struct MorphColorLayout {
    int targetTints, banks, maxShade;
};

MorphColorLayout morphColorLayout(MorphPose pose) {
    const int targetTints = MorphGeometry::TintCounts[pose.next];
    const int banks = MorphGeometry::TintCounts[pose.shape] * targetTints;
    return {targetTints, banks, 256 / banks - 1};
}

struct MorphTint { float red, green, blue; };

MorphTint mixTint(const uint8_t* a, const uint8_t* b, float blend) {
    return {a[0] + (b[0] - a[0]) * blend,
            a[1] + (b[1] - a[1]) * blend,
            a[2] + (b[2] - a[2]) * blend};
}

uint32_t packMorphTint(MorphTint tint, float light, uint8_t brightness) {
    const float white = std::max(0.0f, light - 192) * 0.5f;
    const float scale = brightness * (1023.0f / (255 * 255));
    const auto channel = [&](float value) {
        return uint32_t(std::clamp((white + value * (light - white) / 255) * scale + 0.5f, 0.0f, 1023.0f));
    };
    return (channel(tint.red) << 20) | (channel(tint.green) << 10) | channel(tint.blue);
}

uint32_t packRgb(Rgb color, uint8_t brightness) {
    return (uint32_t(color.red * brightness / 255) << 16) |
           (uint32_t(color.green * brightness / 255) << 8) | (color.blue * brightness / 255);
}

uint8_t morphDepthValue(float depth) {
    return std::clamp(int(128 + 1.8f * depth), 1, 255);
}

template <unsigned N>
Rgb gradient(const Stop (&stops)[N], int index) {
    unsigned next = 1;
    while (next < N - 1 && index > stops[next].at) ++next;
    const auto& a = stops[next - 1];
    const auto& b = stops[next];
    const int p = index - a.at, span = b.at - a.at;
    return {uint8_t(a.color.red + (b.color.red - a.color.red) * p / span),
            uint8_t(a.color.green + (b.color.green - a.color.green) * p / span),
            uint8_t(a.color.blue + (b.color.blue - a.color.blue) * p / span)};
}

Rgb effectColor(VisualEffect effect, int index) {
    static constexpr Stop aurora[] = {
        {0, {2, 5, 18}}, {30, {7, 46, 45}}, {85, {15, 196, 135}}, {127, {181, 255, 226}},
    };
    static constexpr Stop violet[] = {
        {0, {2, 5, 18}}, {25, {22, 11, 66}}, {80, {95, 46, 221}}, {127, {233, 179, 255}},
    };
    static constexpr Stop plasma[] = {
        {0, {12, 4, 27}}, {43, {93, 20, 137}}, {89, {245, 41, 122}},
        {132, {255, 186, 69}}, {175, {33, 220, 198}}, {218, {17, 69, 166}}, {255, {12, 4, 27}},
    };
    static constexpr Stop tunnel[] = {
        {0, {2, 1, 12}}, {60, {47, 13, 88}}, {110, {158, 28, 169}},
        {163, {252, 67, 181}}, {214, {57, 206, 254}}, {255, {216, 250, 255}},
    };
    static constexpr Stop metal[] = {
        {0, {2, 3, 10}}, {33, {12, 24, 52}}, {76, {29, 51, 103}},
        {113, {103, 198, 228}}, {147, {223, 246, 245}}, {175, {42, 89, 167}},
        {215, {255, 157, 76}}, {255, {255, 250, 231}},
    };
    static constexpr Stop magneticBlue[] = {
        {0, {2, 3, 12}}, {45, {14, 48, 81}}, {96, {53, 204, 255}}, {127, {218, 254, 255}},
    };
    static constexpr Stop magneticPink[] = {
        {0, {2, 3, 12}}, {45, {54, 17, 79}}, {96, {227, 45, 177}}, {127, {255, 218, 242}},
    };
    static constexpr Stop surf[] = {
        {0, {1, 5, 17}}, {38, {9, 31, 79}}, {92, {5, 118, 153}}, {151, {16, 209, 176}},
        {204, {100, 254, 214}}, {255, {226, 255, 246}},
    };
    static constexpr Stop crystal[] = {
        {0, {6, 2, 18}}, {43, {59, 18, 118}}, {88, {170, 39, 213}}, {137, {249, 63, 125}},
        {177, {255, 187, 70}}, {210, {40, 217, 184}}, {255, {213, 250, 255}},
    };
    static constexpr Stop night[] = {
        {0, {1, 3, 9}}, {12, {13, 23, 49}}, {43, {61, 95, 144}}, {63, {171, 216, 247}},
    };
    static constexpr Stop cyan[] = {
        {0, {1, 5, 11}}, {18, {7, 38, 68}}, {43, {21, 177, 204}}, {63, {163, 255, 249}},
    };
    static constexpr Stop pink[] = {
        {0, {5, 2, 12}}, {18, {54, 9, 46}}, {43, {214, 27, 126}}, {63, {255, 181, 215}},
    };
    static constexpr Stop amber[] = {
        {0, {5, 3, 10}}, {18, {59, 23, 20}}, {43, {226, 107, 24}}, {63, {255, 226, 133}},
    };
    static constexpr Stop trace[] = {
        {0, {1, 7, 9}}, {19, {6, 58, 48}}, {43, {22, 179, 109}}, {63, {181, 255, 216}},
    };
    switch (effect) {
        case VisualEffect::Flame: return LauncherScreen::color(index);
        case VisualEffect::Aurora:
            return index < 128 ? gradient(aurora, index) : gradient(violet, index - 128);
        case VisualEffect::Plasma: return gradient(plasma, index);
        case VisualEffect::Starfield: {
            const int level = (index & 63) * 4;
            if (index < 64) return {uint8_t(level / 3), uint8_t(level * 2 / 3), uint8_t(11 + level * 15 / 16)};
            if (index < 128) return {uint8_t(level * 2 / 3), uint8_t(level * 7 / 8), uint8_t(level)};
            if (index < 192) return {uint8_t(level), uint8_t(level * 3 / 4), uint8_t(level / 3)};
            return {uint8_t(level), uint8_t(level), uint8_t(level)};
        }
        case VisualEffect::Tunnel: return gradient(tunnel, index);
        case VisualEffect::LiquidMetal: return gradient(metal, index);
        case VisualEffect::Jellyfish: {
            // The index packs independent cyan, violet and amber light levels.
            const int cyan = index & 7, violet = (index >> 3) & 7, amber = index >> 6;
            return {uint8_t(std::min(255, 2 + cyan * 10 + violet * 28 + amber * 79)),
                    uint8_t(std::min(255, 5 + cyan * 33 + violet * 11 + amber * 60)),
                    uint8_t(std::min(255, 17 + cyan * 33 + violet * 34 + amber * 30))};
        }
        case VisualEffect::MagneticStorm:
            return index < 128 ? gradient(magneticBlue, index) : gradient(magneticPink, index - 128);
        case VisualEffect::Surf: return gradient(surf, index);
        case VisualEffect::Kaleidoscope: return gradient(crystal, index);
        case VisualEffect::NeonRain:
        case VisualEffect::Circuit: {
            const int level = index & 63;
            switch (index >> 6) {
                case 0: return gradient(night, level);
                case 1: return effect == VisualEffect::Circuit ? gradient(trace, level) : gradient(cyan, level);
                case 2: return gradient(pink, level);
                default: return gradient(amber, level);
            }
        }
        case VisualEffect::LunarEclipse: {
            if (index < 16) return gradient(night, index * 4);
            if (index < 32) {
                const int glow = index - 16;
                return {uint8_t(3 + glow * 3), uint8_t(4 + glow), uint8_t(11 + glow)};
            }
            const int light = (index - 32) % 14, shadow = (index - 32) / 14;
            return {uint8_t(8 + light * (270 - 3 * shadow) / 15),
                    uint8_t(5 + light * (270 - 14 * shadow) / 15),
                    uint8_t(8 + light * (280 - 16 * shadow) / 15)};
        }
        case VisualEffect::Ink: {
            // The low and high nibbles carry the two dye concentrations.
            const int blue = index & 15, rose = index >> 4;
            return {uint8_t(std::min(255, 2 + blue * 4 + rose * 16)),
                    uint8_t(std::min(255, 3 + blue * 15 + rose * 4)),
                    uint8_t(std::min(255, 9 + blue * 15 + rose * 12))};
        }
        case VisualEffect::Morph:
        case VisualEffect::Count: return {};
    }
    return {};
}

void pixel(uint8_t* wire, int x, int y, uint8_t color) {
    if (x >= 0 && x < LauncherScreen::Width && y >= 0 && y < LauncherScreen::Height)
        wire[arcadePanelWireIndex(x, y)] = color;
}

void pixel2x(uint8_t* wire, int x, int y, uint8_t color) {
    x *= 2;
    y *= 2;
    wire[arcadePanelWireIndex(x, y)] = color;
    wire[arcadePanelWireIndex(x + 1, y)] = color;
    wire[arcadePanelWireIndex(x, y + 1)] = color;
    wire[arcadePanelWireIndex(x + 1, y + 1)] = color;
}

}

const char* effectTitle(VisualEffect effect) { return Effects[int(effect)].title; }
const char* effectCommand(VisualEffect effect) { return Effects[int(effect)].command; }

void EffectCycle::start(int option, uint32_t now, uint32_t seed) {
    random_ = option == 0;
    rng_ = seed ? seed : 1;
    started_ = now;
    effect_ = static_cast<VisualEffect>(random_ ? int(randomStep(rng_) % EffectCount) : option - 1);
}

bool EffectCycle::update(uint32_t now) {
    if (!random_ || age(now) < EffectMs) return false;
    const int offset = 1 + randomStep(rng_) % (EffectCount - 1);
    effect_ = static_cast<VisualEffect>((int(effect_) + offset) % EffectCount);
    started_ = now;
    return true;
}

uint8_t EffectCycle::brightness(uint32_t now) const {
    const uint32_t elapsed = age(now);
    if (elapsed < FadeMs) return elapsed * 255 / FadeMs;
    if (random_ && elapsed > EffectMs - FadeMs) return (EffectMs - std::min(elapsed, EffectMs)) * 255 / FadeMs;
    return 255;
}

VisualEffects::VisualEffects() {
    for (int i = 0; i < 256; ++i)
        wave_[i] = int(128 + 127 * std::sin(float(i) * (2 * Pi / 256)));
}

int64_t VisualEffects::morphTime(uint32_t ageMs) const {
    const int64_t elapsed = uint32_t(ageMs - morphSteppedAt_);
    if (!morphManual_) return morphFrom_ + elapsed;
    if (morphTo_ >= morphFrom_) return std::min(morphFrom_ + elapsed, morphTo_);
    return std::max(morphFrom_ - elapsed, morphTo_);
}

void VisualEffects::resetMorph() {
    morphFrom_ = morphTo_ = 0;
    morphSteppedAt_ = 0;
    morphTurnOffset_ = 0;
    morphManual_ = false;
    morphRotatedAt_ = 0;
    morphYaw_ = morphPitch_ = 0;
}

void VisualEffects::rotateMorph(int right, int down, uint32_t ageMs) {
    const float elapsed = std::min<uint32_t>(ageMs - morphRotatedAt_, 50) * 0.0025f;
    morphRotatedAt_ = ageMs;
    const auto velocity = [](int value) {
        constexpr int deadzone = 110;
        const float speed = std::max(0, std::abs(value) - deadzone) / float(511 - deadzone);
        return value < 0 ? -speed : speed;
    };
    morphYaw_ = std::remainder(morphYaw_ + velocity(right) * elapsed, 2 * Pi);
    morphPitch_ = std::remainder(morphPitch_ + velocity(down) * elapsed, 2 * Pi);
}

void VisualEffects::stepMorph(int direction, uint32_t ageMs, uint32_t seed) {
    const int64_t time = morphTime(ageMs);
    const auto pose = morphPose(time, seed);
    if (direction > 0) {
        morphFrom_ = std::max(time, pose.transition);
        morphTo_ = pose.end;
    } else if (time > pose.transition) {
        morphFrom_ = time;
        morphTo_ = pose.transition;
    } else {
        morphFrom_ = pose.start;
        morphTo_ = morphPose(pose.start - 1, seed).transition;
    }
    // Skipping a hold must preserve the view of the Earth at the instant of input.
    const float turn = morphPose(morphFrom_, seed).earthTurn;
    morphTurnOffset_ = std::remainder(morphTurnOffset_ + pose.earthTurn - turn, 1.0f);
    morphSteppedAt_ = ageMs;
    morphManual_ = true;
}

void VisualEffects::resumeMorph(uint32_t ageMs) {
    morphFrom_ = morphTime(ageMs);
    morphSteppedAt_ = ageMs;
    morphManual_ = false;
}

void VisualEffects::fillPalette(uint32_t* palette, VisualEffect effect, uint8_t brightness,
                                uint32_t ageMs, uint32_t sequenceSeed) const {
    if (effect == VisualEffect::Morph) {
        const auto pose = morphPose(morphTime(ageMs), sequenceSeed);
        const auto layout = morphColorLayout(pose);
        const float blend = smootherStep(pose.progress);
        MorphTint tints[MorphGeometry::MaxTints * MorphGeometry::MaxTints];
        for (int i = 0; i < layout.banks; ++i) {
            tints[i] = mixTint(MorphGeometry::Tints[pose.shape][i / layout.targetTints],
                               MorphGeometry::Tints[pose.next][i % layout.targetTints], blend);
        }
        for (int i = 0; i < 256; ++i) {
            const float light = std::min(layout.maxShade, i / layout.banks) * 255.0f / layout.maxShade;
            palette[i] = packMorphTint(tints[i % layout.banks], light, brightness);
        }
        return;
    }
    for (int i = 0; i < 256; ++i)
        palette[i] = packRgb(effectColor(effect, i), brightness);
}

void VisualEffects::draw(uint8_t* wire, VisualEffect effect, uint32_t ageMs, uint32_t sequenceSeed) {
    switch (effect) {
        case VisualEffect::Aurora: drawAurora(wire, ageMs); break;
        case VisualEffect::Plasma: drawPlasma(wire, ageMs); break;
        case VisualEffect::Starfield: drawStars(wire, ageMs); break;
        case VisualEffect::Tunnel: drawTunnel(wire, ageMs); break;
        case VisualEffect::LiquidMetal: drawMetal(wire, ageMs); break;
        case VisualEffect::Jellyfish: drawJellyfish(wire, ageMs); break;
        case VisualEffect::MagneticStorm: drawMagneticStorm(wire, ageMs); break;
        case VisualEffect::Surf: drawSurf(wire, ageMs); break;
        case VisualEffect::Kaleidoscope: drawKaleidoscope(wire, ageMs); break;
        case VisualEffect::NeonRain: drawRain(wire, ageMs); break;
        case VisualEffect::LunarEclipse: drawEclipse(wire, ageMs); break;
        case VisualEffect::Ink: drawInk(wire, ageMs); break;
        case VisualEffect::Circuit: drawCircuit(wire, ageMs); break;
        case VisualEffect::Morph: drawMorph(wire, ageMs, sequenceSeed); break;
        case VisualEffect::Flame:
        case VisualEffect::Count: break;
    }
}

void VisualEffects::drawAurora(uint8_t* wire, uint32_t ageMs) const {
    const int phase = ageMs / 31 % 256;
    uint32_t stars = 0x714293a1;
    for (int x = 0; x < Width; ++x) {
        const int fold = wave_[uint8_t(x * 9 + phase)] / 9;
        const int greenBase = 37 + (wave_[uint8_t(x * 3 - phase)] - 128) / 15
                                 + (wave_[uint8_t(x * 5 + phase)] - 128) / 24;
        const int purpleBase = 48 + (wave_[uint8_t(x * 4 + phase)] - 128) / 17;
        for (int y = 0; y < Height; ++y) {
            const int dy = y - greenBase;
            const int green = 107 + fold - std::abs(dy) * (dy > 0 ? 18 : 5);
            const int purple = 76 + (32 - fold) - std::abs(y - purpleBase) * 11;
            const int sky = randomStep(stars) % 79 == 0 ? 17 + wave_[uint8_t(x + y + phase)] / 12 : 0;
            const int color = purple > std::max(sky, green) ? 128 + purple : std::clamp(green, sky, 127);
            pixel2x(wire, x, y, color);
        }
    }
}

void VisualEffects::drawPlasma(uint8_t* wire, uint32_t ageMs) const {
    const int phase = ageMs / 15 % 512;
    for (int y = 0; y < Height; ++y) {
        const int vertical = wave_[uint8_t(y * 7 - phase)];
        for (int x = 0; x < Width; ++x) {
            const int horizontal = wave_[uint8_t(x * 5 + phase)];
            const int diagonal = wave_[uint8_t(x * 4 + y * 6 + phase / 2)];
            const int cross = wave_[uint8_t((x - y) * 9 - phase + vertical / 3)];
            pixel2x(wire, x, y, uint8_t((horizontal + vertical + diagonal + cross) / 3 + phase / 2));
        }
    }
}

void VisualEffects::drawStars(uint8_t* wire, uint32_t ageMs) const {
    std::memset(wire, 0, LauncherScreen::Width * LauncherScreen::Height);
    const int time = ageMs / 14 % 1024;
    uint32_t stars = 0xde34ac1;
    for (unsigned i = 0; i < 150; ++i) {
        const uint32_t seed = randomStep(stars);
        const int x = int(seed & 255) - 128;
        const int y = int((seed >> 8) & 255) - 128;
        const int z = 1088 - ((int(seed >> 16) + time * 5) & 1023);
        const int hue = int(seed % 4) * 64;
        for (int trail = 4; trail >= 0; --trail) {
            const int depth = z + trail * 25;
            const int brightness = std::clamp(69 - z / 20 - trail * 11, 2, 63);
            const int px = LauncherScreen::Width / 2 + x * 265 / depth;
            const int py = LauncherScreen::Height / 2 + y * 225 / depth;
            pixel(wire, px, py, hue + brightness);
            if (trail == 0 && brightness > 58) pixel(wire, px + 1, py, hue + brightness / 2);
        }
    }
}

void VisualEffects::preparePolarMap() {
    if (polarReady_) return;
    for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x) {
            const float dx = x - Width / 2.0f, dy = y - Height / 2.0f;
            const float radius = std::sqrt(dx * dx + dy * dy);
            angle_[y][x] = int((std::atan2(dy, dx) + Pi) * (128 / Pi));
            depth_[y][x] = unsigned(2750 / (radius + 5));
            radius_[y][x] = int(radius + 0.5f);
        }
    polarReady_ = true;
}

void VisualEffects::drawTunnel(uint8_t* wire, uint32_t ageMs) {
    preparePolarMap();
    const int phase = ageMs / 13 % 256;
    for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x) {
            const int angle = angle_[y][x], depth = depth_[y][x];
            const int rim = wave_[uint8_t(depth * 3 - phase * 2)];
            const int spiral = wave_[uint8_t(angle * 5 + depth + phase)];
            const int brightRim = std::max(0, (rim - 172) * 2);
            const int brightSpiral = std::max(0, (spiral - 205) * 2);
            const int color = std::min(255, rim / 6 + brightRim + brightSpiral);
            pixel2x(wire, x, y, color);
        }
}

void VisualEffects::drawMetal(uint8_t* wire, uint32_t ageMs) {
    struct Blob { int x, y, strength; };
    Blob blobs[5];
    const int phase = ageMs / 38 % 256;
    constexpr int surface = 96;
    for (int i = 0; i < 5; ++i) {
        const int x = 12 + 18 * i + (wave_[uint8_t(phase * 2 + i * 53)] - 128) / 9;
        const int y = 21 + (i % 2) * 19 + (wave_[uint8_t(phase * (i % 3 + 1) + i * 37)] - 128) / 9;
        const int radius = 9 + (i * 3 % 5);
        blobs[i] = {x, y, radius * radius * surface};
    }
    for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x) {
            int energy = 0;
            for (const auto& blob : blobs) {
                const int dx = x - blob.x, dy = y - blob.y;
                energy += blob.strength / (dx * dx + dy * dy + 16);
            }
            field_[y][x] = energy;
        }

    for (int y = 0; y < Height; ++y) {
        const auto* water = field_[y];
        const auto* above = field_[std::max(0, y - 1)];
        const auto* below = field_[std::min(y + 1, Height - 1)];
        for (int x = 0; x < Width; ++x) {
            const int energy = water[x];
            int color = energy / 4;
            if (energy >= surface) {
                const int slopeX = water[std::max(0, x - 1)] - water[std::min(x + 1, Width - 1)];
                const int slopeY = above[x] - below[x];
                // Reflection bands bend with the local surface and brighten along the rim.
                const int reflection = wave_[uint8_t(2 * slopeY + slopeX + 4 * y + phase)];
                const int glint = std::max(0, int(wave_[uint8_t(slopeX - 4 * slopeY + x * 2 + phase)]) - 215);
                const int rim = std::max(0, 21 - (energy - surface)) * 4;
                color = std::min(255, 46 + reflection * reflection / 430 + glint + rim);
            }
            pixel2x(wire, x, y, color);
        }
    }
}

void VisualEffects::drawJellyfish(uint8_t* wire, uint32_t ageMs) {
    std::memset(field_, 0, sizeof(field_));
    const auto light = [&](int x, int y, unsigned channel, int amount) {
        if (x < 0 || x >= Width || y < 0 || y >= Height) return;
        auto& pixel = field_[y][x];
        const unsigned shift = channel * 5;
        const int combined = std::min(31, int((pixel >> shift) & 31) + amount);
        pixel = (pixel & ~(31u << shift)) | (unsigned(combined) << shift);
    };
    uint32_t bubbles = 0xb9e45fb4;
    const unsigned rise = ageMs / 115;
    for (int i = 0; i < 75; ++i) {
        const uint32_t seed = randomStep(bubbles);
        const int x = (seed & 255) % Width;
        const int y = (seed / 256 - rise * (1 + (seed & 1))) & (Height - 1);
        light(x, y, 0, 3 + (seed & 3));
    }

    constexpr int anchorX[] = {17, 49, 77};
    constexpr int anchorY[] = {22, 16, 30};
    for (unsigned i = 0; i < 3; ++i) {
        const int phase = ageMs / (25 + i * 4) % 256 + i * 83;
        const int cx = anchorX[i] + (wave_[uint8_t(phase)] - 128) / 20;
        const int cy = anchorY[i] + (wave_[uint8_t(phase + 64)] - 128) / 23;
        const int radius = 9 + wave_[uint8_t(phase * 2)] / 57;
        const int dome = 12 - (radius - 9);
        const int radiusSquared = radius * radius;
        for (int dx = -radius; dx <= radius; ++dx) {
            const int belly = radiusSquared - dx * dx;
            const int top = cy - dome * belly / radiusSquared;
            const int bottom = cy + belly * 2 / radiusSquared;
            for (int y = top; y <= bottom; ++y) {
                const int edge = std::min(y - top, bottom - y);
                const int stripe = wave_[uint8_t(dx * 14 + 6 * y + phase)] / 32;
                const int opacity = std::max(0, 16 - edge * 5) + 6 + stripe;
                light(cx + dx, y, i, opacity);
                if (edge == 0) light(cx + dx, y - 1, i, 5);
            }
        }
        for (int tentacle = -3; tentacle <= 3; ++tentacle) {
            const int length = 22 + 2 * (3 - std::abs(tentacle));
            const int base = cx + tentacle * (radius - 2) / 3;
            for (int y = 0; y < length; ++y) {
                const int swing = wave_[uint8_t(phase * 2 - y * 7 + tentacle * 17)] - 128;
                const int dx = swing * (y + 3) / 350;
                const int pulse = wave_[uint8_t(phase - y * 13)] / 48;
                const int strength = 5 + (length - y) / 2 + pulse;
                light(base + dx, cy + y, i, strength);
                light(base + dx + 1, cy + y, i, strength / 3);
            }
        }
    }
    for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x) {
            const unsigned light = field_[y][x];
            const unsigned cyan = (light >> 2) & 7;
            const unsigned violet = (light >> 7) & 7;
            const unsigned amber = (light >> 13) & 3;
            pixel2x(wire, x, y, cyan | (violet << 3) | (amber << 6));
        }
}

void VisualEffects::drawMagneticStorm(uint8_t* wire, uint32_t ageMs) const {
    std::memset(wire, 0, LauncherScreen::Width * LauncherScreen::Height);
    const int phase = ageMs / 17 % 256;
    const int tilt = (wave_[uint8_t(phase)] - 128) / 7;
    const int cosine = wave_[uint8_t(tilt + 64)] - 128;
    const int sine = wave_[uint8_t(tilt)] - 128;
    const int halfDistance = 52 + wave_[uint8_t(phase + 32)] / 32;
    const int centerX = LauncherScreen::Width / 2;
    const int centerY = LauncherScreen::Height / 2 + (wave_[uint8_t(phase + 80)] - 128) / 15;
    const auto point = [&](int x, int y, uint8_t color) {
        pixel(wire, centerX + (x * cosine - y * sine) / 127,
              centerY + (x * sine + y * cosine) / 127, color);
    };

    // The arcs converge on the two poles. Bright heads pull fading trails along them.
    for (int line = 0; line < 25; ++line) {
        const int spread = 6 + 2 * line;
        for (int particle = 0; particle < 20; ++particle) {
            const int head = (particle * 256 / 20) + (phase * 3) + (line * 17);
            for (int trail = 5; trail >= 0; --trail) {
                const int angle = uint8_t(head - trail * 3);
                const int x = (wave_[uint8_t(angle + 64)] - 128) * halfDistance / 127;
                const int vertical = wave_[angle] - 128;
                const int y = vertical * spread / 127;
                const int hue = vertical < 0 ? 128 : 0;
                const int value = 109 - trail * 13 - (line % 4) * 3;
                point(x, y, hue + value);
            }
        }
    }
    for (int side : {-1, 1})
        for (int y = -5; y <= 5; ++y)
            for (int x = -5; x <= 5; ++x) {
                const int distance = x * x + y * y;
                if (distance <= 25) point(side * halfDistance + x, y, (side < 0 ? 128 : 0) + 127 - 3 * distance);
            }
}

void VisualEffects::drawSurf(uint8_t* wire, uint32_t ageMs) const {
    const int phase = ageMs / 15 % 256;
    for (int x = 0; x < Width; ++x) {
        const int swell = (wave_[uint8_t(x * 6 + phase)] - 128) / 3;
        for (int y = 0; y < Height; ++y) {
            const int front = uint8_t(y * 12 + x * 4 + swell - phase * 3);
            const int wave = wave_[front];
            const int ripples = wave_[uint8_t(y * 23 - x * 9 + phase * 2)];
            const int widthVariation = (wave_[uint8_t(x * 11 + y * 7 - phase)] - 128) / 12;
            const int lip = std::max(0, wave - 208 + widthVariation) * 3;
            const int foam = std::max(0, lip - 85) * (ripples / 64);
            const int color = std::min(255, 16 + wave / 5 + ripples / 10 + lip + foam);
            pixel2x(wire, x, y, color);
        }
    }
}

void VisualEffects::drawKaleidoscope(uint8_t* wire, uint32_t ageMs) {
    preparePolarMap();
    const int phase = ageMs / 24 % 512;
    for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x) {
            const int angle = (angle_[y][x] + phase / 2) & 63;
            const int fold = std::min(angle, 63 - angle);
            const int r = radius_[y][x];
            const int a = uint8_t(r * 8 + fold * 9 + phase);
            const int b = uint8_t(r * 10 - fold * 7 - phase);
            const int cut = std::min(std::abs(a - 128), std::abs(b - 128));
            const int facet = wave_[uint8_t((a ^ b) + phase / 2)];
            const int edge = std::max(0, 29 - cut) * 6;
            const int center = std::max(0, 14 - r) * 5;
            const int color = std::min(255, facet * 3 / 5 + edge + center);
            pixel2x(wire, x, y, color);
        }
}

void VisualEffects::drawRain(uint8_t* wire, uint32_t ageMs) {
    static constexpr struct Building { int left, right, roof, hue; } skyline[] = {
        {0, 10, 26, 64}, {12, 23, 19, 128}, {25, 34, 27, 192}, {36, 49, 12, 64},
        {51, 59, 22, 128}, {61, 71, 29, 192}, {73, 84, 16, 128}, {86, 96, 23, 64},
    };
    constexpr int shore = 44;
    const int phase = ageMs / 22 % 256;
    for (int x = 0; x < Width; ++x) {
        const int distantRoof = 22 + (x / 5 * 13 % 14);
        for (int y = 0; y < shore; ++y) {
            const int haze = 3 + y / 5 + wave_[uint8_t(x * 3 + y * 5 - phase / 2)] / 36;
            field_[y][x] = y < distantRoof ? haze : 5 + ((y % 5 == 0 && x % 5 == 1) ? 18 : 0);
        }
    }
    for (const auto& b : skyline) {
        for (int y = b.roof; y < shore; ++y) {
            for (int x = b.left; x < b.right; ++x) {
                const int column = x - b.left, floor = y - b.roof;
                int brightness = 6;
                if (floor == 0 || column == 0 || x == b.right - 1) brightness = 14;
                if (column % 3 == 2 && floor % 4 < 2 && floor > 2) {
                    const int window = ((column / 3) * 17 + (floor / 4) * 11 + b.left) % 13;
                    brightness = window < 4 ? 9 : 30 + window + wave_[uint8_t(phase + window * 19)] / 32;
                }
                if (column == 1 && floor >= 2 && floor <= 12) brightness = 59 - floor / 4;
                if (y >= shore - 2) brightness = (x + b.roof) % 4 == 0 ? 61 : 39;
                field_[y][x] = b.hue + brightness;
            }
        }
        const int antenna = (b.left + b.right) / 2;
        for (int y = b.roof - 5; y < b.roof; ++y) field_[y][antenna] = 21;
        field_[b.roof - 5][antenna] = 128 + 18 + wave_[uint8_t(phase + b.left * 7)] / 7;
    }
    for (int y = 0; y < Height; ++y) {
        const int depth = y - shore;
        for (int x = 0; x < Width; ++x) {
            if (depth < 0) {
                pixel2x(wire, x, y, field_[y][x]);
            } else {
                const int wave = wave_[uint8_t(y * 23 + x * 4 - phase * 3)];
                const int shift = (wave - 128) * (depth + 4) / 640;
                const int sourceX = std::clamp(x + shift, 0, Width - 1);
                const int reflected = field_[shore - 1 - depth * 2][sourceX];
                const int light = (reflected & 63) * (23 - depth) / 30;
                pixel2x(wire, x, y, (reflected & 192) + light * (100 + wave / 2) / 220);
            }
        }
    }
    uint32_t seed = 0x3bc4e633;
    for (int i = 0; i < 102; ++i) {
        const uint32_t drop = randomStep(seed);
        const int travel = (drop >> 9) + (ageMs % 402000) / (5 + i % 4);
        const int y = travel % (LauncherScreen::Height + 6) - 3;
        const int x = (int(drop & 511) + 192 - y / 4) % LauncherScreen::Width;
        pixel(wire, x, y, 64 + 25 + i % 11);
        pixel(wire, x, y - 1, 64 + 20);
        pixel(wire, x + 1, y - 2, 64 + 12);
    }
}

void VisualEffects::drawEclipse(uint8_t* wire, uint32_t ageMs) const {
    static constexpr struct Crater { int x, y, radius; } craters[] = {
        {-9, -7, 7}, {10, 6, 8}, {4, -12, 5}, {-10, 11, 4},
        {13, -5, 3}, {-1, 13, 3}, {-15, 4, 2}, {2, -3, 3},
    };
    constexpr int moonRadius = 23;
    const int phase = ageMs / 75 % 256;
    const int shadowX = (wave_[uint8_t(phase + 64)] - 128) * 70 / 127;
    const int shadowY = 3 + (wave_[uint8_t(phase)] - 128) / 28;
    uint32_t stars = 0x96463877;
    for (int y = 0; y < Height; ++y) {
        for (int x = 0; x < Width; ++x) {
            const uint32_t star = randomStep(stars);
            const int dx = x - Width / 2, dy = y - Height / 2;
            const int radiusSquared = dx * dx + dy * dy;
            const int sx = dx - shadowX, sy = dy - shadowY;
            const int shadowSquared = sx * sx + sy * sy;
            const int shadow = std::clamp((1160 - shadowSquared) / 37, 0, 15);
            int color = 0;
            if (radiusSquared <= moonRadius * moonRadius) {
                int light = 12 - radiusSquared / 190 - (dx + dy) / 14;
                light += int(star >> 30) / 2;
                for (const auto& crater : craters) {
                    const int cx = dx - crater.x, cy = dy - crater.y;
                    const int distance = cx * cx + cy * cy;
                    const int rim = crater.radius * crater.radius;
                    if (distance <= rim) light += distance >= rim - crater.radius && cx + cy < 0 ? 1 : -3;
                }
                color = 32 + shadow * 14 + std::clamp(light, 0, 13);
            } else if (radiusSquared < 750 && shadow > 5) {
                color = 16 + (750 - radiusSquared) * (shadow - 5) / 160;
            } else if (star % 53 == 0) {
                color = 3 + wave_[uint8_t(phase * 5 + (star >> 16))] / 24;
            }
            pixel2x(wire, x, y, color);
        }
    }
}

void VisualEffects::drawInk(uint8_t* wire, uint32_t ageMs) const {
    const int phase = ageMs / 31 % 256;
    for (int y = 0; y < Height; ++y) {
        const int blueDepth = Height - 1 - y, roseDepth = y;
        const int blueCenter = 27 + blueDepth * 3 / 5 +
                               (wave_[uint8_t(blueDepth * 7 - phase)] - 128) * (blueDepth + 12) / 650;
        const int roseCenter = 69 - roseDepth * 3 / 5 +
                               (wave_[uint8_t(roseDepth * 6 - phase + 71)] - 128) * (roseDepth + 12) / 590;
        for (int x = 0; x < Width; ++x) {
            const int blueCurl = wave_[uint8_t(x * 8 - y * 5 + phase * 2)] - 128;
            const int roseCurl = wave_[uint8_t(x * 7 + y * 6 - phase * 2)] - 128;
            const int blueDistance = std::abs(x - blueCenter + blueCurl * (blueDepth + 8) / 850);
            const int roseDistance = std::abs(x - roseCenter + roseCurl * (roseDepth + 8) / 910);
            const int blueBody = std::max(0, 18 + blueDepth / 7 - 2 * blueDistance);
            const int roseBody = std::max(0, 18 + roseDepth / 7 - 2 * roseDistance);
            const int blueFold = wave_[uint8_t(blueDistance * 25 + y * 7 + blueCurl / 2 - phase)] / 22;
            const int roseFold = wave_[uint8_t(roseDistance * 27 - y * 9 + roseCurl / 2 + phase)] / 22;
            const int blue = std::min(15, blueBody * (4 + blueFold) / 21);
            const int rose = std::min(15, roseBody * (4 + roseFold) / 21);
            pixel2x(wire, x, y, (rose << 4) | blue);
        }
    }
}

void VisualEffects::drawCircuit(uint8_t* wire, uint32_t ageMs) const {
    constexpr int chipLeft = 76, chipRight = 115, chipTop = 43, chipBottom = 84;
    std::memset(wire, 0, LauncherScreen::Width * LauncherScreen::Height);
    const int phase = ageMs / 18 % 360;
    for (int y = 3; y < LauncherScreen::Height; y += 6)
        for (int x = 3; x < LauncherScreen::Width; x += 6) pixel(wire, x, y, 5);

    for (int side : {-1, 1}) {
        const int edge = side < 0 ? chipLeft : chipRight;
        for (int pin = 0; pin < 8; ++pin) {
            const int fromY = chipTop + 3 + pin * 5;
            const int spread = side < 0 ? 14 : 15;
            const int toY = 11 + pin * spread;
            const int bend = 10 + (pin % 4) * 3;
            const int length = 55 + (pin * 7 + (side > 0 ? 5 : 0)) % 15;
            const int hue = (pin + (side > 0 ? 2 : 0)) % 4 == 0 ? 192 : 64;
            const int head = (phase + pin * 17 + (side > 0 ? 22 : 0)) % 90;
            for (int step = 0; step <= length; ++step) {
                const int turn = std::clamp(step - bend, 0, std::abs(toY - fromY));
                const int y = fromY + (toY < fromY ? -turn : turn);
                const int x = edge + side * step;
                const int travel = toY < LauncherScreen::Height / 2 ? step : length - step;
                const int tail = head - travel;
                const int glow = tail >= 0 && tail < 14 ? 63 - tail * 4 : 16;
                pixel(wire, x, y, hue + glow);
                if (step <= 5) pixel(wire, x, y + 1, hue + std::max(25, glow));
            }
            const int x = edge + side * length;
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx)
                    if (dx * dx + dy * dy <= 5) pixel(wire, x + dx, toY + dy, hue + 38);
            const int arrival = toY < LauncherScreen::Height / 2 ? length : 0;
            const int charge = head - arrival;
            pixel(wire, x, toY, hue + (charge >= 0 && charge < 14 ? 63 - charge * 2 : 8));
        }
    }
    for (int y = chipTop; y <= chipBottom; ++y) {
        for (int x = chipLeft; x <= chipRight; ++x) {
            const bool edge = x == chipLeft || x == chipRight || y == chipTop || y == chipBottom;
            const int dieDistance = std::max(std::abs(x - 95), std::abs(y - 63));
            int color = edge ? 64 + 34 : 6;
            if (dieDistance <= 11) {
                const int sweep = wave_[uint8_t(phase * 3 + (x + y) * 8)] / 12;
                color = 64 + sweep + (dieDistance == 11 ? 34 : 12);
            }
            pixel(wire, x, y, color);
        }
    }
    pixel(wire, chipLeft + 5, chipTop + 5, 192 + 56);
}

void VisualEffects::rasterizeMorphTriangle(const SurfacePoint& a, const SurfacePoint& b, const SurfacePoint& c) {
    const float abx = b.x - a.x, aby = b.y - a.y;
    const float acx = c.x - a.x, acy = c.y - a.y;
    const float area = abx * acy - aby * acx;
    if (std::abs(area) < 0.001f) return;
    const float inverseArea = 1 / area;
    const int left = std::max(0, int(std::floor(std::min({a.x, b.x, c.x}))));
    const int right = std::min(Width - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
    const int top = std::max(0, int(std::floor(std::min({a.y, b.y, c.y}))));
    const int bottom = std::min(Height - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
    for (int y = top; y <= bottom; ++y) {
        const float ay = y + 0.5f - a.y;
        for (int x = left; x <= right; ++x) {
            const float ax = x + 0.5f - a.x;
            const float wb = (ax * acy - ay * acx) * inverseArea;
            const float wc = (abx * ay - aby * ax) * inverseArea;
            if (wb < 0 || wc < 0 || wb + wc > 1) continue;
            const float inverseDepth = a.inverseDepth + wb * (b.inverseDepth - a.inverseDepth)
                                       + wc * (c.inverseDepth - a.inverseDepth);
            const uint8_t depth = morphDepthValue(MorphCameraDistance - 1 / inverseDepth);
            morphSurfaceDepth_[y][x] = std::max(morphSurfaceDepth_[y][x], depth);
        }
    }
}

void VisualEffects::drawMorph(uint8_t* wire, uint32_t ageMs, uint32_t sequenceSeed) {
    static_assert(MorphGeometry::MaxPointCount <= MorphGroupCapacity);
    static_assert(MorphGeometry::MaxSurfaceVertices <= MorphGroupCapacity);
    using MorphGeometry::PointCounts;
    using MorphGeometry::PointTints;
    using MorphGeometry::Shapes;
    constexpr int width = LauncherScreen::Width, height = LauncherScreen::Height;
    const auto pose = morphPose(morphTime(ageMs), sequenceSeed);
    const auto colors = morphColorLayout(pose);
    const int low = std::min(pose.shape, pose.next), high = std::max(pose.shape, pose.next);
    const bool lowIsLarge = PointCounts[low] >= PointCounts[high];
    const int small = lowIsLarge ? high : low, large = lowIsLarge ? low : high;
    const auto& match = MorphGeometry::PointMatches[high * (high - 1) / 2 + low];
    const bool moving = pose.progress > 0;
    const bool differentCounts = moving && PointCounts[small] != PointCounts[large];
    const float progress = pose.shape == small ? pose.progress : 1 - pose.progress;
    const float blend = smootherStep(progress);
    const bool sharedPath = progress <= 0.5f;
    const float halfBlend = smootherStep(sharedPath ? 2 * progress : 2 * progress - 1);
    if (differentCounts) {
        std::fill_n(morphGroups_, PointCounts[small], MorphGroup{});
        for (int i = 0; i < PointCounts[large]; ++i) {
            auto& group = morphGroups_[match[i]];
            const auto& p = Shapes[large][i];
            group.x += p.x;
            group.y += p.y;
            group.z += p.z;
            ++group.count;
        }
    }

    const float poseBlend = smootherStep(pose.progress);
    const float smallRadius = MorphGeometry::Radii[small], largeRadius = MorphGeometry::Radii[large];
    const float radiusDelta = largeRadius - smallRadius;
    float radius = smallRadius + radiusDelta * blend;
    if (differentCounts) {
        const float branchBlend = (halfBlend + (sharedPath ? 0 : 1)) * 0.5f;
        radius = std::max(radius, smallRadius + radiusDelta * branchBlend);
    }
    constexpr float screenRadius = height / 2.0f - 3;
    // Fit the projected bounding sphere. Interpolating its radius keeps the morph in view.
    const float focalLength = screenRadius * std::sqrt(MorphCameraDistance * MorphCameraDistance - radius * radius) / radius;

    const auto weight = [&](int shape) {
        if (pose.shape == shape) return 1 - poseBlend;
        return pose.next == shape ? poseBlend : 0.0f;
    };
    const float earth = weight(MorphGeometry::EarthShape);
    const float sphere = earth + weight(MorphGeometry::SphereShape);
    const float earthYaw = 2 * Pi * (pose.earthTurn + morphTurnOffset_);
    const float baseYaw = (ageMs % 11000) * (2 * Pi / 11000.0f) + 0.35f;
    const float yaw = baseYaw - 0.31f * std::sin(2 * baseYaw) * weight(MorphGeometry::StarShape)
                      + earthYaw + 0.28f * earth + morphYaw_;
    const float shapePitch = 0.64f + 0.25f * std::sin((ageMs % 15600) * (2 * Pi / 15600.0f))
                            - 0.38f * weight(MorphGeometry::HelixShape);
    const float earthPitch = 0.34f * std::sin(earthYaw);
    const float pitch = shapePitch + (earthPitch - shapePitch) * earth + morphPitch_;
    const float roll = 0.24f * std::sin((ageMs % 19300) * (2 * Pi / 19300.0f));
    const float cosYaw = std::cos(yaw), sinYaw = std::sin(yaw);
    const float cosPitch = std::cos(pitch), sinPitch = std::sin(pitch);
    const float cosRoll = std::cos(roll), sinRoll = std::sin(roll);

    struct ViewPoint { float x, y, viewX, viewY, depth, inverseDepth; };
    const auto project = [&](float x, float y, float z) {
        const float yawX = cosYaw * x - sinYaw * z;
        const float yawZ = sinYaw * x + cosYaw * z;
        const float pitchY = cosPitch * y - sinPitch * yawZ;
        const float depth = sinPitch * y + cosPitch * yawZ;
        const float viewX = cosRoll * yawX - sinRoll * pitchY;
        const float viewY = sinRoll * yawX + cosRoll * pitchY;
        const float inverseDepth = 1 / (MorphCameraDistance - depth);
        const float scale = focalLength * inverseDepth;
        return ViewPoint{(width - 1) * 0.5f + viewX * scale, (height - 1) * 0.5f - viewY * scale,
                         viewX, viewY, depth, inverseDepth};
    };

    const int surfaceShape = poseBlend < 0.5f ? pose.shape : pose.next;
    const auto& surface = MorphGeometry::Surfaces[surfaceShape];
    const float surfaceWeight = surface.triangles ? std::max(0.0f, 1 - 12 * (1 - weight(surfaceShape))) : 0;
    if (surfaceWeight > 0) {
        std::memset(morphSurfaceDepth_, 0, sizeof(morphSurfaceDepth_));
        for (int i = 0; i < surface.vertices; ++i) {
            const auto& p = MorphGeometry::SurfaceVertices[surface.vertex + i];
            const auto view = project(p.x, p.y, p.z);
            morphSurface_[i] = {view.x * 0.5f, view.y * 0.5f, view.inverseDepth};
        }
        for (int i = 0; i < surface.triangles; ++i) {
            const auto& t = MorphGeometry::SurfaceTriangles[surface.triangle + i];
            rasterizeMorphTriangle(morphSurface_[t.a], morphSurface_[t.b], morphSurface_[t.c]);
        }
    }
    const float cloudWeight = (1 - sphere) * (1 - surfaceWeight);
    if (cloudWeight > 0) std::memset(morphDepth_, 0, sizeof(morphDepth_));
    int projected = 0;
    const int activeCount = moving ? PointCounts[large] : PointCounts[pose.shape];
    for (int i = 0; i < activeCount; ++i) {
        const int groupIndex = moving ? match[i] : i;
        const auto& a = Shapes[moving ? small : pose.shape][groupIndex];
        const auto& b = moving ? Shapes[large][i] : a;
        float x = a.x + (b.x - a.x) * blend;
        float y = a.y + (b.y - a.y) * blend;
        float z = a.z + (b.z - a.z) * blend;
        if (differentCounts) {
            const auto& group = morphGroups_[groupIndex];
            if (group.count > 1) {
                // Every branch shares a midpoint halfway from its root to the group's centre.
                const float inverseCount = 1.0f / group.count;
                const auto branch = [&](float root, float tip, int sum) {
                    const float meeting = (root + sum * inverseCount) * 0.5f;
                    return sharedPath ? root + (meeting - root) * halfBlend
                                      : meeting + (tip - meeting) * halfBlend;
                };
                x = branch(a.x, b.x, group.x);
                y = branch(a.y, b.y, group.y);
                z = branch(a.z, b.z, group.z);
            }
        }

        const auto view = project(x, y, z);
        const int col = int(std::floor(view.x + 0.5f)), row = int(std::floor(view.y + 0.5f));
        if (col < 0 || col >= width || row < 0 || row >= height) continue;
        const float near = std::clamp((view.depth / radius + 0.65f) / 1.55f, 0.0f, 1.0f);
        float light = 22 + 233 * near * near;
        if (sphere > 0) {
            const float horizon = (x * x + y * y + z * z) / MorphCameraDistance;
            const float visible = std::clamp((view.depth - horizon) / 4, 0.0f, 1.0f);
            light *= 1 - sphere * (1 - visible);
        }
        if (light < 1) continue;
        int fromTint = PointTints[pose.shape][i], toTint = 0;
        if (moving) {
            const int smallTint = PointTints[small][groupIndex], largeTint = PointTints[large][i];
            fromTint = pose.shape == small ? smallTint : largeTint;
            toTint = pose.shape == small ? largeTint : smallTint;
        }
        const uint8_t tint = fromTint * colors.targetTints + toTint;
        const uint8_t depthIndex = morphDepthValue(view.depth);
        morphScreen_[projected++] = {light, uint8_t(col), uint8_t(row), depthIndex, tint};

        // A small depth footprint bridges the gaps between points on a surface.
        if (cloudWeight == 0) continue;
        const int cx = col / 2, cy = row / 2;
        for (int my = std::max(0, cy - 2); my <= std::min(Height - 1, cy + 2); ++my) {
            for (int mx = std::max(0, cx - 2); mx <= std::min(Width - 1, cx + 2); ++mx) {
                const int dx = mx - cx, dy = my - cy;
                if (dx * dx + dy * dy <= 5)
                    morphDepth_[my][mx] = std::max(morphDepth_[my][mx], depthIndex);
            }
        }
    }

    std::memset(wire, 0, width * height);
    for (int i = 0; i < projected; ++i) {
        const auto& point = morphScreen_[i];
        const int col = point.col, row = point.row;
        float light = point.light;
        if (cloudWeight > 0) {
            const int behind = int(morphDepth_[row / 2][col / 2]) - point.depth;
            light *= 1 - cloudWeight * std::clamp((behind - 15) / 15.0f, 0.0f, 1.0f);
        }
        if (surfaceWeight > 0) {
            const int behind = int(morphSurfaceDepth_[row / 2][col / 2]) - point.depth;
            light *= 1 - surfaceWeight * std::clamp((behind - 5) / 9.0f, 0.0f, 1.0f);
        }
        const int shade = int(light * (colors.maxShade / 255.0f) + 0.5f);
        if (shade == 0) continue;
        const uint8_t sample = shade * colors.banks + point.tint;
        auto& index = wire[arcadePanelWireIndex(col, row)];
        index = std::max(index, sample);
    }
}
