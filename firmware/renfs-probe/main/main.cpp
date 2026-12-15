#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "driver/gpio.h"
#include "driver/uart.h"
#include "arcade_boot.h"
#include "gamepad_host.h"
#include "idle_demo_timer.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "portrait_panel_layout.h"
extern "C" {
#include "collide.h"
#include "config.h"
#include "exe.h"
#include "files.h"
#include "race.h"
#include "replay.h"
#include "video.h"
void renfsKey(int scan, int down);
bool renfsReadPanic(uint32_t* values);
void renfsCheckpoint(const char* phase, const char* path);
const char* renfsLastCheckpoint();
}
#include "arcade_log.h"
#include "arcade_log_network.h"


namespace {
constexpr int WireWidth = 384, WireHeight = 64;
constexpr int PanelWidth = 192, PanelHeight = 128;
uint16_t xMap[WireWidth], yMap[WireHeight];
uint32_t palette[256];

void saveDiagnostic(const char* key, const char* value) {
    nvs_handle_t store;
    if (nvs_open("renfs_diag", NVS_READWRITE, &store) != ESP_OK) return;
    if (nvs_set_str(store, key, value) == ESP_OK) nvs_commit(store);
    nvs_close(store);
}

void reportDiagnostic(const char* key) {
    nvs_handle_t store;
    if (nvs_open("renfs_diag", NVS_READONLY, &store) != ESP_OK) return;
    char value[64];
    size_t size = sizeof(value);
    if (nvs_get_str(store, key, value, &size) == ESP_OK)
        ArcadeLog::print("ReNFS diagnostic %s: %s\n", key, value);
    nvs_close(store);
}

void stage(const char* value) {
    saveDiagnostic("stage", value);
    ArcadeLog::print("ReNFS stage: %s\n", value);
}

bool mountCard(void* dmaBuffer) {
    spi_bus_config_t bus = {};
    bus.mosi_io_num = 44;
    bus.miso_io_num = 17;
    bus.sclk_io_num = 1;
    bus.quadwp_io_num = bus.quadhd_io_num = -1;
    if (spi_bus_initialize(SPI2_HOST, &bus, SDSPI_DEFAULT_DMA) != ESP_OK) return false;
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    host.dma_aligned_buffer = dmaBuffer;
    host.unaligned_multi_block_rw_max_chunk_size = 2;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI2_HOST;
    slot.gpio_cs = GPIO_NUM_14;
    esp_vfs_fat_sdmmc_mount_config_t config = {};
    config.max_files = 2;
    sdmmc_card_t *card = nullptr;
    if (esp_vfs_fat_sdspi_mount("/sd", &host, &slot, &config, &card) == ESP_OK) return true;
    spi_bus_free(SPI2_HOST);
    return false;
}

MatrixPanel_I2S_DMA* panel;
uint8_t* wire;
GamepadLink::Host gamepad;
GamepadLink::Parser parser;
ArcadeExitHold exitHold;

void input() {
    const uint32_t now = esp_timer_get_time() / 1000;
    uint8_t bytes[128];
    const int count = uart_read_bytes(UART_NUM_1, bytes, sizeof(bytes), 0);
    GamepadLink::Frame packet;
    for (int i = 0; i < count; ++i)
        if (parser.feed(bytes[i], packet)) gamepad.receive(packet, now);
    if (gamepad.poll(now, packet)) {
        const size_t size = GamepadLink::encode(packet, bytes, sizeof(bytes));
        uart_write_bytes(UART_NUM_1, bytes, size);
    }
    const auto pad = gamepad.input(now);
    const bool ready = gamepad.ready(now);
    if (exitHold.update(ready && (pad.misc & 4), now)) ArcadeBoot::menu();
    renfsKey(0x48, ready && (pad.r2 >= 256 || (pad.dpad & 1)));
    renfsKey(0x50, ready && (pad.l2 >= 256 || (pad.dpad & 2)));
    renfsKey(0x4b, ready && (pad.lx < -130 || (pad.dpad & 8)));
    renfsKey(0x4d, ready && (pad.lx > 130 || (pad.dpad & 4)));
    renfsKey(0x1c, ready && (pad.buttons & 1));
    renfsKey(0x01, ready && (pad.buttons & 2));
    renfsKey(0x39, ready && (pad.buttons & 8));
}
}

