#include "launcher_screen.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include "portrait_panel_layout.h"
#include "visual_effects.h"
#include "wifi_update.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

extern "C" const uint8_t font8x8_basic[128][8];

namespace {

enum : uint8_t { Ink = 192, Copper, Muted, Cream, Amber, Highlight, FlameSwatch,
                 StarSwatch, RainSwatch, InkSwatch, CircuitSwatch, MorphSwatch, ModelsSwatch, RaySwatch, ScanSwatch, TreeSwatch, SandstormSwatch, MarsSwatch, SnowstormSwatch, SunnySnowSwatch };
static_assert(SunnySnowSwatch - FlameSwatch + 1 == EffectCount);

void rect(uint8_t* wire, int left, int top, int width, int height, uint8_t color) {
    for (int y = top; y < top + height; ++y)
        for (int x = left; x < left + width; ++x)
            wire[arcadePanelWireIndex(x, y)] = color;
}

void shade(uint8_t* wire, int left, int top, int width, int height) {
    for (int y = top; y < top + height; ++y)
        for (int x = left; x < left + width; ++x) {
            auto& pixel = wire[arcadePanelWireIndex(x, y)];
            pixel = 128 + pixel / 2;
        }
}

void text(uint8_t* wire, int x, int y, const char* label, uint8_t color, int scale = 1) {
    for (; *label; ++label, x += 8 * scale)
        for (int row = 0; row < 8; ++row) {
            const uint8_t bits = font8x8_basic[uint8_t(*label) & 127][row];
            for (int col = 0; col < 8; ++col)
                if (bits & (1 << col)) rect(wire, x + col * scale, y + row * scale, scale, scale, color);
        }
}

struct FireRgb { float red, green, blue; };

FireRgb fireColor(float index) {
    static constexpr struct {
        unsigned index;
        LauncherScreen::Rgb rgb;
    } stops[] = {
        {0, {3, 1, 7}}, {16, {42, 2, 24}}, {38, {146, 8, 22}},
        {66, {242, 47, 8}}, {94, {255, 151, 22}}, {127, {255, 245, 145}},
    };
    unsigned next = 1;
    while (index > stops[next].index) ++next;
    const auto& a = stops[next - 1];
    const auto& b = stops[next];
    const float fraction = (index - a.index) / (b.index - a.index);
    const auto interpolate = [&](uint8_t LauncherScreen::Rgb::*channel) {
        const auto slope = [&](unsigned left) {
            return float(stops[left + 1].rgb.*channel - stops[left].rgb.*channel) /
                   (stops[left + 1].index - stops[left].index);
        };
        const auto tangent = [](float left, float right) {
            return left * right > 0 ? 2 * left * right / (left + right) : 0.0f;
        };
        const float span = b.index - a.index, segment = slope(next - 1);
        const float start = next > 1 ? tangent(slope(next - 2), segment) : segment;
        const float end = next + 1 < sizeof(stops) / sizeof(stops[0]) ? tangent(segment, slope(next)) : segment;
        const float t = fraction, s = 1 - t;
        return std::clamp((a.rgb.*channel) * s * s * (1 + 2 * t) + (b.rgb.*channel) * t * t * (3 - 2 * t)
                          + span * t * s * (s * start - t * end), 0.0f, 255.0f);
    };
    return {interpolate(&LauncherScreen::Rgb::red), interpolate(&LauncherScreen::Rgb::green),
            interpolate(&LauncherScreen::Rgb::blue)};
}

uint32_t packFireColor(FireRgb color, uint8_t brightness) {
    const float scale = brightness * (1023.0f / (255 * 255));
    const auto channel = [&](float value) { return uint32_t(value * scale + 0.5f); };
    return (channel(color.red) << 20) | (channel(color.green) << 10) | channel(color.blue);
}

}

