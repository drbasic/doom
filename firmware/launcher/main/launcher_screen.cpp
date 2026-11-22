#include "launcher_screen.h"

#include <algorithm>
#include <cstdio>
#include "portrait_panel_layout.h"

extern "C" const uint8_t font8x8_basic[128][8];

namespace {

enum : uint8_t { Ink = 192, Copper, Muted, Cream, Amber, Highlight };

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

void LauncherScreen::draw(uint8_t* wire, const char* const* titles, int count, int selected,
                          bool demo, unsigned seconds, Status status) const {
    for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x)
            wire[arcadePanelWireIndex(x, y)] = heat_[y / 2][x / 2] / 2;

    text(wire, 50, 10, "ARCADE", Ink, 2);
    text(wire, 48, 8, "ARCADE", Cream, 2);

    for (int i = 0; i < count; ++i) {
        const int top = 32 + (3 - count) * 12 + 24 * i;
        const bool current = i == selected;
        shade(wire, 8, top, 172, 21);
        rect(wire, 8, top, current ? 2 : 1, 21, current ? Amber : Copper);
        rect(wire, 10, top, 170, 1, current ? Amber : Copper);
        text(wire, 15, top + 7, titles[i], current ? Cream : Muted);

        for (int mode = 0; mode < 2; ++mode) {
            const int left = 84 + mode * 45;
            const bool active = current && (mode == int(demo));
            rect(wire, left, top + 3, 41, 15, active ? Highlight : Ink);
            rect(wire, left, top + 17, 41, 1, active ? Amber : Copper);
            text(wire, left + 5, top + 7, mode == 0 ? "PLAY" : "DEMO", active ? Ink : Muted);
        }
    }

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
