#include "workload.h"
#include "raster.h"

void renfsProbeTexture(uint8_t *texture) {
    for (int y = 0; y < ProbeTextureSide; ++y) {
        for (int x = 0; x < ProbeTextureSide; ++x) {
            const int stripe = x < 3 || x > 60 || ((x == 31 || x == 32) && y < 42);
            texture[y * ProbeTextureSide + x] = stripe ? 238 :
                120 + ((x * 31 + y * 19 + (x ^ y) * 7) & 31);
        }
    }
}

void renfsProbeRender(uint8_t *frame, const uint8_t *texture, unsigned tick) {
    const raster_tex tex = {texture, texture, texture + ProbeTextureSide * ProbeTextureSide,
                            ProbeTextureSide, ProbeTextureSide, ProbeTextureSide, 0};
    raster_window(frame, ProbeWidth, 0, 0, ProbeWidth, ProbeHeight);
    for (int y = 0; y < 70; ++y)
        raster_fill(0, y, ProbeWidth, 1, 20 + y / 2);
    raster_fill(0, 70, ProbeWidth, ProbeHeight - 70, 74);
    const int bend = (int)(tick % 80);
    for (int row = 0; row < 16; ++row) {
        const int top = 67 + row * row / 2;
        const int bottom = 67 + (row + 1) * (row + 1) / 2;
        const int nearHalf = 6 + (row + 1) * (row + 1) * 3 / 5;
        const int farHalf = 6 + row * row * 3 / 5;
        const int center = 160 + (bend - 40) * (16 - row) / 16;
        const int xy[8] = {center - farHalf, top, center + farHalf, top,
                           center + nearHalf, bottom, center - nearHalf, bottom};
        raster_quad_whole(&tex, xy);
    }
}