void LauncherScreen::fillFirePalette(uint32_t* palette, uint8_t brightness) {
    for (int i = 0; i < 1024; ++i)
        palette[i] = packFireColor(fireColor(i * (127.0f / 1023)), brightness);
}

uint32_t LauncherScreen::colorRgb101010(unsigned index, uint8_t brightness) {
    static constexpr Rgb ui[] = {
        {15, 5, 9}, {155, 68, 52}, {221, 196, 180},
        {255, 248, 230}, {255, 160, 40}, {255, 218, 111},
        {255, 102, 37}, {137, 185, 255}, {255, 61, 171},
        {107, 132, 255}, {71, 255, 169}, {133, 225, 255}, {211, 172, 111}, {255, 115, 74}, {92, 222, 255},
    };
    FireRgb color{};
    if (index < 128) {
        color = fireColor(index);
    } else if (index < Ink) {
        const auto fire = fireColor((index - 128) * 2);
        color = {9 + fire.red / 10, 4 + fire.green / 16, 8 + fire.blue / 16};
    } else if (index == SunnySnowSwatch) {
        color = {255, 215, 120};
    } else if (index == SnowstormSwatch) {
        color = {206, 230, 255};
    } else if (index == MarsSwatch) {
        color = {255, 108, 61};
    } else if (index == SandstormSwatch) {
        color = {255, 164, 83};
    } else if (index == TreeSwatch) {
        color = {67, 218, 112};
    } else if (index - Ink < sizeof(ui) / sizeof(ui[0])) {
        const auto entry = ui[index - Ink];
        color = {float(entry.red), float(entry.green), float(entry.blue)};
    }
    return packFireColor(color, brightness);
}

uint32_t LauncherScreen::nextRandom() {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return random_;
}

void LauncherScreen::advance() {
    std::memcpy(previousHeat_, heat_, sizeof(heat_));
    for (int i = 0; i < FuelPoints; ++i) {
        if ((steps_ + i * 3) % 19 == 0) targets_[i] = 64 + nextRandom() % 192;
        fuel_[i] = (3 * fuel_[i] + targets_[i]) / 4;
    }
    ++steps_;
    for (int x = 0; x < HeatWidth; ++x) {
        const int point = x / FuelSpacing, part = x % FuelSpacing;
        const int mix = part * part * (3 * FuelSpacing - 2 * part) * 256 /
                        (FuelSpacing * FuelSpacing * FuelSpacing);
        const int fuel = (fuel_[point] * (256 - mix) + fuel_[point + 1] * mix) / 256;
        heat_[HeatHeight - 1][x] = std::min(255, fuel + 26);
    }
    // Advance from the top so every cell reads the previous heat from below.
    for (int y = 0; y < HeatHeight - 1; ++y) {
        const uint8_t* next = heat_[y + 1];
        const uint8_t* deep = heat_[std::min(y + 2, HeatHeight - 1)];
        for (int x = 0; x < HeatWidth; ++x) {
            const int energy = (next[std::max(x - 1, 0)] + next[x] + next[std::min(x + 1, HeatWidth - 1)] + deep[x]) / 4;
            heat_[y][x] = std::max(0, energy - 3);
        }
    }
}

void LauncherScreen::drawFire1024(uint16_t* wire, unsigned elapsedMs, unsigned intervalMs) const {
    const int fraction = std::min(elapsedMs, intervalMs) * 256 / intervalMs;
    for (int y = 0; y < Height; ++y) {
        const int top = y / 2, bottom = std::min(top + 1, HeatHeight - 1), fy = y % 2;
        for (int x = 0; x < Width; ++x) {
            const int left = x / 2, right = std::min(left + 1, HeatWidth - 1), fx = x % 2;
            const auto interpolate = [&](const auto& field) {
                const int a = field[top][left] * (2 - fx) + field[top][right] * fx;
                const int b = field[bottom][left] * (2 - fx) + field[bottom][right] * fx;
                return a * (2 - fy) + b * fy;
            };
            const int heat = interpolate(previousHeat_) * (256 - fraction) + interpolate(heat_) * fraction;
            wire[arcadePanelWireIndex(x, y)] = (heat * 1023 + 130560) / 261120;
        }
    }
}

