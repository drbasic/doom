#pragma once

#include <Arduino.h>
#include <Wire.h>
#include <driver/i2s.h>
#include <IDoomPCMOutput.h>
#include <atomic>
#include "volume_control.h"

// Pinout and ES8311 clock settings from Waveshare's 09_Music_Player:
// https://github.com/waveshareteam/ESP32-S3-RGB-Matrix/tree/main/example/arduino_v3.3.7/09_Music_Player
// HUB75 on S3 uses LCD_CAM, leaving I2S0 available for the codec.
class BoardAudio final : public IDoomPCMOutput {
public:
    bool begin(uint32_t rate) override {
        if (ready_) return rate == 11025;
        if (rate != 11025) return false;
        pinMode(11, OUTPUT);
        digitalWrite(11, LOW);
        if (!Wire.begin(47, 48, 400000)) return false;
        if (!reg(0x00, 0x1f)) return false;
        delay(20);
        // Slave, MCLK=256*44100; 16-bit I2S, BCLK=MCLK/8.
        static const uint8_t settings[][2] = {
            {0x00, 0x00}, {0x00, 0x80}, {0x01, 0x3f},
            {0x02, 0x00}, {0x03, 0x10}, {0x04, 0x10},
            {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xff},
            {0x09, 0x0c}, {0x0a, 0x0c}, {0x0d, 0x01}, {0x0e, 0x02},
            {0x12, 0x00}, {0x13, 0x10}, {0x1c, 0x6a}, {0x37, 0x08},
            {0x32, 0xff} // DAC unity; master attenuation is applied to PCM below.
        };
        for (const auto& setting : settings)
            if (!reg(setting[0], setting[1])) return false;

        i2s_config_t config = {};
        config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX);
        config.sample_rate = 44100;
        config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
        config.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
        config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
        config.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
        config.dma_buf_count = 4;
        config.dma_buf_len = 256;
        config.tx_desc_auto_clear = true;
        config.mclk_multiple = I2S_MCLK_MULTIPLE_256;
        if (i2s_driver_install(I2S_NUM_0, &config, 0, nullptr) != ESP_OK) return false;
        i2s_pin_config_t pins = {};
        pins.mck_io_num = 12;
        pins.bck_io_num = 43;
        pins.ws_io_num = 38;
        pins.data_out_num = 21;
        pins.data_in_num = I2S_PIN_NO_CHANGE;
        if (i2s_set_pin(I2S_NUM_0, &pins) != ESP_OK) {
            i2s_driver_uninstall(I2S_NUM_0);
            return false;
        }
        i2s_zero_dma_buffer(I2S_NUM_0);
        ready_ = true;
        digitalWrite(11, HIGH);
        Serial.println("AUDIO: ES8311 ready, 44100 Hz, mono, master volume 1/20");
        return true;
    }

    void setVolume(unsigned level) { gain_.store(VolumeControl::gainQ15(level), std::memory_order_relaxed); }

    void write(const int16_t* samples, size_t count) override {
        // Exact 4x conversion: interpolate to 44100 and duplicate mono into
        // both slots. Blocking DMA writes pace the mixer at the audio clock.
        int16_t stereo[64 * 4 * 2];
        while (ready_ && count) {
            const size_t n = count < 64 ? count : 64;
            const int32_t gain = gain_.load(std::memory_order_relaxed);
            for (size_t i = 0; i < n; ++i) {
                const int32_t next = int32_t(samples[i]) * gain / 32768;
                for (int phase = 0; phase < 4; ++phase) {
                    const int16_t value = previous_ + (next - previous_) * (phase + 1) / 4;
                    stereo[i * 8 + phase * 2] = value;
                    stereo[i * 8 + phase * 2 + 1] = value;
                }
                previous_ = next;
            }
            const uint8_t* bytes = reinterpret_cast<const uint8_t*>(stereo);
            size_t remaining = n * 8 * sizeof(int16_t);
            while (remaining) {
                size_t sent = 0;
                if (i2s_write(I2S_NUM_0, bytes, remaining, &sent, portMAX_DELAY) != ESP_OK || !sent) {
                    end();
                    vTaskDelay(pdMS_TO_TICKS(24));
                    return;
                }
                bytes += sent;
                remaining -= sent;
            }
            samples += n;
            count -= n;
        }
        if (!ready_) vTaskDelay(pdMS_TO_TICKS(24));
    }

    void end() override {
        digitalWrite(11, LOW);
        if (ready_) i2s_driver_uninstall(I2S_NUM_0);
        ready_ = false;
        previous_ = 0;
    }

private:
    static bool reg(uint8_t address, uint8_t value) {
        Wire.beginTransmission(0x18);
        Wire.write(address);
        Wire.write(value);
        return Wire.endTransmission() == 0;
    }
    bool ready_ = false;
    int32_t previous_ = 0;
    std::atomic<int32_t> gain_{33};
};
