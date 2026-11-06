#pragma once

#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>

namespace ImpShowcase {
inline uint32_t read32(const uint8_t* p) {
    return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

inline bool begin() {
    File wad = LittleFS.open(LittleFS.exists("/doom.wad") ? "/doom.wad" : "/doom1.wad");
    uint8_t header[12], entry[16], palette[768];
    if (!wad || wad.read(header, sizeof(header)) != sizeof(header) || memcmp(header, "IWAD", 4)) return false;
    const uint32_t count = read32(header + 4), directory = read32(header + 8);
    if (uint64_t(directory) + uint64_t(count) * 16 > wad.size() || !wad.seek(directory)) return false;
    bool found = false;
    for (uint32_t i = 0; i < count; ++i) {
        if (wad.read(entry, sizeof(entry)) != sizeof(entry)) return false;
        if (memcmp(entry + 8, "PLAYPAL\0", 8)) continue;
        const uint32_t offset = read32(entry), size = read32(entry + 4);
        if (size < sizeof(palette) || uint64_t(offset) + sizeof(palette) > wad.size() || !wad.seek(offset)) return false;
        if (wad.read(palette, sizeof(palette)) != sizeof(palette)) return false;
        DG_PaletteLoad(palette);
        found = true;
        break;
    }
    if (!found) return false;
    DG_ScreenBuffer = static_cast<pixel_t*>(heap_caps_calloc(128 * 64, sizeof(pixel_t),
                                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    return DG_ScreenBuffer != nullptr;
}

inline void drawFrame() {
    // Both animations keep the original 24-tic walking cycle. Only pose
    // density differs: four keyframes on the left, 64 phases on the right.
    static const uint64_t started = esp_timer_get_time();
    const uint64_t elapsed = esp_timer_get_time() - started;
    const unsigned view = (elapsed / 4000000) % SMOOTH_IMP_ANGLES;
    const bool attack = (elapsed % 4000000) >= 2000000;
    const unsigned originalView = ((view + 1) / 2 * 2) % SMOOTH_IMP_ANGLES;
    const int originalBase = (originalView <= 8 ? originalView : 16 - originalView) * SMOOTH_IMP_VIEW_FRAMES;
    int interpolated, original;
    if (!attack) {
        const uint64_t phase = (elapsed * 35) % 24000000;
        const int step = phase * 64 / 24000000;
        interpolated = (view <= 8 ? view : 16 - view) * SMOOTH_IMP_VIEW_FRAMES + step;
        original = originalBase + (step / 16) * 16;
    } else {
        const uint64_t phase = (elapsed * 35) % 22000000;
        const int tick = phase / 1000000;
        const statenum_t state = tick < 8 ? S_TROO_ATK1 : tick < 16 ? S_TROO_ATK2 : S_TROO_ATK3;
        const int tics = tick < 8 ? 8 - tick : tick < 16 ? 16 - tick : 22 - tick;
        interpolated = R_SmoothImpFrame(state, tics, view, (phase % 1000000) * 65536 / 1000000);
        original = originalBase + (tick < 8 ? 80 : tick < 16 ? 96 : 112);
    }
    static unsigned previousStage = 32;
    const unsigned stage = view * 2 + unsigned(attack);
    if (stage != previousStage) {
        Serial.printf("Imp showcase: view %u/16, angle=%.1f, mode=%s\n",
                      view + 1, view * 22.5, attack ? "attack" : "walk");
        previousStage = stage;
    }
    memset(DG_ScreenBuffer, 0, 128 * 64);
    R_DrawSmoothImpPreview(DG_ScreenBuffer, 128, 64, original, 32, 56, originalView > 8);
    R_DrawSmoothImpPreview(DG_ScreenBuffer, 128, 64, interpolated, 96, 56, view > 8);
    DG_DrawFrame();
}
}  // namespace ImpShowcase
