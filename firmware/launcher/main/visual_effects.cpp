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
    {"FLAME", "flame"}, {"STARFIELD", "starfield"}, {"NEON RAIN", "rain"},
    {"INK IN WATER", "ink"}, {"CIRCUIT PULSE", "circuit"}, {"3D MORPH", "morph"},
    {"MODEL DEMO", "models"},
    {"RAY SCENE", "ray"}, {"HUB75 SCAN", "scan"}, {"3D TREE", "tree"}, {"SANDSTORM", "sandstorm"}, {"MARS FLIGHT", "mars"},
    {"SNOWSTORM", "snowstorm"}, {"SUNNY SNOW", "sunnysnow"},
};
constexpr int BaseAnimationCount = int(VisualEffect::Models);
constexpr int AnimationCount = BaseAnimationCount + EffectCount - int(VisualEffect::Tree);

VisualEffect animationAt(int index) {
    return index < BaseAnimationCount ? static_cast<VisualEffect>(index) :
        static_cast<VisualEffect>(int(VisualEffect::Tree) + index - BaseAnimationCount);
}
static_assert(sizeof(Effects) / sizeof(Effects[0]) == EffectCount, "Effect metadata must match VisualEffect");

struct Rgb { float red, green, blue; };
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

Rgb mixTint(const uint8_t* a, const uint8_t* b, float blend) {
    return {a[0] + (b[0] - a[0]) * blend,
            a[1] + (b[1] - a[1]) * blend,
            a[2] + (b[2] - a[2]) * blend};
}

uint32_t packMorphTint(Rgb tint, float light, uint8_t brightness) {
    const float white = std::max(0.0f, light - 192) * 0.5f;
    const float scale = brightness * (1023.0f / (255 * 255));
    const auto channel = [&](float value) {
        return uint32_t(std::clamp((white + value * (light - white) / 255) * scale + 0.5f, 0.0f, 1023.0f));
    };
    return (channel(tint.red) << 20) | (channel(tint.green) << 10) | channel(tint.blue);
}

uint32_t packRgb(Rgb color, uint8_t brightness) {
    const float scale = brightness * (1023.0f / (255 * 255));
    const auto channel = [&](float value) {
        return uint32_t(std::clamp(value * scale + 0.5f, 0.0f, 1023.0f));
    };
    return (channel(color.red) << 20) | (channel(color.green) << 10) | channel(color.blue);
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
    const float p = index - a.at, span = b.at - a.at;
    return {float(a.color.red + (b.color.red - a.color.red) * p / span),
            float(a.color.green + (b.color.green - a.color.green) * p / span),
            float(a.color.blue + (b.color.blue - a.color.blue) * p / span)};
}

Rgb effectColor(VisualEffect effect, int index) {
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
        case VisualEffect::Starfield: {
            const int level = (index & 63) * 4;
            if (index < 64) return {float(level / 3.0f), float(level * 2 / 3.0f), float(11 + level * 15 / 16.0f)};
            if (index < 128) return {float(level * 2 / 3.0f), float(level * 7 / 8.0f), float(level)};
            if (index < 192) return {float(level), float(level * 3 / 4.0f), float(level / 3.0f)};
            return {float(level), float(level), float(level)};
        }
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
        case VisualEffect::Ink: {
            // The low and high nibbles carry the two dye concentrations.
            const int blue = index & 15, rose = index >> 4;
            return {float(std::min(255, 2 + blue * 4 + rose * 16)),
                    float(std::min(255, 3 + blue * 15 + rose * 4)),
                    float(std::min(255, 9 + blue * 15 + rose * 12))};
        }
        case VisualEffect::SunnySnow: {
            constexpr Stop stops[] = {{0, {12, 35, 38}}, {38, {37, 76, 62}},
                {81, {67, 118, 119}}, {108, {112, 163, 194}},
                {155, {176, 214, 235}}, {190, {222, 237, 247}}, {255, {255, 255, 251}}};
            return gradient(stops, index);
        }
        case VisualEffect::Snowstorm: {
            constexpr Stop stops[] = {{0, {3, 7, 15}}, {45, {34, 51, 72}},
                {104, {87, 116, 144}}, {166, {147, 176, 199}}, {255, {245, 251, 255}}};
            return gradient(stops, index);
        }
        case VisualEffect::MarsFlight: {
            constexpr Stop sky[] = {{0, {14, 8, 24}}, {30, {59, 24, 38}}, {66, {142, 64, 51}},
                                    {95, {192, 106, 72}}};
            constexpr Stop ground[] = {{96, {37, 12, 19}}, {125, {90, 29, 22}},
                                       {159, {150, 58, 28}}, {195, {218, 112, 50}},
                                       {235, {245, 164, 87}}, {255, {255, 232, 173}}};
            return index < 96 ? gradient(sky, index) : gradient(ground, index);
        }
        case VisualEffect::Morph:
        case VisualEffect::Models:
        case VisualEffect::Tree:
        case VisualEffect::Sandstorm:
        case VisualEffect::Hub75Scan:
        case VisualEffect::RayScene:
        case VisualEffect::Flame:
        case VisualEffect::Count: return {};
    }
    return {};
}

void pixel(uint8_t* wire, int x, int y, uint8_t color) {
    if (x >= 0 && x < LauncherScreen::Width && y >= 0 && y < LauncherScreen::Height)
        wire[arcadePanelWireIndex(x, y)] = color;
}


}

