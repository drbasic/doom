// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef R_INTERP_MATH_H
#define R_INTERP_MATH_H

#include <stdint.h>

// Fractions use Doom's 16.16 fixed-point scale. Widen before subtraction
// so positions spanning the signed 32-bit boundary cannot overflow.
static inline int32_t R_LerpPosition(int32_t from, int32_t to, int32_t fraction)
{
    return (int32_t)(from + ((int64_t)to - from) * fraction / 65536);
}

static inline uint32_t R_LerpAngle(uint32_t from, uint32_t to, int32_t fraction)
{
    // BAM angles wrap at 2^32; follow the shortest signed arc across zero.
    int64_t delta = (uint32_t)(to - from);
    if (delta > INT32_MAX) delta -= INT64_C(4294967296);
    return from + (uint32_t)(delta * fraction / 65536);
}

#endif