void LauncherScreen::drawFire(uint8_t* wire) const {
    // Interpolate the half-resolution heat field before quantizing to the fire palette.
    static constexpr int threshold[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5},
    };
    for (int y = 0; y < Height; ++y) {
        const auto* top = heat_[y / 2];
        const auto* bottom = heat_[std::min(y / 2 + 1, HeatHeight - 1)];
        const int fy = y % 2;
        for (int x = 0; x < Width; ++x) {
            const int left = x / 2, right = std::min(left + 1, HeatWidth - 1), fx = x % 2;
            const int upper = top[left] * (2 - fx) + top[right] * fx;
            const int lower = bottom[left] * (2 - fx) + bottom[right] * fx;
            const int heat = upper * (2 - fy) + lower * fy;
            const int index = (heat * 2 + threshold[y % 4][x % 4]) / 16;
            wire[arcadePanelWireIndex(x, y)] = std::min(127, index);
        }
    }
}

void LauncherScreen::draw(uint8_t* wire, const char* const* titles, int count, int selected,
                          bool demo, unsigned seconds, Status status, int batteryPercent) const {
    drawFire(wire);
    text(wire, 40, 8, "ARCADE", Ink, 2);
    text(wire, 38, 6, "ARCADE", Cream, 2);

    rect(wire, 138, 7, 54, 14, Ink);
    const bool known = batteryPercent >= 0;
    const uint8_t chargeColor = !known ? Muted : batteryPercent <= 20 ? RaySwatch :
        batteryPercent <= 40 ? Amber : CircuitSwatch;
    rect(wire, 141, 10, 14, 8, chargeColor);
    rect(wire, 155, 12, 2, 4, chargeColor);
    rect(wire, 142, 11, 12, 6, Ink);
    if (known && batteryPercent > 0)
        rect(wire, 142, 11, (12 * batteryPercent + 99) / 100, 6, chargeColor);
    char charge[6] = "--";
    if (known) std::snprintf(charge, sizeof(charge), "%u%%", unsigned(batteryPercent) % 101);
    text(wire, 190 - 8 * int(std::strlen(charge)), 10, charge, chargeColor);

    const int rows = std::min(count, 4);
    const int first = std::clamp(selected - rows + 1, 0, count - rows);
    const int spacing = rows == 4 ? 15 : 19;
    const int start = rows == 4 ? 25 : 29 + (3 - rows) * 9;
    for (int i = first; i < first + rows; ++i) {
        const int top = start + spacing * (i - first);
        const bool c64 = i == count - 1;
        const bool current = i == selected;
        shade(wire, 8, top, 172, spacing - 2);
        rect(wire, 8, top, current ? 2 : 1, spacing - 2, current ? Amber : Copper);
        rect(wire, 10, top, 170, 1, current ? Amber : Copper);
        text(wire, 15, top + 5, titles[i], current ? Cream : Muted);

        for (int mode = 0; mode < (c64 ? 1 : 2); ++mode) {
            const int left = c64 ? 129 : 84 + mode * 45;
            const bool active = current && (c64 || mode == int(demo));
            rect(wire, left, top + 2, 41, 13, active ? Highlight : Ink);
            rect(wire, left, top + 14, 41, 1, active ? Amber : Copper);
            text(wire, left + 5, top + 5, mode == 0 ? "PLAY" : "DEMO", active ? Ink : Muted);
        }
    }

    const auto entry = [&](int top, const char* title, bool active) {
        shade(wire, 8, top, 172, 13);
        rect(wire, 8, top, active ? 2 : 1, 13, active ? Amber : Copper);
        rect(wire, 10, top, 170, 1, active ? Amber : Copper);
        text(wire, 16, top + 3, title, active ? Cream : Muted);
        rect(wire, 129, top + 2, 41, 10, active ? Highlight : Ink);
        text(wire, 134, top + 3, "OPEN", active ? Ink : Muted);
    };
    entry(88, "EFFECTS", selected == count);
    entry(103, "WI-FI UPDATE", selected == count + 1);

    shade(wire, 8, 118, 176, 10);
    if (status == Status::Copying) {
        text(wire, 56, 120, "COPY TO SD", Highlight);
    } else if (status == Status::LaunchFailed) {
        text(wire, 44, 120, "LAUNCH FAILED", Highlight);
    } else {
        text(wire, 9, 120, "X START", Cream);
        if (status == Status::NoCard) {
            text(wire, 137, 120, "NO SD", Highlight);
        } else {
            char timer[16];
            std::snprintf(timer, sizeof(timer), "DOOM DEMO %02u", seconds);
            text(wire, 80, 120, timer, Muted);
        }
    }
}

