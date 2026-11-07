#include "palette_esp32.h"
#include "Palette.h"
#include <stdlib.h>
#include <string.h>
#ifdef ARDUINO
#include <esp_heap_caps.h>
#endif

static Palette palette;
static uint32_t palette888[256];
static uint32_t *immutableRGB;
static const uint8_t *paletteSource;
static unsigned paletteCount, paletteIndex;

extern "C"
{

int DG_PaletteInit(const void *playpal, unsigned count)
{
    if (!playpal || !count || count > 32) return 0;
#ifdef ARDUINO
    auto *tables = static_cast<uint32_t*>(heap_caps_malloc(count * 256 * sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
    auto *tables = static_cast<uint32_t*>(malloc(count * 256 * sizeof(uint32_t)));
#endif
    if (!tables) return 0;
    const uint8_t *rgb = static_cast<const uint8_t*>(playpal);
    for (unsigned i = 0; i < count * 256; ++i)
        tables[i] = uint32_t(rgb[i*3]) << 16 | uint32_t(rgb[i*3+1]) << 8 | rgb[i*3+2];
    free(immutableRGB);
    immutableRGB = tables; paletteSource = rgb; paletteCount = count; paletteIndex = 0;
    palette.load(rgb);
    return 1;
}

unsigned DG_PaletteIndex(void) { return paletteIndex; }
const uint32_t *DG_PaletteRGB(unsigned index)
{
    if (!immutableRGB) return index == 0 ? palette888 : nullptr;
    return index < paletteCount ? immutableRGB + index * 256 : nullptr;
}

void DG_PaletteLoad(const void *playpal)
{
    const uint8_t* rgb = (const uint8_t*)playpal;
    if (immutableRGB) {
        // Only the producer selects a table. The output task reads immutable
        // tables by the index captured with its frame, never this live index.
        for (unsigned i = 0; i < paletteCount; ++i) {
            if (rgb == paletteSource + i * 768 || !memcmp(rgb, paletteSource + i * 768, 768)) {
                paletteIndex = i; palette.load(rgb); return;
            }
        }
        return; // The initialized PLAYPAL set is immutable for this run.
    }
    palette.load(rgb);
    for (int i = 0; i < 256; ++i)
        palette888[i] = (uint32_t(rgb[i * 3]) << 16)
            | (uint32_t(rgb[i * 3 + 1]) << 8) | rgb[i * 3 + 2];
}

uint16_t DG_PaletteColor565(uint8_t index)
{
    return palette.color565(index);
}

uint32_t DG_PaletteColor888(uint8_t index) { return DG_PaletteRGB(paletteIndex)[index]; }

}
