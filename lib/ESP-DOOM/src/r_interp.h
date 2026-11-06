// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef R_INTERP_H
#define R_INTERP_H

#include "d_player.h"

void R_SetInterpolation(doom_boolean enabled);
doom_boolean R_InterpolationEnabled(void);
void R_CaptureInterpolationTic(void);
void R_BeginInterpolationFrame(void);
void R_InterpolatedObject(mobj_t *thing, fixed_t *x, fixed_t *y,
                          fixed_t *z, angle_t *angle);
void R_InterpolatedSpriteState(mobj_t *thing, state_t **state, int *tics, fixed_t *subtic);
void R_InterpolatedWeaponState(player_t *player, pspdef_t *sprite,
                               state_t **state, int *tics, fixed_t *subtic);
void R_InterpolatedView(player_t *player, fixed_t *x, fixed_t *y,
                        fixed_t *z, angle_t *angle);
void R_InterpolatedWeapon(player_t *player, pspdef_t *sprite,
                          fixed_t *x, fixed_t *y);

#endif
