#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "r_interp_math.h"

int main(void)
{
    // Positions: endpoints, negative coordinates, and wide differences.
    assert(R_LerpPosition(-65536, 65536, 0) == -65536);
    assert(R_LerpPosition(-65536, 65536, 65536) == 65536);
    assert(R_LerpPosition(-65536, 65536, 32768) == 0);
    assert(R_LerpPosition(INT32_MIN, INT32_MAX, 32768) == -1);
    assert(R_LerpPosition(INT32_MAX, INT32_MIN, 65536) == INT32_MIN);
    assert(R_LerpPosition(-10 * 65536, -6 * 65536, 16384) == -9 * 65536);

    // Facing must wrap through north, rather than rotating almost 360 degrees.
    assert(R_LerpAngle(0xffff0000u, 0x00010000u, 32768) == 0);
    assert(R_LerpAngle(0x00010000u, 0xffff0000u, 32768) == 0);
    assert(R_LerpAngle(0x10000000u, 0x20000000u, 0) == 0x10000000u);
    assert(R_LerpAngle(0x10000000u, 0x20000000u, 65536) == 0x20000000u);
    assert(R_LerpAngle(0xc0000000u, 0, 32768) == 0xe0000000u);
    puts("Interpolation math passed");
    return 0;
}
