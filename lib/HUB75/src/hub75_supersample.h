// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Four 16-bit linear-light samples fit in independent 20-bit lanes.
static inline uint64_t hub75PackLinear(uint16_t red, uint16_t green, uint16_t blue)
{
    return uint64_t(red) | (uint64_t(green) << 20) | (uint64_t(blue) << 40);
}

static inline uint32_t hub75AverageLinear(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    const uint64_t sum = a + b + c + d + (UINT64_C(2) | (UINT64_C(2) << 20) | (UINT64_C(2) << 40));
    return (uint32_t((sum >> 10) & 255) << 16)
        | (uint32_t((sum >> 30) & 255) << 8) | uint32_t((sum >> 50) & 255);
}
