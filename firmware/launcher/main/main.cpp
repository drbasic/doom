#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <new>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <gamepad_host.h>
#include <arcade_boot.h>
#include <idle_demo_timer.h>
#include "portrait_panel_layout.h"
#include "launcher_screen.h"
#include "model_demo.h"
#include "ray_demo.h"
#include "menu_selection.h"
#include "sd_transfer.h"
#include "visual_effects.h"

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

int parseEffect(const char* name) {
    if (!strcmp(name, "random")) return 0;
    for (int i = 0; i < EffectCount; ++i)
        if (!strcmp(name, effectCommand(static_cast<VisualEffect>(i)))) return i + 1;
    return -1;
}

}

extern "C" void app_main(void) {
    gpio_set_direction(GPIO_NUM_11, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_11, 0);
    setvbuf(stdout, nullptr, _IONBF, 0);

    HUB75_I2S_CFG cfg(128, WireHeight, 3);
    cfg.gpio = {4, 5, 6, 7, 15, 16, 18, 8, 3, 42, 9, 40, 2, 41};
    cfg.swap_red_blue_columns = kPortraitSwapRedBlueColumns;
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_16M;
    cfg.clkphase = false;
    cfg.double_buff = false;
    cfg.setPixelColorDepthBits(10);
    cfg.exact_pwm = true;
    cfg.cie_minimum_pwm = true;
    auto* panel = new MatrixPanel_I2S_DMA(cfg);
    panel->setBrightness8(0);
    if (!panel->begin()) abort();
    if (!panel->verifyIndexedFrame(true)) {
        puts("ARCADE: RGB888 DMA verification failed");
        abort();
    }
    puts("ARCADE: RGB888 DMA verified");
    puts("ARCADE: effects 10-bit CIE+MIN, clock=16 MHz");
    panel->setBrightness8(255);

    auto* wire = static_cast<uint8_t*>(heap_caps_malloc(WireWidth * WireHeight, MALLOC_CAP_SPIRAM));
    auto* fireWire = static_cast<uint16_t*>(heap_caps_malloc(WireWidth * WireHeight * sizeof(uint16_t), MALLOC_CAP_SPIRAM));
    auto* firePalette = static_cast<uint32_t*>(heap_caps_malloc(1024 * sizeof(uint32_t), MALLOC_CAP_SPIRAM));
    auto* fireScratch = static_cast<uint8_t*>(heap_caps_malloc(1024 * cfg.getPixelColorDepthBits(), MALLOC_CAP_SPIRAM));
    void* screenMemory = heap_caps_malloc(sizeof(LauncherScreen), MALLOC_CAP_SPIRAM);
    void* effectMemory = heap_caps_malloc(sizeof(VisualEffects), MALLOC_CAP_SPIRAM);
    if (!wire || !fireWire || !firePalette || !fireScratch || !screenMemory || !effectMemory) abort();
    auto& screen = *new (screenMemory) LauncherScreen;
    auto& effects = *new (effectMemory) VisualEffects;
    for (int x = 0; x < WireWidth; ++x) xMap[x] = x;
    for (int y = 0; y < WireHeight; ++y) yMap[y] = y;
    effects.fillPalette(palette, VisualEffect::Flame, 255);
    bool menuPalette = true;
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
    host.color(0, 0, 0);
    GamepadLink::Parser parser;
    MenuSelection selection;
    ArcadeExitHold exitHold;
    EffectCycle effectCycle;
    ModelDemo modelDemo;
    RayDemo rayDemo;
    bool modelDemoOpen = false;
    bool rayDemoOpen = false;
    const int gameCount = installedGameCount();
    const char* titles[sizeof(games) / sizeof(games[0])];
    for (int i = 0; i < gameCount; ++i) titles[i] = games[i].title;
    uint32_t lastActivity = esp_timer_get_time() / 1000;
    uint32_t lastDraw = 0, lastUsbCommand = lastActivity;
    uint32_t lastFireStep = 0;
    int firePaletteBrightness = -1;
    uint32_t lastLaunchError = lastActivity - LaunchErrorMs;
    char command[2300];
    size_t used = 0;
    bool overflow = false;
    int scanStep = 0;
    bool scanPlaying = true, previousRowLeft = true, previousRowRight = true;
    uint32_t lastScanStep = 0;
    const auto advanceScan = [&](int steps, uint32_t now) {
        scanStep = (scanStep + steps + LauncherScreen::ScanSteps) % LauncherScreen::ScanSteps;
        lastScanStep = now;
        lastDraw = 0;
    };
    const auto startEffect = [&](int option, uint32_t now) {
        scanStep = 0;
        scanPlaying = true;
        lastScanStep = now;
        previousRowLeft = previousRowRight = true;
        if (modelDemoOpen) modelDemo.stop();
        if (rayDemoOpen) rayDemo.stop();
        modelDemoOpen = false;
        rayDemoOpen = false;
        if (option == int(VisualEffect::Models) + 1) {
            if (!modelDemo.start()) return false;
            modelDemoOpen = true;
        } else if (option == int(VisualEffect::RayScene) + 1) {
            if (!rayDemo.start()) return false;
            rayDemoOpen = true;
        }
        selection.showAnimation(gameCount, option);
        effectCycle.start(option, now, esp_random());
        effects.resetMorph();
        lastDraw = 0;
        printf("ARCADE: effect %s (%s)\n", effectCommand(effectCycle.effect()), effectCycle.random() ? "random" : "fixed");
        return true;
    };
    const auto handleGamepad = [&](uint32_t now) {
        const bool ready = host.ready(now);
        const auto s = host.input(now);
        const bool active = ready && (s.buttons || s.misc || s.dpad || s.l2 >= 256 || s.r2 >= 256
            || std::abs(s.lx) >= 160 || std::abs(s.ly) >= 160 || std::abs(s.rx) > 64 || std::abs(s.ry) > 128);
        if (active) lastActivity = now;

        const bool options = s.misc & 4;
        const int vertical = axis(s.ly, s.dpad, 1, 2);
        const int horizontal = axis(s.lx, s.dpad, 8, 4);
        const auto previousPage = selection.page();
        const auto action = selection.update(gameCount, ready, vertical,
            horizontal, s.buttons & 1, (s.buttons & 2) || options, !sdTransferBusy());
        if (exitHold.update(ready && options, now)) selection.showGames();
        if (previousPage != selection.page()) {
            lastDraw = 0;
            if (previousPage == MenuSelection::Page::Animation) puts("ARCADE: effect closed by gamepad");
        }
        if (action == MenuSelection::Action::LaunchGame) {
            requestLaunch(games[selection.game()].game, selection.demo());
            lastLaunchError = now;
        } else if (action == MenuSelection::Action::StartEffect) {
            startEffect(selection.effectOption(), now);
        } else if (selection.page() == MenuSelection::Page::Animation &&
                   effectCycle.effect() == VisualEffect::Hub75Scan) {
            if (!ready) return;
            if (action == MenuSelection::Action::AnimationUp) {
                scanPlaying = !scanPlaying;
                advanceScan(0, now);
            }
            if (action == MenuSelection::Action::AnimationLeft ||
                action == MenuSelection::Action::AnimationRight) {
                scanPlaying = false;
                advanceScan(action == MenuSelection::Action::AnimationLeft ? -1 : 1, now);
            }
            const bool rowLeft = s.buttons & (1u << 4);
            const bool rowRight = s.buttons & (1u << 5);
            if ((rowLeft && !previousRowLeft) || (rowRight && !previousRowRight)) {
                scanPlaying = false;
                const int rowStart = scanStep % LauncherScreen::ScanStepsPerRow;
                advanceScan((rowRight ? LauncherScreen::ScanStepsPerRow : -LauncherScreen::ScanStepsPerRow)
                            - rowStart, now);
            }
            previousRowLeft = rowLeft;
            previousRowRight = rowRight;
        } else if (selection.page() == MenuSelection::Page::Animation && modelDemoOpen) {
            if (action == MenuSelection::Action::AnimationUp) modelDemo.togglePoints();
            if (action == MenuSelection::Action::AnimationLeft || action == MenuSelection::Action::AnimationRight)
                modelDemo.next(action == MenuSelection::Action::AnimationLeft ? -1 : 1, effectCycle.age(now));
        } else if (selection.page() == MenuSelection::Page::Animation && effectCycle.effect() == VisualEffect::Morph) {
            effects.rotateMorph(ready ? s.rx : 0, ready ? s.ry : 0, effectCycle.age(now));
            if (action == MenuSelection::Action::AnimationLeft || action == MenuSelection::Action::AnimationRight) {
                effects.stepMorph(action == MenuSelection::Action::AnimationLeft ? -1 : 1,
                                  effectCycle.age(now), effectCycle.sequenceSeed());
            } else if (action == MenuSelection::Action::AnimationUp) {
                effects.resumeMorph(effectCycle.age(now));
            }
        }
    };
    printf("ARCADE: launcher ready, SD=%u, default Doom demos after 30 s\n", card);

    while (true) {
        uint32_t now = esp_timer_get_time() / 1000;
        uint8_t bytes[512];
        int n = uart_read_bytes(UART_NUM_1, bytes, sizeof(bytes), 0);
        GamepadLink::Frame frame;
        for (int i = 0; i < n; ++i) {
            if (!parser.feed(bytes[i], frame)) continue;
            host.receive(frame, now);
            // Preserve a tap whose press and release arrived during the same draw.
            if (frame.type == GamepadLink::State) handleGamepad(now);
        }
        if (host.poll(now, frame)) {
            uint8_t out[GamepadLink::kMaxWire];
            size_t size = GamepadLink::encode(frame, out, sizeof(out));
            uart_write_bytes(UART_NUM_1, out, size);
        }
        handleGamepad(now);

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
                    } else if (!strncmp(command, "EFFECT ", 7) && !sdTransferBusy()) {
                        const char* name = command + 7;
                        const int option = parseEffect(name);
                        if (!strcmp(name, "menu")) {
                            selection.showEffects(gameCount);
                            lastDraw = 0;
                            puts("FILE OK effects");
                        } else if (option >= 0) {
                            puts(startEffect(option, esp_timer_get_time() / 1000) ? "FILE OK effect" : "FILE ERROR model_data");
                        } else {
                            puts("FILE ERROR effect");
                        }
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
        const auto page = selection.page();
        if (modelDemoOpen && page != MenuSelection::Page::Animation) {
            modelDemo.stop();
            modelDemoOpen = false;
        }
        if (rayDemoOpen && page != MenuSelection::Page::Animation) {
            rayDemo.stop();
            rayDemoOpen = false;
        }
        if (page == MenuSelection::Page::Games && elapsed >= IdleDemoMs) {
            puts("ARCADE: idle -> Doom demos");
            requestLaunch(ArcadeBoot::Game::Doom, true);
            lastLaunchError = lastActivity = now;
            elapsed = 0;
        }
        if (page == MenuSelection::Page::Animation && effectCycle.update(now)) {
            effects.resetMorph();
            printf("ARCADE: effect %s (random)\n", effectCommand(effectCycle.effect()));
        }
        const bool scan = page == MenuSelection::Page::Animation && effectCycle.effect() == VisualEffect::Hub75Scan;
        if (scan && scanPlaying && now - lastScanStep >= uint32_t(LauncherScreen::scanHoldMs(scanStep)))
            advanceScan(1, now);
        const bool fire = page == MenuSelection::Page::Animation && effectCycle.effect() == VisualEffect::Flame;
        constexpr uint32_t fireStepMs = 40;
        if (fire && (!lastFireStep || now - lastFireStep >= fireStepMs)) {
            lastFireStep = now;
            screen.advance();
        }
        if (!fire) lastFireStep = 0;
        if (!lastDraw || (!scan && uint32_t(now - lastDraw) >= (copying ? 160 : fire ? 20 : 40))) {
            lastDraw = now;
            if (page == MenuSelection::Page::Animation) {
                const auto effect = effectCycle.effect();
                const uint32_t age = effectCycle.age(now);
                const uint32_t seed = effectCycle.sequenceSeed();
                menuPalette = false;
                if (scan) {
                    LauncherScreen::drawHub75Scan(wire, palette, scanStep, scanPlaying);
                } else if (rayDemoOpen) {
                    rayDemo.draw(fireWire, firePalette);
                    firePaletteBrightness = -1;
                } else if (modelDemoOpen) {
                    modelDemo.draw(wire, palette, age);
                } else if (fire) {
                    const uint8_t brightness = effectCycle.brightness(now);
                    if (firePaletteBrightness != brightness) {
                        LauncherScreen::fillFirePalette(firePalette, brightness);
                        firePaletteBrightness = brightness;
                    }
                    screen.drawFire1024(fireWire, now - lastFireStep, fireStepMs);
                } else {
                    effects.fillPalette(palette, effect, effectCycle.brightness(now), age, seed);
                    effects.draw(wire, effect, age, seed);
                }
            } else {
                if (!menuPalette) effects.fillPalette(palette, VisualEffect::Flame, 255);
                menuPalette = true;
                screen.advance();
                if (page == MenuSelection::Page::Effects) {
                    screen.drawEffects(wire, selection.effectOption(), copying);
                } else {
                    auto status = LauncherScreen::Status::Ready;
                    if (copying) status = LauncherScreen::Status::Copying;
                    else if (uint32_t(now - lastLaunchError) < LaunchErrorMs) status = LauncherScreen::Status::LaunchFailed;
                    else if (!card) status = LauncherScreen::Status::NoCard;
                    screen.draw(wire, titles, gameCount, selection.game(), selection.demo(),
                                (IdleDemoMs - elapsed + 999) / 1000, status);
                }
            }
            uint32_t changed;
            const bool drawn = fire || rayDemoOpen
                ? panel->drawIndexedFrame1024(fireWire, WireWidth, WireHeight, firePalette, fireScratch, xMap, yMap,
                                              changed)
                : panel->drawIndexedFrameRgb101010(wire, WireWidth, WireHeight, palette, xMap, yMap, changed);
            if (!drawn)
                abort();
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}
