#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <new>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <gamepad_host.h>
#include <arcade_boot.h>
#include "portrait_panel_layout.h"
#include "launcher_screen.h"
#include "menu_selection.h"
#include "sd_transfer.h"

namespace {

constexpr int WireWidth = 384, WireHeight = 64;
constexpr uint32_t IdleDemoMs = 30000, LaunchErrorMs = 2000;
uint8_t usbBytes[4096];
uint16_t xMap[WireWidth], yMap[WireHeight];
uint32_t palette[256];

constexpr struct {
    ArcadeBoot::Game game;
    const char* title;
} games[] = {
    {ArcadeBoot::Game::Doom, "DOOM"},
    {ArcadeBoot::Game::Quake, "QUAKE"},
    {ArcadeBoot::Game::Stunts, "STUNTS"},
};

int installedGameCount() {
    const auto* app = ArcadeBoot::partition(ArcadeBoot::label(ArcadeBoot::Game::Stunts));
    esp_app_desc_t desc;
    return app && esp_ota_get_partition_description(app, &desc) == ESP_OK ? 3 : 2;
}

int axis(int stick, uint8_t dpad, uint8_t negative, uint8_t positive) {
    const bool less = (dpad & negative) || stick < -160;
    const bool more = (dpad & positive) || stick > 160;
    return int(more) - int(less);
}

void requestLaunch(ArcadeBoot::Game game, bool demo) {
    printf("ARCADE: selecting %s %s\n", ArcadeBoot::label(game), demo ? "demo" : "play");
    ArcadeBoot::launch(game, demo);
    puts("ARCADE: launch failed");
}

}

