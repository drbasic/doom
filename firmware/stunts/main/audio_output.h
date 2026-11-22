#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool stuntsAudioReset(void);
void stuntsAudioRegister(uint8_t reg, uint8_t value, bool buffered);
void stuntsAudioSetGain(int32_t gainQ15);

#ifdef __cplusplus
}
#endif
