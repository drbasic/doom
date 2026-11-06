#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

// Waveshare ESP32-S3-RGB-Matrix, one 128x64 HUB75 panel, 1/32 scan.
// Source: waveshareteam/ESP32-S3-RGB-Matrix, esp32s3-default-pins.hpp.
constexpr uint16_t kWidth = 128;
constexpr uint16_t kHeight = 64;
constexpr uint8_t kMaxBrightnessPercent = 9;
constexpr uint8_t kMaxBrightness = (255 * kMaxBrightnessPercent + 50) / 100;
constexpr uint32_t kRampDurationMs = 5000;
constexpr uint32_t kHoldDurationMs = 1000;
constexpr uint32_t kBlackPauseMs = 500;
MatrixPanel_I2S_DMA* panel = nullptr;

void fadeColor(const char* name, uint8_t r, uint8_t g, uint8_t b) {
    panel->setBrightness8(0);
    panel->fillScreen(panel->color565(r, g, b));
    Serial.printf("%s: 0 -> %u%% in %lu ms\n", name, kMaxBrightnessPercent,
                  static_cast<unsigned long>(kRampDurationMs));
    const uint32_t started = millis();
    for (uint16_t brightness = 0; brightness <= 255; ++brightness) {
        // Schedule all 256 levels across five seconds, including both endpoints.
        const uint32_t target = brightness * kRampDurationMs / 255;
        while (millis() - started < target) {
            delay(1);
        }
        panel->setBrightness8(static_cast<uint8_t>(brightness * kMaxBrightness / 255));
    }
    Serial.printf("%s: %u%%\n", name, kMaxBrightnessPercent);
    delay(kHoldDurationMs);
    panel->setBrightness8(0);
    panel->clearScreen();
    delay(kBlackPauseMs);
}

void setup() {
    Serial.begin(115200);
    delay(1500);
    Serial.println("\nWaveshare HUB75 panel test: 128x64, 1/32 scan");
    HUB75_I2S_CFG config(kWidth, kHeight, 1);
    config.gpio = {4, 5, 6, 7, 15, 16, 18, 8, 3, 42, 9, 40, 2, 41};
    config.i2sspeed = HUB75_I2S_CFG::HZ_10M;
    config.clkphase = false;
    config.driver = HUB75_I2S_CFG::SHIFTREG;
    config.double_buff = false;
    panel = new MatrixPanel_I2S_DMA(config);
    // Set brightness before DMA starts to avoid a bright startup frame.
    panel->setBrightness8(0);
    if (!panel->begin()) {
        while (true) {
            Serial.println("ERROR: HUB75 initialization failed (DMA allocation)");
            delay(2000);
        }
    }
    panel->clearScreen();
    Serial.printf("READY: heap=%u, PSRAM=%u bytes\n", ESP.getFreeHeap(), ESP.getPsramSize());
}

void loop() {
    fadeColor("RED", 255, 0, 0);
    fadeColor("GREEN", 0, 255, 0);
    fadeColor("BLUE", 0, 0, 255);
}