extern "C" void app_main(void) {
    gpio_set_direction(GPIO_NUM_11, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_11, 0);
    setvbuf(stdout, nullptr, _IONBF, 0);

    HUB75_I2S_CFG cfg(128, WireHeight, 3);
    cfg.gpio = {4, 5, 6, 7, 15, 16, 18, 8, 3, 42, 9, 40, 2, 41};
    cfg.swap_red_blue_columns = kPortraitSwapRedBlueColumns;
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_10M;
    cfg.clkphase = false;
    cfg.double_buff = false;
    cfg.setPixelColorDepthBits(8);
    auto* panel = new MatrixPanel_I2S_DMA(cfg);
    panel->setBrightness8(0);
    if (!panel->begin()) abort();
    if (!panel->verifyIndexedFrame(true)) {
        puts("ARCADE: RGB888 DMA verification failed");
        abort();
    }
    puts("ARCADE: RGB888 DMA verified");
    panel->setBrightness8(255);

    auto* wire = static_cast<uint8_t*>(heap_caps_malloc(WireWidth * WireHeight, MALLOC_CAP_SPIRAM));
    void* screenMemory = heap_caps_malloc(sizeof(LauncherScreen), MALLOC_CAP_SPIRAM);
    if (!wire || !screenMemory) abort();
    auto& screen = *new (screenMemory) LauncherScreen;
    for (int x = 0; x < WireWidth; ++x) xMap[x] = x;
    for (int y = 0; y < WireHeight; ++y) yMap[y] = y;
    for (unsigned i = 0; i < 256; ++i) {
        const auto rgb = LauncherScreen::color(i);
        palette[i] = (uint32_t(rgb.red) << 16) | (uint32_t(rgb.green) << 8) | rgb.blue;
    }
    for (int i = 0; i < 52; ++i) screen.advance();
    const bool card = sdTransferInit();

    uart_config_t uart = {};
    uart.baud_rate = 115200;
    uart.data_bits = UART_DATA_8_BITS;
    uart.parity = UART_PARITY_DISABLE;
    uart.stop_bits = UART_STOP_BITS_1;
    uart.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_1, &uart));
    ESP_ERROR_CHECK(uart_set_pin(UART_NUM_1, 45, 46, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_1, 4096, 0, 0, nullptr, 0));
    usb_serial_jtag_driver_config_t usb = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    usb.rx_buffer_size = 8192;
    usb.tx_buffer_size = 8192;
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();

    GamepadLink::Host host;
    GamepadLink::Parser parser;
    MenuSelection selection;
    const int gameCount = installedGameCount();
    const char* titles[sizeof(games) / sizeof(games[0])];
    for (int i = 0; i < gameCount; ++i) titles[i] = games[i].title;
    uint32_t lastActivity = esp_timer_get_time() / 1000;
    uint32_t lastDraw = 0, lastUsbCommand = lastActivity;
    uint32_t lastLaunchError = lastActivity - LaunchErrorMs;
    char command[2300];
    size_t used = 0;
    bool overflow = false;
    printf("ARCADE: launcher ready, SD=%u, default Doom demos after 30 s\n", card);

    while (true) {
        uint32_t now = esp_timer_get_time() / 1000;
        uint8_t bytes[512];
        int n = uart_read_bytes(UART_NUM_1, bytes, sizeof(bytes), 0);
        GamepadLink::Frame frame;
        for (int i = 0; i < n; ++i)
            if (parser.feed(bytes[i], frame)) host.receive(frame, now);
        if (host.poll(now, frame)) {
            uint8_t out[GamepadLink::kMaxWire];
            size_t size = GamepadLink::encode(frame, out, sizeof(out));
            uart_write_bytes(UART_NUM_1, out, size);
        }
        const auto s = host.input(now);
        const bool active = (s.flags & 3) == 3 && (s.buttons || s.misc || s.dpad || s.l2 >= 256
                            || s.r2 >= 256 || std::abs(s.lx) >= 160 || std::abs(s.ly) >= 160
                            || std::abs(s.rx) > 64 || std::abs(s.ry) > 128);
        if (active) lastActivity = now;
        const bool confirm = selection.update(
            gameCount, host.ready(now), active, axis(s.ly, s.dpad, 1, 2), axis(s.lx, s.dpad, 8, 4), s.buttons & 1);
        if (confirm && !sdTransferBusy()) {
            requestLaunch(games[selection.game()].game, selection.demo());
            lastLaunchError = now;
        }

        n = usb_serial_jtag_read_bytes(usbBytes, sizeof(usbBytes), 0);
        for (int i = 0; i < n; ++i) {
            char c = usbBytes[i];
            if (c == '\n') {
                if (!overflow && used) {
                    command[used] = 0;
                    if (!strncmp(command, "GAME ", 5) && !sdTransferBusy()) {
                        char game[16], mode[16];
                        if (sscanf(command, "GAME %15s %15s", game, mode) == 2 &&
                            (!strcmp(mode, "play") || !strcmp(mode, "demo"))) {
                            for (int i = 0; i < gameCount; ++i)
                                if (!strcmp(game, ArcadeBoot::label(games[i].game))) {
                                    requestLaunch(games[i].game, !strcmp(mode, "demo"));
                                    lastLaunchError = now;
                                    break;
                                }
                        }
                        puts("FILE ERROR game");
                    } else {
                        sdTransferCommand(command);
                    }
                    lastActivity = lastUsbCommand = esp_timer_get_time() / 1000;
                }
                used = 0;
                overflow = false;
            } else if (c != '\r') {
                if (used + 1 < sizeof(command)) command[used++] = c;
                else overflow = true;
            }
        }

        now = esp_timer_get_time() / 1000;
        if (sdTransferBusy() && uint32_t(now - lastUsbCommand) >= 15000) {
            char abortCommand[] = "ABORT";
            sdTransferCommand(abortCommand);
            lastActivity = now;
        }
        const bool copying = sdTransferBusy();
        if (copying) lastActivity = now;
        uint32_t elapsed = now - lastActivity;
        if (elapsed >= IdleDemoMs) {
            puts("ARCADE: idle -> Doom demos");
            requestLaunch(ArcadeBoot::Game::Doom, true);
            lastLaunchError = lastActivity = now;
            elapsed = 0;
        }
        if (!lastDraw || uint32_t(now - lastDraw) >= (copying ? 160 : 40)) {
            lastDraw = now;
            auto status = LauncherScreen::Status::Ready;
            if (copying) status = LauncherScreen::Status::Copying;
            else if (uint32_t(now - lastLaunchError) < LaunchErrorMs) status = LauncherScreen::Status::LaunchFailed;
            else if (!card) status = LauncherScreen::Status::NoCard;
            screen.advance();
            screen.draw(wire, titles, gameCount, selection.game(), selection.demo(),
                        (IdleDemoMs - elapsed + 999) / 1000, status);
            uint32_t changed;
            if (!panel->drawIndexedFrameRgb888(wire, WireWidth, WireHeight, palette, xMap, yMap, changed))
                abort();
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}
