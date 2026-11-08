#include <cassert>
#include <cstdio>
#include "hub75_supersample.h"

int main()
{
    uint16_t gamma[256];
    for (unsigned i = 0; i < 256; ++i) gamma[i] = i * i * 257 / 255;
    assert(hub75OverlayPixel(0x123456, 0, gamma) == 0x123456);
    assert(hub75OverlayPixel(0xffffff, 0x01000000, gamma) == 0);
    assert(hub75OverlayPixel(0, 0x01ff8000, gamma) == (0xff0000u | uint32_t(gamma[128] >> 8) << 8));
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
    uint32_t random = 1;
    for (int n = 0; n < 65536; ++n) {
        random = random * 1664525u + 1013904223u;
        const uint32_t rgb = random & 0xffffff;
        uint32_t low, high;
        hub75PackPwm(rgb, low, high);
        for (int bit = 0; bit < 8; ++bit) {
            const unsigned expected = ((rgb >> (16 + bit)) & 1)
                | (((rgb >> (8 + bit)) & 1) << 1) | (((rgb >> bit) & 1) << 2);
            const uint32_t packed = bit < 4 ? low : high;
            assert(((packed >> ((bit & 3) * 8)) & 7) == expected);
        }
    }
    std::puts("Linear-light supersampling math passed");
}
