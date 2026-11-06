// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef V_NATIVE_H
#define V_NATIVE_H
#include "doomtype.h"
#include "v_patch.h"

// Draw logical 320x200 artwork directly into a bounded native framebuffer.
void V_DrawNativePatch(byte *destination, int width, int height,
                        int x, int y, const patch_t *patch, doom_boolean flipped);
#endif