extern "C" void renfsPanelPresent() {
    static bool firstRetrace = true;
    if (firstRetrace) {
        firstRetrace = false;
        renfsCheckpoint("enter", "first retrace");
    }
    input();
    static int64_t previous;
    const int64_t now = esp_timer_get_time();
    // Always yield on retrace, including during loading and palette fades.
    vTaskDelay(pdMS_TO_TICKS(1));
    if (now - previous < 20000) return;
    previous = now;
    const auto* colors = video_palette8();
    for (int i = 0; i < 256; ++i) {
        const auto vga = [](uint8_t c) { return (c & 252) | (c >> 6); };
        palette[i] = (vga(colors[3 * i]) << 16) | (vga(colors[3 * i + 1]) << 8) | vga(colors[3 * i + 2]);
    }
    for (int x = 0; x < PanelWidth; ++x) {
        const bool rotated = x / 64 == 2;
        auto* dest = wire + arcadePanelWireIndex(x, rotated ? 127 : 0);
        const int sx = x * g_fb_w / PanelWidth;
        for (int px = 0; px < PanelHeight; ++px) {
            const int y = (rotated ? 127 - px : px) - 4;
            dest[px] = y < 0 || y >= 120 ? 0 : g_fb[y * g_fb_h / 120 * g_fb_w + sx];
        }
    }
    uint32_t changed;
    if (!panel->drawIndexedFrameRgb888(wire, WireWidth, WireHeight, palette, xMap, yMap, changed)) abort();
    static bool firstFrame = true;
    if (firstFrame) {
        firstFrame = false;
        stage("first displayed frame");
    }
}

extern "C" void app_main() {
    if (nvs_flash_init() == ESP_OK && esp_reset_reason() != ESP_RST_SW) {
        char reason[16];
        snprintf(reason, sizeof(reason), "%d", int(esp_reset_reason()));
        saveDiagnostic("reset", reason);
        uint32_t panic[5];
        if (renfsReadPanic(panic)) {
            char details[64];
            snprintf(details, sizeof(details), "%08x %08x %08x %08x %08x",
                     unsigned(panic[0]), unsigned(panic[1]), unsigned(panic[2]),
                     unsigned(panic[3]), unsigned(panic[4]));
            saveDiagnostic("panic", details);
            saveDiagnostic("checkpoint", renfsLastCheckpoint());
        }
    }
    const bool diagnosticOnly = ArcadeBoot::enterGame(ArcadeBoot::Game::Nfs);
    ArcadeLog::init();

    uart_config_t uart = {};
    uart.baud_rate = 115200;
    uart.data_bits = UART_DATA_8_BITS;
    uart.parity = UART_PARITY_DISABLE;
    uart.stop_bits = UART_STOP_BITS_1;
    uart.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_1, &uart));
    ESP_ERROR_CHECK(uart_set_pin(UART_NUM_1, 45, 46, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_1, 1024, 0, 0, nullptr, 0));

    if (diagnosticOnly) {
        reportDiagnostic("stage");
        reportDiagnostic("reset");
        reportDiagnostic("panic");
        reportDiagnostic("checkpoint");
        ArcadeLogNetwork::startGame("renfs-diagnostic");
        for (;;) {
            input();
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }

    saveDiagnostic("reset", "none");
    saveDiagnostic("panic", "none");
    // Keep an SD bounce buffer available after the panel and race take RAM.
    void* sdDma = heap_caps_aligned_alloc(64, 1024, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    stage("panel initialization");
    HUB75_I2S_CFG cfg(128, WireHeight, 3);
    cfg.gpio = {4, 5, 6, 7, 15, 16, 18, 8, 3, 42, 9, 40, 2, 41};
    cfg.swap_red_blue_columns = kPortraitSwapRedBlueColumns;
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_16M;
    cfg.clkphase = false;
    cfg.setPixelColorDepthBits(8);
    cfg.exact_pwm = true;
    cfg.cie_minimum_pwm = true;
    panel = new MatrixPanel_I2S_DMA(cfg);
    if (!panel->begin()) abort();
    panel->setBrightness8(255);
    for (int x = 0; x < WireWidth; ++x) xMap[x] = x;
    for (int y = 0; y < WireHeight; ++y) yMap[y] = y;

    wire = static_cast<uint8_t*>(heap_caps_malloc(WireWidth * WireHeight, MALLOC_CAP_SPIRAM));
    if (!wire) abort();
    ArcadeLogNetwork::startGame("renfs");

    setenv("RENFS_RES", "320", 1);
    setenv("RENFS_SMOOTH", "0", 1);
    stage("mount microSD");
    if (sdDma && mountCard(sdDma)) {
        stage("find game files");
        if (files_init("/sd/NFSSE", "/sd")) {
            stage("read executable tables");
            if (exe_load() && video_init(nullptr, 0)) {
                stage("initialize simulation");
                collide_init();
                for (int i = 0; i < 9; ++i) rec_put(REC_TOD + i * 4, 1);
                stage("run race tr1");
                renfsCheckpoint("enter", "race_test");
                const int result = race_test("tr1");
                stage("race returned");
                ArcadeLog::print("ReNFS: race returned %d\n", result);
            }
        }
    } else {
        heap_caps_free(sdDma);
        ArcadeLog::line("ReNFS: could not initialize microSD with a DMA buffer");
    }
    // Keep Wi-Fi logs reachable after a startup error and allow Options to exit.
    for (;;) {
        input();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
