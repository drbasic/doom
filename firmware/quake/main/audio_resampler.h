#pragma once
#include <stdint.h>
#include <string.h>
// 11.025 -> 44.1 kHz, 24-tap Blackman-windowed sinc, cutoff 0.47 input Fs.
// Each phase has unity DC gain. History makes chunk boundaries continuous.
typedef struct { int16_t history[24][2]; unsigned head; } QuakeResampler;
static inline void quakeResamplerInit(QuakeResampler *r) { memset(r, 0, sizeof(*r)); }
static inline void quakeResampleFrame(QuakeResampler *r, const int16_t input[2],
                                     int32_t gainQ15, int16_t output[8]) {
    static const int32_t coefficients[4][24] = {
        {0, -3, 7, -3, -31, 133, -362, 805, -1605, 3064, -6232, 20612, 20610, -6232, 3064, -1605, 805, -362, 133, -31, -3, 7, -3, 0},
        {0, -6, 27, -65, 114, -157, 151, -20, -377, 1353, -4076, 27918, 11058, -5005, 3021, -1893, 1149, -651, 335, -151, 57, -16, 2, 0},
        {0, -7, 34, -96, 209, -388, 638, -945, 1279, -1594, 1838, 30803, 1954, -1805, 1547, -1226, 893, -594, 356, -189, 85, -30, 6, 0},
        {0, -4, 23, -78, 200, -432, 832, -1482, 2537, -4488, 10559, 28351, -4402, 1556, -463, -27, 215, -244, 197, -129, 69, -28, 6, 0},
    };
    r->head = (r->head + 23) % 24;
    r->history[r->head][0] = input[0];
    r->history[r->head][1] = input[1];
    for (unsigned phase=0; phase<4; ++phase) {
        for (unsigned channel=0; channel<2; ++channel) {
            int64_t sum=0;
            for (unsigned tap=0; tap<24; ++tap)
                sum += (int32_t)r->history[(r->head+tap)%24][channel] * coefficients[phase][tap];
            int64_t sample = ((sum / 32768) * gainQ15) / 32768;
            output[phase*2+channel] = sample>32767 ? 32767 : sample < -32768 ? -32768 : sample;
        }
    }
}
