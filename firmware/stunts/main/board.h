#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    StuntsUp = 1 << 0,
    StuntsDown = 1 << 1,
    StuntsLeft = 1 << 2,
    StuntsRight = 1 << 3,
    StuntsEnter = 1 << 4,
    StuntsBack = 1 << 5,
    StuntsGearUp = 1 << 6,
    StuntsGearDown = 1 << 7,
    StuntsCamera = 1 << 8,
    StuntsSpace = 1 << 9,
};

extern const char *stunts_data_directory;
uint64_t stuntsClockUs(void);
void stuntsYield(void);
bool stuntsRaceActive(void);
uint16_t stuntsReadButtons(void);
void stuntsPresent(const uint8_t *pixels, const uint8_t *palette);
void stuntsExit(int status);
int stuntsRun(int argc, char **argv);

#ifdef __cplusplus
}
#endif