void LauncherScreen::drawWifiUpdate(uint8_t* wire, const char* label, unsigned progress) {
    std::memset(wire, Ink, Width * Height);
    text(wire, 40, 14, "WI-FI UPDATE", Cream);
    text(wire, 44, 36, WifiUpdate::Network, Highlight);
    text(wire, 48, 49, "192.168.4.1", Muted);
    text(wire, 40, 70, label, Cream);
    rect(wire, 12, 87, 168, 6, Copper);
    rect(wire, 12, 87, int(progress * 168 / 100), 6, Highlight);
    text(wire, 36, 109, "O BACK", Muted);
}

void LauncherScreen::drawEffects(uint8_t* wire, int selected, bool copying) const {
    drawFire(wire);
    text(wire, 42, 7, "EFFECTS", Ink, 2);
    text(wire, 40, 5, "EFFECTS", Cream, 2);

    constexpr int rows = 6;
    constexpr int listTop = 28, rowHeight = 13;
    constexpr int listHeight = rows * rowHeight - 2;
    const int first = std::clamp(selected - rows + 1, 0, EffectOptions - rows);
    for (int row = 0; row < rows; ++row) {
        const int i = first + row;
        const int top = listTop + row * rowHeight;
        const bool current = i == selected;
        shade(wire, 8, top, 172, 11);
        if (current) rect(wire, 8, top, 172, 11, Highlight);
        text(wire, 16, top + 2, i == 0 ? "RANDOM" : effectTitle(static_cast<VisualEffect>(i - 1)),
             current ? Ink : Muted);
        if (i == 0) {
            text(wire, 128, top + 2, "1 MIN", current ? Ink : Cream);
        } else {
            rect(wire, 158, top + 3, 11, 5, FlameSwatch + i - 1);
        }
    }
    constexpr int thumb = listHeight * rows / EffectOptions;
    const int offset = (listHeight - thumb) * first / (EffectOptions - rows);
    rect(wire, 185, listTop, 2, listHeight, Ink);
    rect(wire, 185, listTop + offset, 2, thumb, Amber);

    shade(wire, 8, 109, 176, 16);
    if (copying) {
        text(wire, 56, 114, "COPY TO SD", Highlight);
    } else {
        text(wire, 9, 114, "X START", Cream);
        text(wire, 101, 114, "O/OPT BACK", Muted);
    }
}