const char* effectTitle(VisualEffect effect) { return Effects[int(effect)].title; }
const char* effectCommand(VisualEffect effect) { return Effects[int(effect)].command; }

void EffectCycle::start(int option, uint32_t now, uint32_t seed) {
    random_ = option == 0;
    rng_ = seed ? seed : 1;
    started_ = now;
    effect_ = random_ ? animationAt(randomStep(rng_) % AnimationCount) : static_cast<VisualEffect>(option - 1);
}

bool EffectCycle::update(uint32_t now) {
    if (!random_ || age(now) < EffectMs) return false;
    const int offset = 1 + randomStep(rng_) % (AnimationCount - 1);
    const int index = effect_ < VisualEffect::Tree ? int(effect_) :
        BaseAnimationCount + int(effect_) - int(VisualEffect::Tree);
    effect_ = animationAt((index + offset) % AnimationCount);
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
    if (effect == VisualEffect::Flame) {
        for (int i = 0; i < 256; ++i)
            palette[i] = LauncherScreen::colorRgb101010(i, brightness);
        return;
    }
    if (effect == VisualEffect::Sandstorm) {
        constexpr Stop stops[] = {
            {0, {3, 3, 8}}, {28, {25, 16, 24}}, {64, {65, 34, 32}},
            {104, {122, 59, 39}}, {162, {196, 111, 53}},
            {210, {242, 171, 83}}, {255, {255, 227, 155}},
        };
        for (int i = 0; i < 256; ++i) {
            unsigned next = 1;
            while (i > stops[next].at) ++next;
            const auto& a = stops[next - 1];
            const auto& b = stops[next];
            const float t = float(i - a.at) / (b.at - a.at);
            palette[i] = packRgb({a.color.red + (b.color.red - a.color.red) * t,
                                  a.color.green + (b.color.green - a.color.green) * t,
                                  a.color.blue + (b.color.blue - a.color.blue) * t}, brightness);
        }
        return;
    }
    if (effect == VisualEffect::Tree) {
        constexpr Rgb colors[] = {{42, 200, 72}, {152, 87, 44}, {255, 47, 62}, {51, 158, 255},
                                 {255, 207, 76}, {224, 77, 238}, {202, 231, 255}, {124, 178, 255}};
        for (int i = 0; i < 256; ++i) {
            const auto tint = colors[i / 32];
            const float level = (i % 32) / 31.f;
            palette[i] = packRgb({tint.red * level, tint.green * level, tint.blue * level}, brightness);
        }
        return;
    }
    if (effect == VisualEffect::Morph) {
        const auto pose = morphPose(morphTime(ageMs), sequenceSeed);
        const auto layout = morphColorLayout(pose);
        const float blend = smootherStep(pose.progress);
        Rgb tints[MorphGeometry::MaxTints * MorphGeometry::MaxTints];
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

namespace {
template <bool Multisample = false, class Vertex, class Paint>
void arcTriangle(const Vertex& a, const Vertex& b, const Vertex& c, int width, int height, Paint paint) {
    const auto edge = [](const Vertex& from, const Vertex& to, float x, float y) {
        return (to.x - from.x) * (y - from.y) - (to.y - from.y) * (x - from.x);
    };
    const float area = edge(a, b, c.x, c.y);
    if (std::abs(area) < .001f) return;
    const float inverseArea = 1.f / area;
    const int left = std::max(0, int(std::floor(std::min({a.x, b.x, c.x}))));
    const int right = std::min(width - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
    const int top = std::max(0, int(std::floor(std::min({a.y, b.y, c.y}))));
    const int bottom = std::min(height - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
    const float du = (b.y - c.y) * inverseArea, dv = (c.y - a.y) * inverseArea;
    const float uy = (c.x - b.x) * inverseArea, vy = (a.x - c.x) * inverseArea;
    const float padU = .25f * (std::abs(du) + std::abs(uy));
    const float padV = .25f * (std::abs(dv) + std::abs(vy));
    const float padW = .25f * (std::abs(du + dv) + std::abs(uy + vy));
    for (int y = top; y <= bottom; ++y) {
        float u = edge(b, c, left + .5f, y + .5f) * inverseArea;
        float v = edge(c, a, left + .5f, y + .5f) * inverseArea;
        for (int x = left; x <= right; ++x, u += du, v += dv) {
            const float w = 1.f - u - v;
            if constexpr (Multisample) {
                if (u < -padU || v < -padV || w < -padW) continue;
                for (int sample = 0; sample < 4; ++sample) {
                    const float dx = sample & 1 ? .25f : -.25f;
                    const float dy = sample & 2 ? .25f : -.25f;
                    const float su = u + dx * du + dy * uy;
                    const float sv = v + dx * dv + dy * vy;
                    const float sw = 1.f - su - sv;
                    if (su >= 0.f && sv >= 0.f && sw >= 0.f) paint(x, y, sample, su, sv, sw);
                }
            } else if (u >= 0.f && v >= 0.f && w >= 0.f) {
                paint(x, y, u, v, w);
            }
        }
    }
}
}

void VisualEffects::draw(uint8_t* wire, VisualEffect effect, uint32_t ageMs, uint32_t sequenceSeed) {
    switch (effect) {
        case VisualEffect::MarsFlight: drawMarsFlight(wire, ageMs); break;
        case VisualEffect::Sandstorm: drawSandstorm(wire, ageMs); break;
        case VisualEffect::Snowstorm: drawSnowForest(wire, ageMs, false); break;
        case VisualEffect::SunnySnow: drawSnowForest(wire, ageMs, true); break;
        case VisualEffect::Tree: drawTree(wire, ageMs); break;
        case VisualEffect::Starfield: drawStars(wire, ageMs); break;
        case VisualEffect::NeonRain: drawRain(wire, ageMs); break;
        case VisualEffect::Ink: drawInk(wire, ageMs); break;
        case VisualEffect::Circuit: drawCircuit(wire, ageMs); break;
        case VisualEffect::Morph: drawMorph(wire, ageMs, sequenceSeed); break;
        case VisualEffect::Models:
        case VisualEffect::Hub75Scan:
        case VisualEffect::RayScene: break;
        case VisualEffect::Flame:
        case VisualEffect::Count: break;
    }
}

void VisualEffects::drawMarsFlight(uint8_t* wire, uint32_t ageMs) const {
    constexpr int width = LauncherScreen::Width, height = LauncherScreen::Height;
    const auto wave = [&](float phase) {
        const int base = int(std::floor(phase));
        const int first = wave_[uint8_t(base)];
        const int second = wave_[uint8_t(base + 1)];
        return first - 128 + (second - first) * (phase - base);
    };
    const auto terrain = [&](float x, float z) {
        const float rolling = wave(x * .5f + z / 3.f) * .10f + wave(x * 2.f - z * .5f) * .043f;
        const float ridge = wave(x / 3.f - z * .25f) / 128.f;
        float elevation = 36.f + rolling + 13.f * (1.f - ridge * ridge) + wave(x * 5.f + z * 3.f) / 64.f;

        // Both crater profiles have zero slope where they meet the surrounding ground.
        const int tileX = int(std::floor(x / 128.f)), tileZ = int(std::floor(z / 128.f));
        uint32_t variation = (uint32_t(tileX) * 0x9e3779b9u) ^
                             (uint32_t(tileZ) * 0x85ebca6bu) ^ 0x4ab12083u;
        variation = randomStep(variation);
        const float dx = x - tileX * 128.f - 48.f - float(variation & 31);
        const float dz = z - tileZ * 128.f - 48.f - float((variation >> 5) & 31);
        const float radius = 20.f + float((variation >> 10) & 15);
        const float inside = 1.f - (dx * dx + dz * dz) / (radius * radius);
        if (inside > 0) {
            const float lip = smootherStep(std::clamp(inside / .20f, 0.f, 1.f)) *
                (1.f - smootherStep(std::clamp((inside - .20f) / .30f, 0.f, 1.f)));
            const float bowl = smootherStep(std::clamp((inside - .28f) / .72f, 0.f, 1.f));
            elevation += 4.f * lip - 17.f * bowl;
        }
        return elevation;
    };

    // Flight height follows a gentle independent curve, so passing a rim cannot lift the camera.
    const float cameraZ = 192.f + (ageMs % 167772160u) * .05f;
    const float flightPhase = float(ageMs % 512000u) / 200.f;
    const float cameraX = 512.f + wave(flightPhase) * .42f;
    const float viewHeight = 87.f + wave(flightPhase + 41.f) * .018f;
    const float horizon = 46.f + wave(flightPhase + 73.f) * .020f;
    const float steering = wave(flightPhase + 64.f) * .66f;
    const float sunX = 139.f - steering * .10f;
    constexpr int sunY = 30;

    for (int x = 0; x < width; ++x) {
        const float slope = (x - width / 2) * 6.f + steering;
        const float bank = (x - width / 2) * wave(flightPhase + 18.f) / 3600.f;
        const float horizonY = horizon + bank;
        int filled = height;
        for (int d = 14; d < 710 && filled > 0; d += 2 + d / 28) {
            const float sampleX = cameraX + slope * d / 800.f;
            const float sampleZ = cameraZ + d;
            const float elevation = terrain(sampleX, sampleZ);
            const int top = std::max(0, int(horizonY + (viewHeight - elevation) * 112.f / d + .5f));
            if (top >= filled) continue;

            const float slopeLight = elevation - terrain(sampleX + 4, sampleZ - 2);
            const float stratum = wave(elevation * 9 + sampleZ / 2) / 14;
            const int soil = std::clamp(int(156.f + elevation / 3.f + slopeLight * 2.f + stratum), 99, 234);
            const int fog = std::min(695, d);
            const int color = (soil * (695 - fog) + 185 * fog) / 695;
            for (int y = top; y < filled; ++y)
                wire[arcadePanelWireIndex(x, y)] = static_cast<uint8_t>(color);
            filled = top;
        }
        for (int y = 0; y < filled; ++y) {
            const float dx = x - sunX, dy = y - sunY;
            const int distanceSquared = int(dx * dx + dy * dy);
            const int glow = std::max(0, 29 - distanceSquared / 54);
            const int dust = int(wave(x * 2 + wave(y * 10) - flightPhase) / 19.f);
            int color = std::clamp(7 + y * 4 / 3 + glow + dust, 0, 95);
            if (distanceSquared < 27) color = 246 + (27 - distanceSquared) / 4;
            wire[arcadePanelWireIndex(x, y)] = static_cast<uint8_t>(color);
        }
    }
}

void VisualEffects::drawSandstorm(uint8_t* wire, uint32_t ageMs) const {
    constexpr int width = LauncherScreen::Width, height = LauncherScreen::Height;
    constexpr int sunX = 129, sunY = 62;
    const int drift = ageMs / 45;
    const int cycle = ageMs % 28000;
    const int center = 23 + cycle * 143 / 28000;
    const int strength = std::min({255, cycle * 255 / 4700, (28000 - cycle) * 255 / 5800});
    const auto wave = [&](int v) { return int(wave_[uint8_t(v)]); };
    const auto light = [&](int x, int y, int value) {
        if (unsigned(x) >= width || unsigned(y) >= height) return;
        auto& dst = wire[arcadePanelWireIndex(x, y)];
        dst = static_cast<uint8_t>(std::clamp(int(dst) + value, 0, 255));
    };

    for (int x = 0; x < width; ++x) {
        const int horizon = 82 + wave(x * 2 + 41) / 37 + wave(x * 5 + 13) / 69;
        const int foreground = 103 + wave(x * 2 + 111) / 20;
        for (int y = 0; y < height; ++y) {
            const int dx = x - sunX, dy = y - sunY;
            const int sun = dx * dx + dy * dy;
            int value = 10 + y / 3 + std::max(0, 55 - sun / 42);
            if (sun < 81) value += (81 - sun) * 2;
            if (y >= horizon) {
                value = 42 + (height - y) / 4 + wave(x * 5 + y * 17 - drift * 2) / 30;
                if (y >= foreground) value = 25 + wave(x * 4 + y * 21 - drift * 3) / 22;
            }
            const int streak = wave(x * 3 - drift * 2 + wave(y * 10) / 3);
            const int haze = wave(y * 18 + wave(x * 2 - drift) / 2 + drift);
            const int lowDust = std::max(0, 27 - std::abs(y - 91));
            value += lowDust * (streak + haze) / 340;
            const int funnel = center + (100 - y) / 3;
            const int shade = std::max(0, 21 - std::abs(x - funnel) - std::abs(y - 72) / 3);
            value -= shade * strength / 255;
            wire[arcadePanelWireIndex(x, y)] = static_cast<uint8_t>(std::clamp(value, 0, 255));
        }
    }

    uint32_t seed = 0xba321fb7u;
    for (int i = 0; i < 2300; ++i) {
        const uint32_t grain = randomStep(seed);
        const int level = (grain >> 16) % 97;
        const int release = (grain >> 24) & 31;
        const int radius = 4 + level * level / 235 + release / 3;
        const int angle = int(grain & 255) + int(ageMs / (13 + level / 8)) + level * 3;
        const int depth = wave(angle + 64) - 128;
        const int stretch = wave(angle) - 128;
        const int sway = (wave(level * 3 - drift) - 128) / 17;
        const int x = center + level / 3 + sway + stretch * radius / 128;
        const int y = 111 - level + depth * radius / 590;
        const int backlight = std::max(0, 47 - std::abs(x - sunX));
        const int glow = (3 + (depth + 128) / 21 + backlight / 8) * strength / 255;
        light(x, y, glow);
        light(x + 1, y, glow / 2);
    }

    for (int i = 0; i < 144; ++i) {
        const uint32_t grain = randomStep(seed);
        const int depth = (grain >> 20) & 15;
        const int x = int(((grain & 255) + ageMs / (18 - depth / 2)) % (width + 20)) - 10;
        const int y = 72 + int((grain >> 8) % 54) + (wave(x * 2 + i * 7) - 128) / 36;
        const int glow = 6 + depth + depth * strength / 95;
        for (int tail = 0; tail <= depth / 5; ++tail) light(x - tail, y, glow / (tail + 1));
    }
}

void VisualEffects::drawSnowForest(uint8_t* wire, uint32_t ageMs, bool daylight) {
    constexpr int width = LauncherScreen::Width, height = LauncherScreen::Height;
    const auto wave = [&](int phase) { return int(wave_[uint8_t(phase)]); };
    const int drift = ageMs / (daylight ? 88 : 24);
    const int gust = wave(ageMs / (daylight ? 124 : 22));
    const int front = wave(ageMs / 91);
    const auto addLight = [&](int x, int y, int amount) {
        if (unsigned(x) >= width || unsigned(y) >= height) return;
        auto& dst = wire[arcadePanelWireIndex(x, y)];
        dst = std::min(int(dst) + amount, 255);
    };

    const auto pathX = [](float z) {
        return 21.f * std::sin(z * .018f) + 7.f * std::sin(z * .037f);
    };
    constexpr float focal = 113.f;
    const float cameraZ = ageMs / (daylight ? 57.f : 28.f);
    const float cameraX = pathX(cameraZ);
    const float slope = (pathX(cameraZ + 3.f) - pathX(cameraZ - 3.f)) / 6.f;
    const float yawCos = 1.f / std::sqrt(1.f + slope * slope);
    const float yawSin = slope * yawCos;
    const float cameraHeight = 24.f + (wave(ageMs / 58) - 128) / 82.f;
    const int horizon = 72 + (wave(ageMs / 58) - 128) / 32;
    const int lightX = 129 - int(yawSin * 65);
    const int lightY = daylight ? 24 : 32;
    const int lightRadius = daylight ? 9 : 13;
    const auto lightVisibility = [&](int x, int y) {
        const int cloud = wave(x * 2 - drift + wave(y * 4 + drift / 3) / 3);
        const int veil = wave(5 * y - 2 * x + drift + wave(x + drift) / 5);
        return daylight ? 155 - cloud / 8 : std::clamp(210 - cloud - veil / 4, 0, 170);
    };
    const int lightStrength = lightVisibility(lightX, lightY);
    for (int x = 0; x < width; ++x) {
        const int ridge = horizon + 3 + (wave(x * 2 + 19) + wave(x * 3 + 107)) / 30;
        for (int y = 0; y < height; ++y) {
            const int cloud = wave(x * 2 - drift + wave(y * 4 + drift / 3) / 3);
            const int veil = wave(5 * y - 2 * x + drift + wave(x + drift) / 5);
            int level = 22 + y / 4 + cloud / 11 + veil / 19;
            if (y >= ridge) level -= 12;
            if (y > horizon) {
                const int powder = wave(x * 3 - drift * 2 + y * 17);
                level += std::min(y - horizon, 24) * (8 + powder / 17) / 24;
            }
            if (daylight) {
                level = 97 + y / 2 + cloud / 19 + veil / 26;
                if (y >= ridge) level = 188 + cloud / 12 + veil / 17 + (y - ridge) / 4;
            }
            const int dx = x - lightX, dy = y - lightY;
            const int radius2 = dx * dx + dy * dy;
            if (radius2 < 38 * 38) {
                const int fog = lightVisibility(x, y);
                const int halo = std::max(0, 55 - radius2 / 25);
                const int disk = std::clamp(lightRadius * lightRadius + 14 - radius2, 0, 28);
                const int surface = wave(x * 11 + y * 17) / 18;
                level += (halo + disk * (132 + surface) / 28) * fog / 170;
            }
            wire[arcadePanelWireIndex(x, y)] = std::min(level, 255);
        }
    }

    struct Vertex { float x, y, depth; };
    const auto cameraDepth = [&](float x, float z) {
        return (z - cameraZ) * yawCos + (x - cameraX) * yawSin;
    };
    const auto project = [&](float x, float y, float z) {
        const float side = (x - cameraX) * yawCos - (z - cameraZ) * yawSin;
        const float depth = 1.f / cameraDepth(x, z);
        return Vertex{width / 2.f + side * focal * depth,
                      horizon + (cameraHeight - y) * focal * depth, depth * 390000.f};
    };

    struct Spruce {
        float x, z, depth, tall, radius;
        uint32_t shape;
    };
    constexpr int chunkSize = 46, chunkCount = 10, treesPerChunk = 10;
    std::array<Spruce, chunkCount * treesPerChunk> trees;
    size_t treeCount = 0;
    const int first = std::max(0, int(cameraZ) / chunkSize - 1);
    for (int chunk = first; chunk < first + chunkCount; ++chunk) {
        uint32_t forest = (uint32_t(chunk) + 1) * 0x9e3779b9u ^ 0x927d81efu;
        for (int i = 0; i < treesPerChunk; ++i) {
            const uint32_t shape = randomStep(forest);
            const float z = chunk * chunkSize + float(randomStep(forest) % 736) / 16.f;
            const float radius = 4.f + ((shape >> 7) & 31) * .28f;
            const float spread = 26.f + radius * 1.4f + ((shape >> 20) & 127) * .95f;
            const float x = pathX(z) + (shape & 1 ? spread : -spread);
            const float depth = cameraDepth(x, z);
            if (depth <= radius + 8.f || depth > 390.f) continue;
            const float side = (x - cameraX) * yawCos - (z - cameraZ) * yawSin;
            if (std::abs(side) > depth * .88f + radius + 6.f) continue;
            trees[treeCount++] = {x, z, depth, 24.f + ((shape >> 13) & 63) * .72f, radius, shape};
        }
    }

    // Soft, narrow silhouettes on the ground, away from the light.
    for (size_t i = 0; i < treeCount; ++i) {
        const auto& tree = trees[i];
        const float length = std::min(tree.tall * (daylight ? 1.65f : .85f),
                                      tree.depth * (daylight ? .86f : .72f));
        const float tipX = tree.x - length * (daylight ? .35f : 1.f);
        const float tipZ = tree.z + length * (daylight ? -.94f : .22f);
        const float root = tree.radius * (daylight ? .78f : .42f);
        const float rootZ = root * (daylight ? -.35f : -1.f);
        if (cameraDepth(tipX, tipZ) <= 6.f) continue;
        const auto a = project(tree.x + root, 0.f, tree.z + rootZ);
        const auto b = project(tree.x - root, 0.f, tree.z - rootZ);
        const auto c = project(tipX, 0.f, tipZ);
        const int darkness = daylight ? std::max(0, 65 - int(tree.depth) / 5) :
            lightStrength * std::max(0, 240 - int(tree.depth)) / 1300;
        arcTriangle(a, b, c, width, height, [&](int x, int y, float u, float v, float along) {
            auto& dst = wire[arcadePanelWireIndex(x, y)];
            const float edgeFade = std::min(1.f, std::min(u, v) * (daylight ? 6.f : 9.f));
            const float opacity = daylight ? edgeFade * (1.f - .62f * along) : edgeFade;
            dst = std::max(0, int(dst) - int(darkness * opacity));
        });
    }

    std::memset(treeDepth_, 0, sizeof(treeDepth_));
    constexpr int sides = 8;
    for (size_t i = 0; i < treeCount; ++i) {
        const auto& tree = trees[i];
        const int haze = std::clamp((int(tree.depth) - 28) * (18 + front / 35) / 36, 0, 192);
        const float lean = (int((tree.shape >> 24) & 15) - 7) * .5f;
        const int tiers = 4 + ((tree.shape >> 4) & 3);
        uint32_t crown = tree.shape ^ 0x2d0b592du;
        const auto face = [&](const Vertex& a, const Vertex& b, const Vertex& c, int shade,
                              int snow, int lit, bool twoUpper) {
            arcTriangle(a, b, c, width, height, [&](int x, int y, float u, float v, float w) {
                const auto depth = uint16_t(u * a.depth + v * b.depth + w * c.depth);
                auto& visible = treeDepth_[y * width + x];
                if (depth <= visible) return;
                visible = depth;
                int material = shade;
                if (daylight && snow >= 2) {
                    const float elevation = twoUpper ? u + w : w;
                    const float lowerSnowline = .35f - snow * .029f;
                    const float upperSnowline = .58f + snow * .024f;
                    const float cover = std::clamp((elevation - lowerSnowline) * 14.f, 0.f, 1.f) *
                        std::clamp((upperSnowline - elevation) * 12.f, 0.f, 1.f);
                    material += int((173 + lit / 4 - material) * cover);
                }
                const int mist = (daylight ? 151 : 49) + wave(5 * y - 2 * x + drift) / 11;
                wire[arcadePanelWireIndex(x, y)] = (material * (255 - haze) + mist * haze) / 255;
            });
        };
        std::array<Vertex, sides> lower, upper;
        for (int tier = -1; tier < tiers; ++tier) {
            const bool trunk = tier < 0;
            const float progress = trunk ? 0.f : float(tier) / tiers;
            const float bottom = trunk ? 0.f : tree.tall * (.17f + .72f * progress);
            const float top = trunk ? tree.tall * .26f :
                std::min(tree.tall, bottom + tree.tall * (2.1f / tiers));
            const float radius = trunk ? tree.radius * .16f : tree.radius * (1.f - .88f * progress);
            const int spin = (tree.shape >> 3) + tier * 11;
            for (int side = 0; side < sides; ++side) {
                const uint32_t branch = randomStep(crown);
                const int angle = spin + side * (256 / sides);
                const float nx = (wave(angle + 64) - 128) / 127.f;
                const float nz = (wave(angle) - 128) / 127.f;
                const float reach = radius * (.74f + float(branch & 63) / 120.f);
                const float skirt = trunk ? 0.f : (int((branch >> 9) & 7) - 3) * .26f;
                const float tipRadius = trunk ? radius * .85f : radius * .12f;
                lower[side] = project(tree.x + lean * progress + nx * reach,
                                      bottom + skirt, tree.z + nz * reach);
                upper[side] = project(tree.x + lean * top / tree.tall + nx * tipRadius,
                                      top, tree.z + nz * tipRadius);
            }
            for (int side = 0; side < sides; ++side) {
                const int next = (side + 1) % sides;
                const int lit = wave(spin + side * (256 / sides) + 28);
                const int snow = trunk ? 0 : int((randomStep(crown) >> 28) & 7);
                const int shade = trunk ? 15 + lit / 31 : 12 + snow * 3 + lit * (50 + lightStrength) / 1040;
                const int foliage = daylight ? shade + (trunk ? 0 : 13 + lit / 10) : shade;
                face(lower[side], lower[next], upper[side], foliage, snow, lit, false);
                face(upper[side], lower[next], upper[next], foliage + snow, snow, lit, true);
            }
        }
    }

    uint32_t seed = 0x9b38aef3u;
    // Subpixel heads and progressively longer trails suggest motion near the lens.
    for (int i = 0; i < (daylight ? 440 : 1450); ++i) {
        const uint32_t grain = randomStep(seed);
        const int layer = i < (daylight ? 320 : 950) ? 0 : i < (daylight ? 420 : 1320) ? 1 : 2;
        if (daylight) {
            const unsigned x16 = ((grain & 65535) + ageMs * (2 + layer * 3) / 8 +
                (wave(int(grain >> 24) + ageMs / 77) - 128) * (1 + layer)) % ((width + 20) * 16);
            const unsigned y16 = (((grain >> 8) & 65535) + ageMs * (4 + layer * 5) / 12) % ((height + 12) * 16);
            const int x = int(x16 >> 4) - 10, y = int(y16 >> 4) - 6;
            const int fx = x16 & 15, fy = y16 & 15;
            const int glow = 16 + layer * 21 + (grain & 15);
            addLight(x, y, glow * (16 - fx) * (16 - fy) / 256);
            addLight(x + 1, y, glow * fx * (16 - fy) / 256);
            addLight(x, y + 1, glow * (16 - fx) * fy / 256);
            addLight(x + 1, y + 1, glow * fx * fy / 256);
            if (layer == 2) {
                addLight(x - 1, y, glow / 3);
                addLight(x + 2, y + 1, glow / 3);
                addLight(x, y - 1, glow / 4);
                addLight(x + 1, y + 2, glow / 4);
            }
            continue;
        }
        const uint32_t speed = 26 + (grain & 15) + 35 * layer;
        const int phase = (grain >> 24) & 255;
        const uint32_t baseX = (grain & 65535) + ageMs * speed / 8;
        const uint32_t baseY = ((grain >> 8) & 65535) + ageMs * (3 + layer * 3) / 4;
        const int sway = (wave(phase + ageMs / 33) - 128) * (2 + layer * 2);
        const int wind = (wave(ageMs / 22 + layer * 13 + 192) - 128) * (4 + 3 * layer);
        const unsigned x16 = (baseX + sway + wind + (1u << 12)) % ((width + 20) * 16);
        const unsigned y16 = baseY % ((height + 12) * 16);
        const int x = int(x16 >> 4) - 10, y = int(y16 >> 4) - 6;
        const int glow = 7 + (grain & 15) + layer * 21 + gust / (24 - layer * 6);
        const int fraction = x16 & 15;
        addLight(x, y, glow * (16 - fraction) / 16);
        addLight(x + 1, y, glow * fraction / 16);
        const int trail = layer * (1 + gust / 73);
        for (int tail = 1; tail <= trail; ++tail)
            addLight(x - tail, y - tail / (4 + gust / 80), glow / (tail + 1));
    }
}

void VisualEffects::drawTree(uint8_t* wire, uint32_t ageMs) {
    constexpr int width = LauncherScreen::Width, height = LauncherScreen::Height;
    std::memset(wire, 0, width * height);
    std::memset(treeDepth_, 0, sizeof(treeDepth_));
    uint32_t snow = 0x7f41b9u;
    for (int i = 0; i < 92; ++i) {
        const auto seed = randomStep(snow);
        const int x = seed % width;
        const int y = ((seed >> 9) + ageMs / (85 + i % 5 * 23)) % height;
        pixel(wire, x, y, 224 + 3 + (seed >> 28));
    }

    const float angle = 2 * Pi * (ageMs % 24000) / 24000.f;
    const auto plot = [&](int x, int y, int depth, uint8_t color) {
        if (x < 0 || x >= width || y < 0 || y >= height) return;
        auto& previous = treeDepth_[y * width + x];
        if (depth < previous) return;
        previous = depth;
        pixel(wire, x, y, color);
    };
    const auto project = [&](float x, float y, float z, int& px, int& py) {
        const float scale = 155.f / (155.f - z);
        px = std::lround(width / 2.f + x * scale);
        py = std::lround(73.f + (y + z * 0.15f) * scale);
    };
    const auto surface = [&](float radius, float y, float nx, float nz, int bank, int shade) {
        const float z = radius * nz;
        int px, py;
        project(radius * nx, y, z, px, py);
        const int depth = std::clamp(int(110 + z * 2), 1, 250);
        const uint8_t color = bank + std::clamp(shade + int(7 * nz - 6 * nx), 1, 31);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                plot(px + dx, py + dy, depth, color);
    };
    float ringX[64], ringZ[64];
    for (int i = 0; i < 64; ++i) {
        const float a = angle + i * (2 * Pi / 64);
        ringX[i] = std::cos(a);
        ringZ[i] = std::sin(a);
    }
    for (int y = 28; y <= 43; ++y)
        for (int spoke = 0; spoke < 32; ++spoke)
            surface(4.f, y, ringX[spoke * 2], ringZ[spoke * 2], 32, 14);

    constexpr int tiers = 4;
    for (int tier = 0; tier < tiers; ++tier) {
        const float top = -55.f + tier * 18.f;
        const float radius = 13.f + tier * 7.f;
        for (int spoke = 0; spoke < 64; ++spoke) {
            const float a = spoke * (2 * Pi / 64);
            const float fringe = std::cos(7 * a + tier) + .45f * std::sin(13 * a);
            for (int row = 0; row <= 32; ++row) {
                const float t = row / 32.f;
                surface(radius * t * (.93f + .08f * t * fringe),
                        top + 27.f * t + 2.f * t * t * fringe, ringX[spoke], ringZ[spoke], 0,
                        18 + int(4 * fringe) - row / 9);
            }
        }
    }
    const auto ornament = [&](float radius, float y, float a, int size, int bank, int light) {
        const float z = radius * std::sin(a);
        int px, py;
        project(radius * std::cos(a), y, z, px, py);
        for (int dy = -size; dy <= size; ++dy) {
            for (int dx = -size; dx <= size; ++dx) {
                const int squared = dx * dx + dy * dy;
                if (squared > size * size) continue;
                const int roundness = int(std::sqrt(float(size * size - squared)));
                const int depth = std::clamp(int(111 + (z + roundness) * 2), 1, 255);
                const int shade = std::clamp(light + 3 * (roundness - dx - dy - size / 2), 1, 31);
                plot(px + dx, py + dy, depth, bank + shade);
            }
        }
    };
    for (int tier = 0; tier < tiers; ++tier) {
        const float top = -55.f + tier * 18.f, radius = 13.f + tier * 7.f;
        const int balls = 4 + tier * 2;
        for (int i = 0; i < balls; ++i) {
            const float a = angle + i * (2 * Pi / balls) + tier * 1.11f;
            ornament(radius * .78f + 3.f, top + 21.f + (i % 3 - 1) * 2.f,
                     a, 2 + (i + tier) % 2, 64 + 32 * ((i + tier) % 4), 22);
        }
        for (int i = 0; i < 16; ++i) {
            const float a = angle + i * (2 * Pi / 16);
            const float t = .48f + .012f * i;
            const int phase = (ageMs / 110 + i * 3 + tier * 7) % 24;
            ornament(radius * t + 3.5f, top + 27.f * t, a, 1, 128,
                     30 - std::abs(12 - phase));
        }
    }
    const int glint = int(ageMs / 180 % 12);
    for (int dy = -7; dy <= 7; ++dy)
        for (int dx = -7; dx <= 7; ++dx)
            if (std::abs(dx) + std::abs(dy) <= 3 || dx == 0 || dy == 0 ||
                (std::abs(dx) == std::abs(dy) && std::abs(dx) <= 4))
                pixel(wire, width / 2 + dx, 13 + dy,
                      128 + std::clamp(34 - 2 * (std::abs(dx) + std::abs(dy)) - glint / 3, 1, 31));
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

void VisualEffects::drawRain(uint8_t* wire, uint32_t ageMs) {
    static constexpr struct Building { int left, right, roof, hue; } skyline[] = {
        {0, 10, 26, 64}, {12, 23, 19, 128}, {25, 34, 27, 192}, {36, 49, 12, 64},
        {51, 59, 22, 128}, {61, 71, 29, 192}, {73, 84, 16, 128}, {86, 96, 23, 64},
    };
    constexpr int width = LauncherScreen::Width, height = LauncherScreen::Height;
    constexpr int shore = 88;
    const int phase = ageMs / 22 % 256;
    for (int x = 0; x < width; ++x) {
        const int distantRoof = 44 + (x / 10 * 13 % 14) * 2;
        for (int y = 0; y < shore; ++y) {
            const int haze = 3 + y / 10 + wave_[uint8_t((x * 3 + y * 5 - phase) / 2)] / 36;
            pixel(wire, x, y, y < distantRoof ? haze : 5 + (y % 10 == 0 && x % 10 == 2 ? 18 : 0));
        }
    }
    for (const auto& b : skyline) {
        const int left = b.left * 2, right = b.right * 2, roof = b.roof * 2;
        for (int y = roof; y < shore; ++y) {
            for (int x = left; x < right; ++x) {
                const int column = x - left, floor = y - roof;
                int brightness = 6;
                if (floor == 0 || x == left || x == right - 1) brightness = 14;
                if (column % 6 == 4 && floor % 8 < 4 && floor > 5) {
                    const int window = (column / 6 * 17 + floor / 8 * 11 + b.left) % 13;
                    brightness = window < 4 ? 9 : 30 + window + wave_[uint8_t(phase + window * 19)] / 32;
                }
                if (column == 2 && floor >= 4 && floor <= 24) brightness = 59 - floor / 8;
                if (y >= shore - 3) brightness = (x + b.roof * 2) % 8 < 2 ? 61 : 39;
                pixel(wire, x, y, b.hue + brightness);
            }
        }
        const int antenna = (left + right) / 2;
        for (int y = roof - 10; y < roof; ++y) pixel(wire, antenna, y, 21);
        pixel(wire, antenna, roof - 10, 128 + 18 + wave_[uint8_t(phase + b.left * 7)] / 7);
    }
    for (int y = shore; y < height; ++y) {
        const int depth = y - shore;
        const int sourceY = shore - 1 - depth * 2;
        for (int x = 0; x < width; ++x) {
            const int wave = wave_[uint8_t((y * 23 + x * 4) / 2 - phase * 3)];
            const int shift = (wave - 128) * (depth + 8) / 640;
            const int sourceX = std::clamp(x + shift, 0, width - 1);
            const int reflected = wire[arcadePanelWireIndex(sourceX, sourceY)];
            const int light = (reflected & 63) * (46 - depth) / 60;
            pixel(wire, x, y, (reflected & 192) + light * (100 + wave / 2) / 220);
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

void VisualEffects::drawInk(uint8_t* wire, uint32_t ageMs) const {
    constexpr int width = LauncherScreen::Width, height = LauncherScreen::Height;
    const int phase = ageMs / 31 % 256;
    for (int y = 0; y < height; ++y) {
        const int blueDepth = height - 1 - y, roseDepth = y;
        const int blueCenter = 54 + blueDepth * 3 / 5 +
                               (wave_[uint8_t(blueDepth * 7 / 2 - phase)] - 128) * (blueDepth + 24) / 650;
        const int roseCenter = 138 - roseDepth * 3 / 5 +
                               (wave_[uint8_t(roseDepth * 3 - phase + 71)] - 128) * (roseDepth + 24) / 590;
        for (int x = 0; x < width; ++x) {
            const int blueCurl = wave_[uint8_t((x * 8 - y * 5) / 2 + phase * 2)] - 128;
            const int roseCurl = wave_[uint8_t((x * 7 + y * 6) / 2 - phase * 2)] - 128;
            const int blueDistance = std::abs(x - blueCenter + blueCurl * (blueDepth + 16) / 850);
            const int roseDistance = std::abs(x - roseCenter + roseCurl * (roseDepth + 16) / 910);
            const int blueBody = std::max(0, 36 + blueDepth / 7 - 2 * blueDistance);
            const int roseBody = std::max(0, 36 + roseDepth / 7 - 2 * roseDistance);
            const int blueFold = wave_[uint8_t((blueDistance * 25 + y * 7 + blueCurl) / 2 - phase)] / 22;
            const int roseFold = wave_[uint8_t((roseDistance * 27 - y * 9 + roseCurl) / 2 + phase)] / 22;
            const int blue = std::min(15, blueBody * (4 + blueFold) / 42);
            const int rose = std::min(15, roseBody * (4 + roseFold) / 42);
            pixel(wire, x, y, (rose << 4) | blue);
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
