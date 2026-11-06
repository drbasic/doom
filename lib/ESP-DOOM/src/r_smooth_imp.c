// SPDX-License-Identifier: GPL-2.0-or-later
#include "r_smooth_imp.h"
#include <stddef.h>
#include <string.h>
#include "i_swap.h"

#ifdef DOOM_IMP_SHOWCASE
#include "smooth_imp_frames.inc"
#endif

unsigned int smooth_imp_draw_count;
#ifdef DOOM_IMP_SHOWCASE
typedef char smooth_imp_frame_count_check[
    sizeof(smooth_imp_frames) / sizeof(smooth_imp_frames[0]) == SMOOTH_IMP_FRAME_COUNT ? 1 : -1];
#endif

const patch_t *R_SmoothImpPatch(int frame)
{
#ifdef DOOM_IMP_SHOWCASE
    if (frame < 0 || frame >= (int)(sizeof(smooth_imp_frames) / sizeof(smooth_imp_frames[0])))
        return NULL;
    return (const patch_t *)smooth_imp_frames[frame];
#else
    (void)frame;
    return NULL;
#endif
}

unsigned int R_SmoothImpPatchSize(int frame)
{
#ifdef DOOM_IMP_SHOWCASE
    return frame >= 0 && frame < SMOOTH_IMP_FRAME_COUNT ? smooth_imp_sizes[frame] : 0;
#else
    (void)frame;
    return 0;
#endif
}

void R_DrawSmoothImpPreview(byte *destination, int width, int height,
                            int frame, int anchor_x, int anchor_y, doom_boolean flip)
{
    const patch_t *patch = R_SmoothImpPatch(frame);
    if (!destination || !patch || width <= 0 || height <= 0) return;
    const int patch_width = SHORT(patch->width);
    const int offset = SHORT(patch->leftoffset);
    const int left = anchor_x - (flip ? patch_width - 1 - offset : offset);
    const int top = anchor_y - SHORT(patch->topoffset);
    const byte *data = (const byte *)patch;
    for (int x = 0; x < patch_width; ++x)
    {
        const int dx = left + (flip ? patch_width - 1 - x : x);
        if (dx < 0 || dx >= width) continue;
        int32_t offset;
        // patch_t's historic eight-element field is a variable-length array.
        memcpy(&offset, data + 8 + x * 4, sizeof(offset));
        const byte *column = data + LONG(offset);
        while (column[0] != 255)
        {
            for (int y = 0; y < column[1]; ++y)
            {
                const int dy = top + column[0] + y;
                if (dy >= 0 && dy < height)
                    destination[dy * width + dx] = column[3 + y];
            }
            column += column[1] + 4;
        }
    }
    if (frame % 16) ++smooth_imp_draw_count;
}
