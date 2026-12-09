#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

size_t arcadeC64StateSize(void);
void arcadeC64Init(void *state, const uint8_t *basic, const uint8_t *kernal, const uint8_t *characters);
bool arcadeC64LoadProgram(void *state, const uint8_t *program, size_t size);
void arcadeC64Step(void *state, uint32_t microseconds);
void arcadeC64Input(void *state, unsigned direction, unsigned buttons);
const uint8_t *arcadeC64Pixels(void *state, int *pitch);
uint32_t arcadeC64Color(unsigned index);

#ifdef __cplusplus
}
#endif
