// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef R_SMOOTH_SPRITES_H
#define R_SMOOTH_SPRITES_H
#include "doomtype.h"
#include "info.h"
#include "v_patch.h"
#include "sprite_pack.h"

#ifdef __cplusplus
extern "C" {
#endif
extern sp_pack_t smooth_sprite_pack;
uint32_t R_SmoothSpriteIndexCRC(void);
unsigned R_SmoothSpriteScale(statenum_t state);
const patch_t *R_SmoothSpritePatch(statenum_t state, int tics, unsigned rotation,
                                  int32_t subtic, doom_boolean *flip);
#ifdef __cplusplus
}
#endif
#endif
