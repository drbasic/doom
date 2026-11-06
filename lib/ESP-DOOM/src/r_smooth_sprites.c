// SPDX-License-Identifier: GPL-2.0-or-later
#include "r_smooth_sprites.h"
#include <stddef.h>

typedef struct {
    uint32_t key;
    uint16_t duration, elapsed;
    uint8_t directional, scale;
} smooth_recipe_t;
#include "smooth_sprite_recipes.inc"

sp_pack_t smooth_sprite_pack;
uint32_t R_SmoothSpriteIndexCRC(void) { return SMOOTH_PACK_INDEX_CRC; }
unsigned R_SmoothSpriteScale(statenum_t state) {
    return (unsigned)state < NUMSTATES && smooth_recipes[state].scale ? smooth_recipes[state].scale : 1;
}

const patch_t *R_SmoothSpritePatch(statenum_t state, int tics, unsigned rotation,
                                  int32_t subtic, doom_boolean *flip) {
    if ((unsigned)state >= NUMSTATES || rotation >= 16 || !flip) return NULL;
    const smooth_recipe_t *r = smooth_recipes + state;
    if (!r->scale || !r->duration) return NULL;
    if (subtic < 0) subtic = 0;
    if (subtic > 65535) subtic = 65535;
    uint32_t elapsed = 0;
    if (tics > 0 && states[state].tics > 0) {
        if (tics > states[state].tics) return NULL;
        elapsed = (uint32_t)(r->elapsed + states[state].tics - tics) * 65536u + (unsigned)subtic;
    }
    unsigned step = elapsed * 16u / ((uint32_t)r->duration * 65536u);
    if (step > 15) step = 15;
    unsigned view = r->directional ? (rotation <= 8 ? rotation : 16 - rotation) : 0;
    const patch_t *patch = (const patch_t *)SP_Get(&smooth_sprite_pack, r->key | view, step);
    if (patch) *flip = r->directional && rotation > 8;
    return patch;
}