void LauncherScreen::drawHub75Scan(uint8_t* wire, uint32_t* palette, int step, bool playing) {
    constexpr int panelWidth = Width / 3;
    constexpr int levels = 6;
    constexpr unsigned input[] = {0, 248, 460, 656, 869, 983};
    constexpr int rgbBitBase = levels * levels * levels;
    constexpr int white = rgbBitBase + 7;
    constexpr int cyan = rgbBitBase + 8;
    constexpr int amber = rgbBitBase + 9;
    const auto rgb = [](unsigned r, unsigned g, unsigned b) { return (r << 20) | (g << 10) | b; };

    unsigned pwm[levels];
    for (int i = 0; i < levels; ++i)
        pwm[i] = hub75QuantizeCie(hub75CieFrom10Bit(input[i]), 10, true);
    std::memset(palette, 0, 256 * sizeof(*palette));
    for (int r = 0; r < levels; ++r)
        for (int g = 0; g < levels; ++g)
            for (int b = 0; b < levels; ++b)
                palette[(r * levels + g) * levels + b] = rgb(input[r], input[g], input[b]);
    for (int mask = 0; mask < 8; ++mask)
        palette[rgbBitBase + mask] = rgb(mask & 1 ? 1023 : 0, mask & 2 ? 1023 : 0, mask & 4 ? 1023 : 0);
    palette[white] = rgb(670, 670, 670);
    palette[cyan] = rgb(190, 770, 940);
    palette[amber] = rgb(900, 600, 100);

    const int row = step / ScanStepsPerRow;
    const int slot = (step / ScanPhases) % ScanSlots;
    const int phase = step % ScanPhases;
    const int bit = scanBit(step);
    const int clocks = scanClocks(step);
    const bool illuminated = phase == 0;
    std::memset(wire, 0, Width * Height);

    // Different PWM words on the three channels make the very same pixel change hue across bits.
    constexpr int bands[][3] = {
        {1, 3, 5}, {5, 1, 3}, {3, 5, 1}, {0, 2, 4},
        {4, 0, 2}, {2, 4, 0}, {5, 4, 2}, {2, 1, 3},
    };
    for (int y = 0; y < Height; ++y) {
        for (int x = 0; x < panelWidth; ++x) {
            const auto& channels = bands[(y / 16 + x / 8) % 8];
            const int r = channels[0], g = channels[1], b = channels[2];
            const int index = (r * levels + g) * levels + b;
            wire[arcadePanelWireIndex(panelWidth + x, y)] = index;
            // A portrait panel has 64 physical rows across its width and 128 columns down.
            const int physicalRow = panelWidth - 1 - x;
            if (illuminated && physicalRow % 32 == row) {
                const unsigned mask = ((pwm[r] >> bit) & 1u) |
                    (((pwm[g] >> bit) & 1u) << 1) | (((pwm[b] >> bit) & 1u) << 2);
                wire[arcadePanelWireIndex(x, y)] = rgbBitBase + mask;
            }
        }
    }

    const auto label = [&](int y, const char* value, uint8_t color) {
        text(wire, 2 * panelWidth + (panelWidth - 8 * int(std::strlen(value))) / 2, y, value, color);
    };
    char line[16];
    label(3, "HUB75", white);
    label(19, illuminated ? "PWM ON" : "PWM OFF", illuminated ? amber : cyan);
    std::snprintf(line, sizeof(line), "%d MS", scanHoldMs(step));
    label(30, line, amber);
    label(41, "ROWS", cyan);
    std::snprintf(line, sizeof(line), "%02u/%02u", unsigned(row) & 31u, (unsigned(row) & 31u) + 32u);
    label(52, line, white);
    const char subBit = bit == 9 ? (slot == 9 ? 'A' : 'B') : ' ';
    std::snprintf(line, sizeof(line), "BIT %d%c", bit, subBit);
    label(68, line, cyan);
    std::snprintf(line, sizeof(line), "%d CLK", clocks);
    label(79, line, white);
    const int halfNanoseconds = clocks * 125;
    if (halfNanoseconds & 1) std::snprintf(line, sizeof(line), "%d.5 NS", halfNanoseconds / 2);
    else std::snprintf(line, sizeof(line), "%d NS", halfNanoseconds / 2);
    label(96, line, white);
    label(114, playing ? "RUNNING" : "PAUSED", amber);
}
