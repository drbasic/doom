#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { ProbeWidth = 320, ProbeHeight = 200, ProbeTextureSide = 64 };
int renfsProbeLoadDisc(void);
void renfsProbeTexture(uint8_t *texture);
void renfsProbeRender(uint8_t *frame, const uint8_t *texture, unsigned tick);
#ifdef __cplusplus
}
#endif
