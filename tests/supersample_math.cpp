#include <cassert>
#include <cstdio>
#include "hub75_supersample.h"

int main()
{
    const uint64_t black = hub75PackLinear(0, 0, 0);
    const uint64_t white = hub75PackLinear(65535, 65535, 65535);
    const uint32_t expected[] = {0, 0x404040, 0x808080, 0xbfbfbf, 0xffffff};
    for (int whites = 0; whites <= 4; ++whites) {
        uint64_t samples[4] = {black, black, black, black};
        for (int i = 0; i < whites; ++i) samples[i] = white;
        assert(hub75AverageLinear(samples[0], samples[1], samples[2], samples[3]) == expected[whites]);
    }
    const uint64_t red = hub75PackLinear(65535, 0, 0);
    const uint64_t green = hub75PackLinear(0, 65535, 0);
    const uint64_t blue = hub75PackLinear(0, 0, 65535);
    assert(hub75AverageLinear(red, red, red, red) == 0xff0000);
    assert(hub75AverageLinear(red, green, blue, white) == 0x808080);
    assert(hub75AverageLinear(white, blue, red, green) == 0x808080);
    std::puts("Linear-light supersampling math passed");
}
