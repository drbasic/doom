#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "r_smooth_imp.h"


static unsigned read32(const unsigned char *p) {
    return p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

int main(void) {
    const statenum_t walk[] = {S_TROO_RUN1, S_TROO_RUN2, S_TROO_RUN3, S_TROO_RUN4,
                               S_TROO_RUN5, S_TROO_RUN6, S_TROO_RUN7, S_TROO_RUN8};
    for (unsigned angle = 0; angle < 16; ++angle) {
        const int base = (angle <= 8 ? angle : 16 - angle) * SMOOTH_IMP_VIEW_FRAMES;
        for (int i = 0; i < 8; ++i) {
            assert(R_SmoothImpFrame(walk[i], 3, angle, 0) == base + i * 8);
            int previous = -1;
            for (int elapsed = 0; elapsed < 3 * 65536; elapsed += 2048) {
                const int frame = R_SmoothImpFrame(walk[i], 3 - elapsed / 65536, angle, elapsed % 65536);
                assert(frame >= previous && frame >= base && frame < base + 64);
                previous = frame;
            }
        }
        assert(R_SmoothImpFrame(S_TROO_RUN8, 1, angle, 65535) == base + 63);
        assert(R_SmoothImpFrame(S_TROO_ATK1, 8, angle, 0) == base + 64);
        assert(R_SmoothImpFrame(S_TROO_ATK1, 1, angle, 65535) == base + 95);
        assert(R_SmoothImpFrame(S_TROO_ATK2, 8, angle, 0) == base + 96);
        assert(R_SmoothImpFrame(S_TROO_ATK2, 1, angle, 65535) == base + 111);
        assert(R_SmoothImpFrame(S_TROO_ATK3, 6, angle, 0) == base + 112);
        assert(R_SmoothImpFrame(S_TROO_ATK3, 1, angle, 65535) == base + 127);
        assert(R_SmoothImpFrame(S_TROO_RUN1, 3, angle, 65536) == base + 2);
        for (int state = 0; state < NUMSTATES; ++state) {
            assert(R_SmoothImpFrame((statenum_t)state, 0, angle, 0) == -1);
            if (!((state >= S_TROO_RUN1 && state <= S_TROO_RUN8) ||
                  (state >= S_TROO_ATK1 && state <= S_TROO_ATK3)))
                assert(R_SmoothImpFrame((statenum_t)state, 1, angle, 32768) == -1);
        }
    }
    for (unsigned rotation = 0; rotation < 16; ++rotation) {
        const uint32_t center = UINT32_C(0x80000000) + rotation * UINT32_C(0x10000000);
        assert(R_SmoothImpRotation(center, 0) == rotation);
        assert(R_SmoothImpRotation(center + UINT32_C(0x07ffffff), 0) == rotation);
        assert(R_SmoothImpRotation(center - UINT32_C(0x08000000), 0) == rotation);
        assert(R_SmoothImpRotation(center + UINT32_C(0x08000000), 0) == (rotation + 1) % 16);
    }
    assert(R_SmoothImpFrame(S_TROO_RUN1, 3, 16, 0) == -1);
    assert(R_SmoothImpFrame(S_TROO_RUN1, 4, 0, 0) == -1);
    assert(R_SmoothImpFrame(S_TROO_ATK3, 7, 0, 0) == -1);
    // Sample two complete walking cycles at the actual 60 Hz presentation
    // rate while simulation advances at 35 Hz. State boundaries must not
    // introduce jumps, stalls, or backwards animation.
    int previous = -1;
    for (int sample = 0; sample < 90; ++sample) {
        const uint64_t time = (uint64_t)sample * 35 * 65536 / 60;
        const int tick = (int)(time / 65536) % 24;
        const int frame = R_SmoothImpFrame(walk[tick / 3], 3 - tick % 3, 0, time % 65536);
        if (previous >= 0) {
            const int advance = (frame - previous + 64) % 64;
            assert(advance >= 1 && advance <= 2);
        }
        previous = frame;
    }
    for (int frame = 0; frame < SMOOTH_IMP_FRAME_COUNT; ++frame) {
        const unsigned char *p = (const unsigned char *)R_SmoothImpPatch(frame);
        const size_t size = R_SmoothImpPatchSize(frame);
        const int width = p[0] | p[1] << 8, height = p[2] | p[3] << 8;
        assert(width > 0 && width <= 80 && height > 0 && height <= 80);
        unsigned opaque = 0;
        for (int x = 0; x < width; ++x) {
            unsigned offset = read32(p + 8 + x * 4);
            assert(offset >= 8u + width * 4u && offset < size);
            int last = -1;
            while (p[offset] != 255) {
                assert(offset + 4 <= size);
                const int top = p[offset], count = p[offset + 1];
                assert(top > last && count > 0 && top + count <= height);
                assert(offset + count + 4 < size);
                last = top + count - 1;
                opaque += count;
                offset += count + 4;
            }
        }
        assert(opaque > 300);
    }
    assert(R_SmoothImpPatch(-1) == NULL && R_SmoothImpPatch(SMOOTH_IMP_FRAME_COUNT) == NULL);
    unsigned char guarded[32 + 128 * 64 + 32];
    memset(guarded, 0xa5, sizeof(guarded));
    for (int frame = 0; frame < SMOOTH_IMP_FRAME_COUNT; ++frame) {
        R_DrawSmoothImpPreview(guarded + 32, 128, 64, frame, 32, 56, false);
        R_DrawSmoothImpPreview(guarded + 32, 128, 64, frame, -8, 8, true);
        R_DrawSmoothImpPreview(guarded + 32, 128, 64, frame, 136, 88, true);
    }
    for (int i = 0; i < 32; ++i)
        assert(guarded[i] == 0xa5 && guarded[32 + 128 * 64 + i] == 0xa5);
    puts("Interpolated imp: continuous phases, sixteen views and all 1152 patch streams verified");
    return 0;
}
