#pragma once

#include <stdint.h>

// ESP32-S3-RGB-Matrix wiring and ES8311 settings from Waveshare's music player.
enum {
    WaveshareAudioRate = 44100,
    WaveshareAudioAddress = 0x18,
    WaveshareAudioSda = 47,
    WaveshareAudioScl = 48,
    WaveshareAudioMclk = 12,
    WaveshareAudioBclk = 43,
    WaveshareAudioWs = 38,
    WaveshareAudioData = 21,
    WaveshareAudioAmp = 11,
};

// Slave mode, 256x MCLK, 16-bit Philips I2S, unity DAC gain.
static const uint8_t kWaveshareAudioSettings[][2] = {
    {0x00, 0x00}, {0x00, 0x80}, {0x01, 0x3f},
    {0x02, 0x00}, {0x03, 0x10}, {0x04, 0x10},
    {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xff},
    {0x09, 0x0c}, {0x0a, 0x0c}, {0x0d, 0x01}, {0x0e, 0x02},
    {0x12, 0x00}, {0x13, 0x10}, {0x1c, 0x6a}, {0x37, 0x08},
    {0x32, 0xff},
};
