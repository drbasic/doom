#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
uint32_t matrixPakSize(void);
int matrixPakRead(uint32_t offset, void *data, size_t size);
void matrixPresent(int updateAll);
void matrixToggleColorCurve(void);
int matrixColorCurveNotice(void);
void matrixReadInput(void);
void matrixSetInput(uint32_t buttons, int lx, int ly, int rx, int ry);
const uint8_t *matrixFrameLine(int y);
void matrixStorePaletteRgb888(const uint8_t *rgb);
void matrixCopyPaletteRgb888(uint32_t colors[256]);
int matrixWorldView(void);
int matrixPhotoActive(void);
int matrixPhotoFrame(void);
int matrixPhotoToggle(void);
void matrixPhotoInput(int lx, int ly, int rx, int ry, int vertical);
int matrixPhotoCamera(float origin[3], float angles[3]);
void matrixPhotoBasis(float angles[3], float forward[3], float right[3], float up[3]);
void matrixPhotoProjection(float projection[4]);
const int16_t *matrixPhotoDepthLine(int y);
float matrixPhotoTrace(float from[3], float to[3]);
void matrixPhotoPreview(float origin[3], float angles[3]);
void matrixPhotoPresent(const uint16_t *image, const uint32_t *palette, uint8_t *scratch);
#ifdef __cplusplus
}
#endif
