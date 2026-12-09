#include "board.h"
#include "arcade_log.h"
#include "arcade_log_network.h"
#include "audio_output.h"

#include <cstdio>
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <arcade_boot.h>
#include <gamepad_host.h>
#include "idle_demo_timer.h"
#include "portrait_panel_layout.h"
#include "volume_control.h"
#include "waveshare_audio.h"

const char *stunts_data_directory = "/sd/stunts";

namespace {

constexpr int Width = 192, Height = 128, WireWidth = 384, WireHeight = 64;
MatrixPanel_I2S_DMA *panel;
uint8_t *wire;
uint16_t x_map[WireWidth], y_map[WireHeight];
GamepadLink::Host pad;
GamepadLink::Parser parser;
ArcadeExitHold exit_hold;
VolumeControl volume;
uint32_t volume_changed = uint32_t(-2000);

void drawVolumePixel(int x, int y, uint8_t value)
{
    const int index = arcadePanelWireIndex(x, y);
    panel->drawPixelRGB888(index % WireWidth, index / WireWidth, value, value, value);
}

void drawVolume()
{
    constexpr uint16_t label = 0b101101101101010; // V
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 3; ++x)
            if (label & (1u << (14 - y * 3 - x))) drawVolumePixel(80 + x, y, 180);
    for (unsigned step = 0; step < VolumeControl::kMaxLevel; ++step)
        for (int y = 1; y < 4; ++y)
            drawVolumePixel(85 + step, y, step < volume.level() ? 160 : 12);
}

bool initDisplay()
{
    HUB75_I2S_CFG cfg(128, WireHeight, 3);
    cfg.gpio = {4, 5, 6, 7, 15, 16, 18, 8, 3, 42, 9, 40, 2, 41};
    cfg.swap_red_blue_columns = kPortraitSwapRedBlueColumns;
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_10M;
    cfg.clkphase = false;
    cfg.setPixelColorDepthBits(8);
    cfg.exact_pwm = true;
    panel = new MatrixPanel_I2S_DMA(cfg);
    if (!panel->begin() || !panel->verifyIndexedFrame())
        return false;
    wire = static_cast<uint8_t*>(heap_caps_malloc(Width * Height, MALLOC_CAP_SPIRAM));
    if (!wire)
        return false;
    for (int x = 0; x < WireWidth; ++x)
        x_map[x] = x;
    for (int y = 0; y < WireHeight; ++y)
        y_map[y] = y;
    panel->setBrightness8(255);
    ArcadeLog::print("STUNTS HUB75: 3 panels, 8 planes, refresh=%d Hz\n", panel->calculated_refresh_rate);
    return true;
}

bool mountCard()
{
    spi_bus_config_t bus = {};
    bus.mosi_io_num = 44;
    bus.miso_io_num = 17;
    bus.sclk_io_num = 1;
    bus.quadwp_io_num = bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 8192;
    if (spi_bus_initialize(SPI2_HOST, &bus, SDSPI_DEFAULT_DMA) != ESP_OK)
        return false;
    sdmmc_host_t sd_host = SDSPI_HOST_DEFAULT();
    sd_host.slot = SPI2_HOST;
    sd_host.max_freq_khz = 20000;
    sdspi_device_config_t sd_slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    sd_slot.gpio_cs = GPIO_NUM_14;
    sd_slot.host_id = SPI2_HOST;
    esp_vfs_fat_sdmmc_mount_config_t options = {};
    options.max_files = 8;
    sdmmc_card_t *card;
    return esp_vfs_fat_sdspi_mount("/sd", &sd_host, &sd_slot, &options, &card) == ESP_OK;
}

bool initPad()
{
    uart_config_t cfg = {};
    cfg.baud_rate = 115200;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.source_clk = UART_SCLK_DEFAULT;
    return uart_param_config(UART_NUM_1, &cfg) == ESP_OK
        && uart_set_pin(UART_NUM_1, 45, 46, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) == ESP_OK
        && uart_driver_install(UART_NUM_1, 4096, 0, 0, nullptr, 0) == ESP_OK;
}

}

uint64_t stuntsClockUs() { return esp_timer_get_time(); }
void stuntsYield()
{
    static uint64_t next = 0;
    if (stuntsClockUs() >= next) {
        vTaskDelay(1);
        next = stuntsClockUs() + 4000;
    }
}

