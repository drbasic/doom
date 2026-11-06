// SPDX-License-Identifier: GPL-2.0-or-later
// Rendering-only interpolation: never write interpolated values into physics.
#include "r_interp.h"
#include "r_interp_math.h"
#include "d_loop.h"
#include "doomstat.h"
#include "i_timer.h"
#include "p_local.h"

static doom_boolean enabled;
static fixed_t fraction = FRACUNIT;
static mobj_t *old_player_mo[MAXPLAYERS];
static fixed_t old_viewz[MAXPLAYERS];
static pspdef_t old_weapon[MAXPLAYERS][NUMPSPRITES];
static weapontype_t old_readyweapon[MAXPLAYERS];

void R_SetInterpolation(doom_boolean value)
{
    enabled = value;
}

doom_boolean R_InterpolationEnabled(void)
{
    // Keep multiplayer synchronization and timedemo behavior unchanged.
    return enabled && !netgame && !singletics;
}

void R_CaptureInterpolationTic(void)
{
    thinker_t *thinker;
    int i, j;
    if (!R_InterpolationEnabled() || gamestate != GS_LEVEL) return;

    for (thinker = thinkercap.next; thinker != &thinkercap; thinker = thinker->next)
    {
        if (thinker->function.acp1 == (actionf_p1)P_MobjThinker)
        {
            mobj_t *thing = (mobj_t *)thinker;
            thing->interp_x = thing->x;
            thing->interp_y = thing->y;
            thing->interp_z = thing->z;
            thing->interp_angle = thing->angle;
            thing->interp_tic = gametic;
            thing->interp_state = thing->state;
            thing->interp_state_tics = thing->tics;
        }
    }
    for (i = 0; i < MAXPLAYERS; ++i)
    {
        old_player_mo[i] = playeringame[i] ? players[i].mo : NULL;
        if (!old_player_mo[i]) continue;
        old_viewz[i] = players[i].viewz;
        old_readyweapon[i] = players[i].readyweapon;
        for (j = 0; j < NUMPSPRITES; ++j)
            old_weapon[i][j] = players[i].psprites[j];
    }
}

void R_BeginInterpolationFrame(void)
{
    if (R_InterpolationEnabled() && gamestate == GS_LEVEL && !paused)
    {
        // Use the same clock origin as I_GetTime, which schedules game tics.
        // Rendering stays one tic behind the simulation, without extrapolation.
        uint64_t phase = (uint64_t)(uint32_t)I_GetTimeMS() * TICRATE % 1000;
        fraction = (fixed_t)(phase * FRACUNIT / 1000);
    }
    else fraction = FRACUNIT;
}

static doom_boolean CanInterpolate(mobj_t *thing)
{
    int64_t dx = (int64_t)thing->x - thing->interp_x;
    int64_t dy = (int64_t)thing->y - thing->interp_y;
    int64_t dz = (int64_t)thing->z - thing->interp_z;
    return R_InterpolationEnabled() && !paused
        && thing->interp_tic == gametic - 1
        && dx < 128 * FRACUNIT && dx > -128 * FRACUNIT
        && dy < 128 * FRACUNIT && dy > -128 * FRACUNIT
        && dz < 128 * FRACUNIT && dz > -128 * FRACUNIT;
}

void R_InterpolatedObject(mobj_t *thing, fixed_t *x, fixed_t *y,
                          fixed_t *z, angle_t *angle)
{
    *x = thing->x; *y = thing->y; *z = thing->z; *angle = thing->angle;
    if (!CanInterpolate(thing)) return;
    *x = R_LerpPosition(thing->interp_x, thing->x, fraction);
    *y = R_LerpPosition(thing->interp_y, thing->y, fraction);
    *z = R_LerpPosition(thing->interp_z, thing->z, fraction);
    *angle = R_LerpAngle(thing->interp_angle, thing->angle, fraction);
}

void R_InterpolatedView(player_t *player, fixed_t *x, fixed_t *y,
                        fixed_t *z, angle_t *angle)
{
    int index = player - players;
    fixed_t object_z;
    R_InterpolatedObject(player->mo, x, y, &object_z, angle);
    *z = player->viewz;
    if (old_player_mo[index] == player->mo && CanInterpolate(player->mo))
        *z = R_LerpPosition(old_viewz[index], player->viewz, fraction);
}

void R_InterpolatedSpriteState(mobj_t *thing, state_t **state, int *tics, fixed_t *subtic)
{
    *state = thing->state;
    *tics = thing->tics;
    *subtic = 0;
    if (CanInterpolate(thing) && thing->interp_state)
    {
        *state = thing->interp_state;
        *tics = thing->interp_state_tics;
        *subtic = fraction;
    }
}

void R_InterpolatedWeapon(player_t *player, pspdef_t *sprite,
                          fixed_t *x, fixed_t *y)
{
    int index = player - players;
    int slot = sprite - player->psprites;
    *x = sprite->sx; *y = sprite->sy;
    if (old_player_mo[index] != player->mo || !CanInterpolate(player->mo)
        || old_readyweapon[index] != player->readyweapon
        || !old_weapon[index][slot].state) return;
    *x = R_LerpPosition(old_weapon[index][slot].sx, sprite->sx, fraction);
    *y = R_LerpPosition(old_weapon[index][slot].sy, sprite->sy, fraction);
}

void R_InterpolatedWeaponState(player_t *player, pspdef_t *sprite,
                               state_t **state, int *tics, fixed_t *subtic)
{
    const int index = player - players;
    const int slot = sprite - player->psprites;
    *state = sprite->state; *tics = sprite->tics; *subtic = 0;
    if (old_player_mo[index] == player->mo && CanInterpolate(player->mo)
        && old_readyweapon[index] == player->readyweapon && old_weapon[index][slot].state)
    {
        *state = old_weapon[index][slot].state;
        *tics = old_weapon[index][slot].tics;
        *subtic = fraction;
    }
}
