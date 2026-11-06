// SPDX-License-Identifier: GPL-2.0-or-later
#include "v_native.h"
#include "i_swap.h"
#include <string.h>

static int CeilDivide(int value, int divisor)
{
    return value >= 0 ? (value + divisor - 1) / divisor : value / divisor;
}

void V_DrawNativePatch(byte *destination, int width, int height,
                        int x, int y, const patch_t *patch, doom_boolean flipped)
{
    int dx, first, end;
    const int patch_width = SHORT(patch->width);
    if (!destination || width <= 0 || height <= 0 || patch_width <= 0) return;
    x -= SHORT(patch->leftoffset);
    y -= SHORT(patch->topoffset);
    first = CeilDivide(x * width, 320);
    end = CeilDivide((x + patch_width) * width, 320);
    if (first < 0) first = 0;
    if (end > width) end = width;
    for (dx = first; dx < end; ++dx)
    {
        int sx = dx * 320 / width - x;
        int32_t offset;
        const byte *column;
        if (sx < 0 || sx >= patch_width) continue;
        if (flipped) sx = patch_width - sx - 1;
        // The on-disk offset array has patch_width elements, beyond patch_t's
        // historical eight-element declaration. Access its serialized bytes.
        memcpy(&offset, (const byte *)patch + 8 + sx * 4, sizeof(offset));
        column = (const byte *)patch + LONG(offset);
        while (column[0] != 0xff)
        {
            const int top = y + column[0];
            const int count = column[1];
            int dy = CeilDivide(top * height, 200);
            int bottom = CeilDivide((top + count) * height, 200);
            if (dy < 0) dy = 0;
            if (bottom > height) bottom = height;
            for (; dy < bottom; ++dy)
            {
                const int sy = dy * 200 / height - top;
                if (sy >= 0 && sy < count)
                    destination[dy * width + dx] = column[3 + sy];
            }
            column += count + 4;
        }
    }
}
