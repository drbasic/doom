#pragma once

#include <stdint.h>

enum class VisualEffect : uint8_t {
    Flame, Aurora, Plasma, Starfield, Tunnel, LiquidMetal, Jellyfish, MagneticStorm, Surf, Kaleidoscope,
    NeonRain, LunarEclipse, Ink, Circuit, Morph, Count,
};
constexpr int EffectCount = static_cast<int>(VisualEffect::Count);
constexpr int EffectOptions = EffectCount + 1;

const char* effectTitle(VisualEffect effect);
const char* effectCommand(VisualEffect effect);

class EffectCycle {
public:
    void start(int option, uint32_t now, uint32_t seed);
    bool update(uint32_t now);
    VisualEffect effect() const { return effect_; }
    uint32_t age(uint32_t now) const { return now - started_; }
    uint32_t sequenceSeed() const { return rng_; }
    uint8_t brightness(uint32_t now) const;
    bool random() const { return random_; }

private:
    uint32_t started_ = 0, rng_ = 1;
    VisualEffect effect_ = VisualEffect::Flame;
    bool random_ = false;
};

class VisualEffects {
public:
    VisualEffects();
    void draw(uint8_t* wire, VisualEffect effect, uint32_t ageMs, uint32_t sequenceSeed);
    void fillPalette(uint32_t* palette, VisualEffect effect, uint8_t brightness,
                     uint32_t ageMs = 0, uint32_t sequenceSeed = 0) const;
    void resetMorph();
    void stepMorph(int direction, uint32_t ageMs, uint32_t seed);
    void resumeMorph(uint32_t ageMs);
    void rotateMorph(int right, int down, uint32_t ageMs);

private:
    static constexpr int Width = 96, Height = 64;
    void drawAurora(uint8_t* wire, uint32_t ageMs) const;
    void drawPlasma(uint8_t* wire, uint32_t ageMs) const;
    void drawStars(uint8_t* wire, uint32_t ageMs) const;
    void drawTunnel(uint8_t* wire, uint32_t ageMs);
    void drawMetal(uint8_t* wire, uint32_t ageMs);
    void drawJellyfish(uint8_t* wire, uint32_t ageMs);
    void drawMagneticStorm(uint8_t* wire, uint32_t ageMs) const;
    void drawSurf(uint8_t* wire, uint32_t ageMs) const;
    void drawKaleidoscope(uint8_t* wire, uint32_t ageMs);
    void drawRain(uint8_t* wire, uint32_t ageMs);
    void drawEclipse(uint8_t* wire, uint32_t ageMs) const;
    void drawInk(uint8_t* wire, uint32_t ageMs) const;
    void drawCircuit(uint8_t* wire, uint32_t ageMs) const;
    void drawMorph(uint8_t* wire, uint32_t ageMs, uint32_t sequenceSeed);
    int64_t morphTime(uint32_t ageMs) const;
    void preparePolarMap();

    uint8_t wave_[256];
    uint8_t angle_[Height][Width], depth_[Height][Width], radius_[Height][Width];
    uint16_t field_[Height][Width];
    static constexpr int MorphGroupCapacity = 768;
    struct MorphGroup { int x, y, z, count; };
    struct MorphScreenPoint {
        float light;
        uint8_t col, row, depth, tint;
    };
    struct SurfacePoint { float x, y, inverseDepth; };
    void rasterizeMorphTriangle(const SurfacePoint& a, const SurfacePoint& b, const SurfacePoint& c);
    MorphGroup morphGroups_[MorphGroupCapacity];
    MorphScreenPoint morphScreen_[MorphGroupCapacity];
    SurfacePoint morphSurface_[MorphGroupCapacity];
    uint8_t morphDepth_[Height][Width];
    uint8_t morphSurfaceDepth_[Height][Width];
    int64_t morphFrom_ = 0, morphTo_ = 0;
    uint32_t morphSteppedAt_ = 0;
    float morphTurnOffset_ = 0;
    bool morphManual_ = false;
    uint32_t morphRotatedAt_ = 0;
    float morphYaw_ = 0, morphPitch_ = 0;
    bool polarReady_ = false;
};
