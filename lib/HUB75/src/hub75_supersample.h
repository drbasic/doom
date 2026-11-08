// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Bit 24 marks an opaque overlay pixel. RGB888 is gamma converted exactly
// like drawPixelRGB888, before the combined frame is packed into DMA planes.
static inline uint32_t hub75OverlayPixel(uint32_t base, uint32_t overlay, const uint16_t* gamma)
{
    if (!(overlay & 0x01000000u)) return base;
    return (uint32_t(gamma[(overlay >> 16) & 255] >> 8) << 16)
        | (uint32_t(gamma[(overlay >> 8) & 255] >> 8) << 8) | (gamma[overlay & 255] >> 8);
}

// Spread four PWM bits into four byte-sized RGB plane lanes using only
// native 32-bit operations on the ESP32-S3.
static inline void hub75PackPwm(uint32_t rgb, uint32_t& low, uint32_t& high)
{
    static constexpr uint32_t spread[16] = {
        0x00000000, 0x00000001, 0x00000100, 0x00000101,
        0x00010000, 0x00010001, 0x00010100, 0x00010101,
        0x01000000, 0x01000001, 0x01000100, 0x01000101,
        0x01010000, 0x01010001, 0x01010100, 0x01010101,
    };
    low = spread[(rgb >> 16) & 15] | (spread[(rgb >> 8) & 15] << 1) | (spread[rgb & 15] << 2);
    high = spread[(rgb >> 20) & 15] | (spread[(rgb >> 12) & 15] << 1) | (spread[(rgb >> 4) & 15] << 2);
}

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
