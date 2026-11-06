#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "r_defs.h"

int main(void) {
    visplane_t plane;
    memset(&plane, 0, sizeof(plane));
    memset(plane.top, 0xff, sizeof(plane.top));
    for (int x = 0; x < SCREENWIDTH; ++x)
        assert(plane.top[x] == VISPLANE_UNUSED);
    plane.top[0] = SCREENHEIGHT - 1;
    plane.bottom[0] = SCREENHEIGHT - 1;
    assert(plane.top[0] != VISPLANE_UNUSED);
    assert(plane.top[0] == SCREENHEIGHT - 1);
    assert(plane.bottom[0] == SCREENHEIGHT - 1);
    assert(offsetof(visplane_t, top) == offsetof(visplane_t, pad1) + sizeof(plane_height_t));
    assert(offsetof(visplane_t, pad2) == offsetof(visplane_t, top) + sizeof(plane.top));
    assert(offsetof(visplane_t, bottom) == offsetof(visplane_t, pad3) + sizeof(plane_height_t));
    assert(offsetof(visplane_t, pad4) == offsetof(visplane_t, bottom) + sizeof(plane.bottom));
    printf("Visplane height %d: final row distinct from sentinel; padding verified\n", SCREENHEIGHT);
    return 0;
}
