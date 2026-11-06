#include "palette_esp32.h"
#include "Palette.h"

static Palette palette;
static uint32_t palette888[256];

extern "C"
{

void DG_PaletteLoad(const void *playpal)
{
    palette.load((const uint8_t *)playpal);
    const uint8_t* rgb = (const uint8_t*)playpal;
    for (int i = 0; i < 256; ++i)
        palette888[i] = (uint32_t(rgb[i * 3]) << 16)
            | (uint32_t(rgb[i * 3 + 1]) << 8) | rgb[i * 3 + 2];
}

uint16_t DG_PaletteColor565(uint8_t index)
{
    return palette.color565(index);
}

uint32_t DG_PaletteColor888(uint8_t index) { return palette888[index]; }

}