uint16_t stuntsReadButtons()
{
    uint8_t bytes[256];
    int count = uart_read_bytes(UART_NUM_1, bytes, sizeof(bytes), 0);
    uint32_t now = stuntsClockUs() / 1000;
    GamepadLink::Frame frame;
    for (int i = 0; i < count; ++i)
        if (parser.feed(bytes[i], frame))
            pad.receive(frame, now);
    if (pad.poll(now, frame)) {
        uint8_t message[GamepadLink::kMaxWire];
        size_t size = GamepadLink::encode(frame, message, sizeof(message));
        uart_write_bytes(UART_NUM_1, message, size);
    }
    auto s = pad.input(now);
    const bool ready = pad.ready(now);
    if (exit_hold.update(ready && (s.misc & 4), now))
        ArcadeBoot::menu();
    const bool volume_enabled = ready && stuntsRaceActive();
    if (volume.update(s.dpad, volume_enabled, now)) {
        stuntsAudioSetGain(VolumeControl::gainQ15(volume.level()));
        volume_changed = now;
        ArcadeLog::print("VOLUME: %u/20\n", volume.level());
    }
    if (volume_enabled) s.dpad &= ~uint8_t(3);
    uint16_t result = 0;
    if ((s.dpad & 1) || s.ly < -160 || s.r2 >= 256) result |= StuntsUp;
    if ((s.dpad & 2) || s.ly > 160 || s.l2 >= 256) result |= StuntsDown;
    if ((s.dpad & 8) || s.lx < -160) result |= StuntsLeft;
    if ((s.dpad & 4) || s.lx > 160) result |= StuntsRight;
    if (s.buttons & 1) result |= StuntsEnter;
    if ((s.buttons & 2) || (s.misc & 4)) result |= StuntsBack;
    if (s.buttons & (1 << 5)) result |= StuntsGearUp;
    if (s.buttons & (1 << 4)) result |= StuntsGearDown;
    if (s.buttons & (1 << 3)) result |= StuntsCamera;
    if (s.buttons & (1 << 2)) result |= StuntsSpace;
    return result;
}

void stuntsPresent(const uint8_t *pixels, const uint8_t *colors)
{
    uint16_t palette[256];
    for (int i = 0; i < 256; ++i)
        palette[i] = panel->color565(colors[3 * i], colors[3 * i + 1], colors[3 * i + 2]);
    for (int y = 0; y < Height; ++y) {
        const uint8_t *row = pixels + (y * 200 / Height) * 320;
        for (int x = 0; x < Width; ++x)
            wire[arcadePanelWireIndex(x, y)] = row[x * 320 / Width];
    }
    uint32_t changed;
    panel->drawIndexedFrame(wire, WireWidth, WireHeight, palette, x_map, y_map, nullptr, false, changed);
    const uint32_t now = stuntsClockUs() / 1000;
    if (stuntsRaceActive() && now - volume_changed < 2000) drawVolume();
}

void stuntsExit(int status)
{
    ArcadeLog::print("STUNTS: exit status %d\n", status);
    fflush(stdout);
    ArcadeBoot::menu();
    vTaskDelete(nullptr);
}

extern "C" void app_main()
{
    const bool demo = ArcadeBoot::enterGame(ArcadeBoot::Game::Stunts);
    ArcadeLog::init();
    const auto amp = static_cast<gpio_num_t>(WaveshareAudioAmp);
    gpio_set_direction(amp, GPIO_MODE_OUTPUT);
    gpio_set_level(amp, 0);
    if (!initDisplay() || !mountCard() || !initPad()) {
        ArcadeLog::line("STUNTS: display, microSD or DualSense UART initialization failed");
        stuntsExit(1);
        return;
    }
    ArcadeLogNetwork::startGame("stunts");
    ArcadeLog::print("STUNTS: data directory %s\n", stunts_data_directory);
    char program[] = "stunts", skip_intro[] = "--nointro", start_demo[] = "--demo";
    char *args[] = {program, skip_intro, start_demo, nullptr};
    stuntsExit(stuntsRun(demo ? 3 : 2, args));
}
