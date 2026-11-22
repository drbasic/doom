#include "launcher_screen.h"

#include <algorithm>
#include <cstdio>
#include "portrait_panel_layout.h"
#include "visual_effects.h"

extern "C" const uint8_t font8x8_basic[128][8];

namespace {

enum : uint8_t { Ink = 192, Copper, Muted, Cream, Amber, Highlight, FlameSwatch,
                 AuroraSwatch, PlasmaSwatch, StarSwatch, TunnelSwatch,
                 MetalSwatch, JellySwatch, MagneticSwatch, SurfSwatch, KaleidoscopeSwatch,
                 RainSwatch, EclipseSwatch, InkSwatch, CircuitSwatch, MorphSwatch };
static_assert(MorphSwatch - FlameSwatch + 1 == EffectCount);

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

LauncherScreen::Rgb fireColor(unsigned index) {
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
    const int offset = index - a.index, span = b.index - a.index;
    return {
        uint8_t(a.rgb.red + (b.rgb.red - a.rgb.red) * offset / span),
        uint8_t(a.rgb.green + (b.rgb.green - a.rgb.green) * offset / span),
        uint8_t(a.rgb.blue + (b.rgb.blue - a.rgb.blue) * offset / span),
    };
}

}

LauncherScreen::Rgb LauncherScreen::color(unsigned index) {
    if (index < 128) return fireColor(index);
    if (index < Ink) {
        const auto fire = fireColor((index - 128) * 2);
        return {uint8_t(9 + fire.red / 10), uint8_t(4 + fire.green / 16), uint8_t(8 + fire.blue / 16)};
    }
    static constexpr Rgb ui[] = {
        {15, 5, 9}, {155, 68, 52}, {221, 196, 180},
        {255, 248, 230}, {255, 160, 40}, {255, 218, 111},
        {255, 102, 37}, {37, 234, 161}, {240, 67, 157}, {137, 185, 255}, {160, 61, 255},
        {159, 221, 241}, {160, 109, 250}, {76, 213, 255}, {69, 244, 200}, {255, 134, 133},
        {255, 61, 171}, {231, 97, 68}, {107, 132, 255}, {71, 255, 169},
        {133, 225, 255},
    };
    return index - Ink < sizeof(ui) / sizeof(ui[0]) ? ui[index - Ink] : Rgb{};
}

uint32_t LauncherScreen::nextRandom() {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return random_;
}

void LauncherScreen::advance() {
    for (int i = 0; i < FuelPoints; ++i) {
        if ((steps_ + i * 3) % 19 == 0) targets_[i] = 64 + nextRandom() % 192;
        fuel_[i] = (3 * fuel_[i] + targets_[i]) / 4;
    }
    ++steps_;
    for (int x = 0; x < HeatWidth; ++x) {
        const int point = x / FuelSpacing, part = x % FuelSpacing;
        const int fuel = (fuel_[point] * (FuelSpacing - part) + fuel_[point + 1] * part) / FuelSpacing;
        heat_[HeatHeight - 1][x] = std::min(255, fuel + int(nextRandom() & 63));
    }
    // Advance from the top so every cell reads the previous heat from below.
    for (int y = 0; y < HeatHeight - 1; ++y) {
        const uint8_t* next = heat_[y + 1];
        const uint8_t* deep = heat_[std::min(y + 2, HeatHeight - 1)];
        for (int x = 0; x < HeatWidth; ++x) {
            const int energy = (next[std::max(x - 1, 0)] + next[x] + next[std::min(x + 1, HeatWidth - 1)] + deep[x]) / 4;
            heat_[y][x] = std::max(0, energy - 2 - int(nextRandom() & 3));
        }
    }
}

void LauncherScreen::drawFire(uint8_t* wire) const {
    for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x)
            wire[arcadePanelWireIndex(x, y)] = heat_[y / 2][x / 2] / 2;
}

void LauncherScreen::draw(uint8_t* wire, const char* const* titles, int count, int selected,
                          bool demo, unsigned seconds, Status status) const {
    drawFire(wire);
    text(wire, 50, 8, "ARCADE", Ink, 2);
    text(wire, 48, 6, "ARCADE", Cream, 2);

    for (int i = 0; i < count; ++i) {
        const int top = 29 + (3 - count) * 9 + 19 * i;
        const bool current = i == selected;
        shade(wire, 8, top, 172, 17);
        rect(wire, 8, top, current ? 2 : 1, 17, current ? Amber : Copper);
        rect(wire, 10, top, 170, 1, current ? Amber : Copper);
        text(wire, 15, top + 5, titles[i], current ? Cream : Muted);

        for (int mode = 0; mode < 2; ++mode) {
            const int left = 84 + mode * 45;
            const bool active = current && (mode == int(demo));
            rect(wire, left, top + 2, 41, 13, active ? Highlight : Ink);
            rect(wire, left, top + 14, 41, 1, active ? Amber : Copper);
            text(wire, left + 5, top + 5, mode == 0 ? "PLAY" : "DEMO", active ? Ink : Muted);
        }
    }

    const bool effectsSelected = selected == count;
    shade(wire, 8, 88, 172, 17);
    rect(wire, 8, 88, effectsSelected ? 2 : 1, 17, effectsSelected ? Amber : Copper);
    rect(wire, 10, 88, 170, 1, effectsSelected ? Amber : Copper);
    text(wire, 16, 93, "EFFECTS", effectsSelected ? Cream : Muted);
    rect(wire, 129, 90, 41, 13, effectsSelected ? Highlight : Ink);
    text(wire, 134, 93, "OPEN", effectsSelected ? Ink : Muted);

    shade(wire, 8, 109, 176, 16);
    if (status == Status::Copying) {
        text(wire, 56, 114, "COPY TO SD", Highlight);
    } else if (status == Status::LaunchFailed) {
        text(wire, 44, 114, "LAUNCH FAILED", Highlight);
    } else {
        text(wire, 9, 114, "X START", Cream);
        if (status == Status::NoCard) {
            text(wire, 137, 114, "NO SD", Highlight);
        } else {
            char timer[16];
            std::snprintf(timer, sizeof(timer), "DEMO %02u", seconds);
            text(wire, 88, 114, "DOOM", Muted);
            text(wire, 129, 114, timer, Muted);
        }
    }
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
