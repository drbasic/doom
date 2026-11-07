#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void DG_PaletteLoad(const void *playpal);
// Initialize immutable RGB tables once, before starting the output task.
int DG_PaletteInit(const void *playpal, unsigned count);
unsigned DG_PaletteIndex(void);
const uint32_t *DG_PaletteRGB(unsigned index);
uint16_t DG_PaletteColor565(uint8_t index);
uint32_t DG_PaletteColor888(uint8_t index);

#ifdef __cplusplus
}
#endif
