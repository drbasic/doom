#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
uint32_t matrixPakSize(void);
int matrixPakRead(uint32_t offset, void *data, size_t size);
void matrixPresent(int updateAll);
void matrixReadInput(void);
void matrixSetInput(uint32_t buttons, int lx, int ly, int rx, int ry);
const uint8_t *matrixFrameLine(int y);
const volatile uint16_t *matrixFramePalette(void);
int matrixWorldView(void);
#ifdef __cplusplus
}
#endif
