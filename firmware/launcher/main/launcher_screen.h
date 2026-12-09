#pragma once

#include <stdint.h>

class LauncherScreen {
public:
    enum class Status { Ready, Copying, NoCard, LaunchFailed };
    struct Rgb { uint8_t red, green, blue; };

    static constexpr int Width = 192;
    static constexpr int Height = 128;
    static uint32_t colorRgb101010(unsigned index, uint8_t brightness);
    static void fillFirePalette(uint32_t* palette, uint8_t brightness);

    void advance();
    void drawFire(uint8_t* wire) const;
    void drawFire1024(uint16_t* wire, unsigned elapsedMs, unsigned intervalMs) const;
    void draw(uint8_t* wire, const char* const* titles, int count, int selected,
              bool demo, unsigned seconds, Status status, int batteryPercent) const;
    static constexpr int ScanPhases = 2;
    static constexpr int ScanSlots = 11;
    static constexpr int ScanStepsPerRow = ScanSlots * ScanPhases;
    static constexpr int ScanSteps = 32 * ScanStepsPerRow;
    static constexpr int scanBit(int step) {
        const int slot = (step / ScanPhases) % ScanSlots;
        return slot < 9 ? slot : 9;
    }
    static constexpr int scanClocks(int step) {
        const int bit = scanBit(step);
        return 1 << (bit < 8 ? bit : 8);
    }
    static constexpr int scanHoldMs(int step) {
        if (step % ScanPhases) return 150;
        const int bit = scanBit(step);
        return 100 + 70 * (bit < 8 ? bit : 8);
    }
    static void drawHub75Scan(uint8_t* wire, uint32_t* palette, int step, bool playing);
    static void drawWifiUpdate(uint8_t* wire, const char* label, unsigned progress);
    void drawEffects(uint8_t* wire, int selected, bool copying) const;

private:
    uint32_t nextRandom();

    static constexpr int HeatWidth = Width / 2;
    static constexpr int HeatHeight = Height / 2;
    static constexpr int FuelSpacing = 8;
    static constexpr int FuelPoints = HeatWidth / FuelSpacing + 1;
    uint8_t heat_[HeatHeight][HeatWidth] = {};
    uint8_t previousHeat_[HeatHeight][HeatWidth] = {};
    uint8_t fuel_[FuelPoints] = {}, targets_[FuelPoints] = {};
    uint32_t random_ = 0x1ae27f9b;
    unsigned steps_ = 0;
};
