// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef R_SMOOTH_IMP_H
#define R_SMOOTH_IMP_H

#include "doomtype.h"
#include "info.h"
#include "v_patch.h"

#define SMOOTH_IMP_VIEW_FRAMES 128
#define SMOOTH_IMP_ANGLES 16
#define SMOOTH_IMP_UNIQUE_VIEWS 9
#define SMOOTH_IMP_FRAME_COUNT (SMOOTH_IMP_UNIQUE_VIEWS * SMOOTH_IMP_VIEW_FRAMES)

static inline unsigned int R_SmoothImpRotation(uint32_t ray, uint32_t facing)
{
    return (uint32_t)(ray - facing + UINT32_C(0x88000000)) >> 28;
}

// Read the same sub-tic as positional interpolation. Never advance physics.
static inline int R_SmoothImpFrame(statenum_t state, int tics, unsigned int rotation, int32_t subtic)
{
    int frame, elapsed;
    if (rotation >= SMOOTH_IMP_ANGLES || tics <= 0) return -1;
    if (subtic < 0) subtic = 0;
    if (subtic > 65535) subtic = 65535;
    if (state >= S_TROO_RUN1 && state <= S_TROO_RUN8) {
        if (tics > 3) return -1;
        elapsed = ((state - S_TROO_RUN1) * 3 + 3 - tics) * 65536 + subtic;
        frame = elapsed * 64 / (24 * 65536);
    } else if (state >= S_TROO_ATK1 && state <= S_TROO_ATK3) {
        const int duration = state == S_TROO_ATK3 ? 6 : 8;
        if (tics > duration) return -1;
        elapsed = (duration - tics) * 65536 + subtic;
        // Raise the arm smoothly from the neutral pose, then preserve the
        // original fireball release at the start of ATK3.
        if (state == S_TROO_ATK1) frame = 64 + elapsed * 32 / (duration * 65536);
        else frame = (state == S_TROO_ATK2 ? 96 : 112) + elapsed * 16 / (duration * 65536);
    } else {
        return -1;
    }
    return (rotation <= 8 ? rotation : 16 - rotation) * SMOOTH_IMP_VIEW_FRAMES + frame;
}

const patch_t *R_SmoothImpPatch(int frame);
unsigned int R_SmoothImpPatchSize(int frame);
void R_DrawSmoothImpPreview(byte *destination, int width, int height,
                            int frame, int anchor_x, int anchor_y, doom_boolean flip);
extern unsigned int smooth_imp_draw_count;
#endif
