#include "arcade_log.h"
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
#include "hal/usb_serial_jtag_ll.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <gamepad_host.h>
#include <arcade_boot.h>
#include <idle_demo_timer.h>
#include "portrait_panel_layout.h"
#include "launcher_screen.h"
#include "c64_core.h"
#include "model_demo.h"
#include "ray_demo.h"
#include "menu_selection.h"
#include "sd_transfer.h"
#include "wifi_update.h"
#include "visual_effects.h"

namespace {

constexpr int WireWidth = 384, WireHeight = 64;
constexpr uint32_t IdleDemoMs = 30000, LaunchErrorMs = 2000;
uint8_t usbBytes[64];
uint16_t xMap[WireWidth], yMap[WireHeight];
uint32_t palette[256];

constexpr struct {
    ArcadeBoot::Game game;
    const char* title;
} games[] = {
    {ArcadeBoot::Game::Doom, "DOOM"},
    {ArcadeBoot::Game::Quake, "QUAKE"},
    {ArcadeBoot::Game::Stunts, "STUNTS"},
    {ArcadeBoot::Game::Nfs, "NFS TEST"},
    {ArcadeBoot::Game::Game1, "GAME 1"},
    {ArcadeBoot::Game::Game2, "GAME 2"},
    {ArcadeBoot::Game::Game3, "GAME 3"},
};

void logRenfsCrash() {
    nvs_handle_t store;
    if (nvs_open("renfs_diag", NVS_READONLY, &store) != ESP_OK) return;

    char value[64];
    size_t size = sizeof(value);
    if (nvs_get_str(store, "reset", value, &size) == ESP_OK && std::strcmp(value, "none") != 0) {
        ArcadeLog::print("ReNFS diagnostic reset: %s\n", value);
        for (const char* key : {"stage", "panic", "checkpoint"}) {
            size = sizeof(value);
            if (nvs_get_str(store, key, value, &size) == ESP_OK)
                ArcadeLog::print("ReNFS diagnostic %s: %s\n", key, value);
        }
    }
    nvs_close(store);
}

bool readC64Rom(const char* path, uint8_t* data, size_t size) {
    FILE* file = fopen(path, "rb");
    if (!file) return false;
    const bool exact = fread(data, 1, size, file) == size && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    return exact;
}

void* startC64() {
    auto* roms = static_cast<uint8_t*>(heap_caps_malloc(20480, MALLOC_CAP_SPIRAM));
    if (!roms) return nullptr;
    const bool loaded = readC64Rom("/sd/C64BASIC.ROM", roms, 8192) &&
        readC64Rom("/sd/C64KERN.ROM", roms + 8192, 8192) &&
        readC64Rom("/sd/C64CHAR.ROM", roms + 16384, 4096);
    auto* state = loaded ? heap_caps_aligned_alloc(64, arcadeC64StateSize(), MALLOC_CAP_SPIRAM) : nullptr;
    if (state) arcadeC64Init(state, roms, roms + 8192, roms + 16384);
    heap_caps_free(roms);
    if (!state) return nullptr;
    return state;
}

int axis(int stick, uint8_t dpad, uint8_t negative, uint8_t positive) {
    const bool less = (dpad & negative) || stick < -160;
    const bool more = (dpad & positive) || stick > 160;
    return int(more) - int(less);
}

void requestLaunch(ArcadeBoot::Game game, bool demo) {
    ArcadeLog::print("ARCADE: selecting %s %s\n", ArcadeBoot::label(game), demo ? "demo" : "play");
    ArcadeBoot::launch(game, demo);
    ArcadeLog::line("ARCADE: launch failed");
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
    ArcadeLog::init();
    WifiUpdate::checkLauncherBoot();
    logRenfsCrash();

    HUB75_I2S_CFG cfg(128, WireHeight, 3);
    cfg.gpio = {4, 5, 6, 7, 15, 16, 18, 8, 3, 42, 9, 40, 2, 41};
    cfg.swap_red_blue_columns = kPortraitSwapRedBlueColumns;
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_16M;
    cfg.clkphase = false;
    cfg.double_buff = false;
    cfg.setPixelColorDepthBits(10);
    cfg.exact_pwm = true;
    auto* panel = new MatrixPanel_I2S_DMA(cfg);
    panel->setBrightness8(0);
    if (!panel->begin()) abort();
    if (!panel->verifyIndexedFrame(true)) {
        ArcadeLog::line("ARCADE: RGB888 DMA verification failed");
        abort();
    }
    ArcadeLog::line("ARCADE: RGB888 DMA verified");
    panel->setIndexedCieMinimumPwm(true);
    ArcadeLog::line("ARCADE: effects 10-bit CIE+MIN, clock=16 MHz");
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
    const bool wifiReady = WifiUpdate::start(card);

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
    constexpr int GameSlots = sizeof(games) / sizeof(games[0]);
    ArcadeBoot::Game installed[GameSlots];
    const char* titles[GameSlots + 1];
    char extraTitles[3][9]{};
    int lodeRunnerIndex = 0, gameCount = 0;
    const auto refreshGames = [&]() {
        int count = 0;
        for (const auto& entry : games) {
            const auto* partition = ArcadeBoot::partition(ArcadeBoot::label(entry.game));
            esp_app_desc_t desc;
            if (!partition || esp_ota_get_partition_description(partition, &desc) != ESP_OK) continue;
            installed[count] = entry.game;
            const int extra = int(entry.game) - int(ArcadeBoot::Game::Game1);
            if (extra >= 0 && desc.project_name[0]) {
                std::snprintf(extraTitles[extra], sizeof(extraTitles[extra]), "%.8s", desc.project_name);
                titles[count++] = extraTitles[extra];
            } else {
                titles[count++] = entry.title;
            }
        }
        titles[count] = "LODE RUNNER";
        if (count != lodeRunnerIndex) selection = {};
        lodeRunnerIndex = count;
        gameCount = count + 1;
    };
    refreshGames();
    WifiUpdate::confirmLauncherBoot(wifiReady && card);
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
        ArcadeLog::print("ARCADE: effect %s (%s)\n", effectCommand(effectCycle.effect()), effectCycle.random() ? "random" : "fixed");
        return true;
    };
    void* c64 = nullptr;
    uint8_t* c64Program = nullptr;
    size_t c64ProgramSize = 0;
    constexpr uint32_t C64StepMs = 10;
    constexpr uint32_t C64FrameMs = 40;
    uint32_t c64LastStep = 0, c64LastFrame = 0, c64LastYield = 0, c64BootTime = 0;
    uint32_t c64ProfileStart = 0, c64EmulatedMs = 0, c64Frames = 0;
    int64_t c64StepUs = 0, c64DrawUs = 0;
    bool c64ExitArmed = false;
    const auto stopC64 = [&]() {
        heap_caps_free(c64Program);
        c64Program = nullptr;
        heap_caps_free(c64);
        c64 = nullptr;
        selection.showGames();
        menuPalette = false;
        lastDraw = 0;
        lastActivity = esp_timer_get_time() / 1000;
    };
    const auto startLodeRunner = [&](uint32_t now) {
        if (c64) return true;
        FILE* file = fopen("/sd/LODERUN.PRG", "rb");
        if (!file) {
            ArcadeLog::line("ARCADE: missing LODERUN.PRG");
            return false;
        }
        constexpr size_t maxSize = 0xa000 - 0x0801 + 2;
        c64Program = static_cast<uint8_t*>(heap_caps_malloc(maxSize + 1, MALLOC_CAP_SPIRAM));
        c64ProgramSize = c64Program ? fread(c64Program, 1, maxSize + 1, file) : 0;
        const bool valid = !ferror(file) && c64ProgramSize >= 3 && c64ProgramSize <= maxSize &&
            c64Program[0] == 1 && c64Program[1] == 8;
        fclose(file);
        if (valid) c64 = startC64();
        if (!c64) {
            stopC64();
            ArcadeLog::line("ARCADE: expected a BASIC-loadable LODERUN.PRG and C64BASIC/C64KERN/C64CHAR.ROM");
            return false;
        }
        if (modelDemoOpen) { modelDemo.stop(); modelDemoOpen = false; }
        if (rayDemoOpen) { rayDemo.stop(); rayDemoOpen = false; }
        c64LastStep = c64LastFrame = c64LastYield = c64ProfileStart = now;
        c64BootTime = c64EmulatedMs = c64Frames = 0;
        c64StepUs = c64DrawUs = 0;
        for (unsigned i = 0; i < 16; ++i) palette[i] = arcadeC64Color(i);
        c64ExitArmed = false;
        lastDraw = 0;
        ArcadeLog::line("ARCADE: starting original C64 program");
        return true;
    };
    bool updateBackArmed = false;
    const auto openUpdate = [&]() {
        if (c64 || sdTransferBusy()) return false;
        if (WifiUpdate::state() == WifiUpdate::State::Closed && !WifiUpdate::start(card)) return false;
        if (!WifiUpdate::resume(card)) return false;
        updateBackArmed = false;
        lastDraw = 0;
        return true;
    };
    const auto handleGamepad = [&](uint32_t now) {
        const bool ready = host.ready(now);
        const auto s = host.input(now);
        const bool active = ready && (s.buttons || s.misc || s.dpad || s.l2 >= 256 || s.r2 >= 256
            || std::abs(s.lx) >= 160 || std::abs(s.ly) >= 160 || std::abs(s.rx) > 64 || std::abs(s.ry) > 128);
        if (active) lastActivity = now;

        const bool options = s.misc & 4;
        const auto network = WifiUpdate::state();
        if (WifiUpdate::showsScreen(network)) {
            const bool back = ready && (options || (s.buttons & 2));
            if (ready && !back) updateBackArmed = true;
            if (back && updateBackArmed && WifiUpdate::monitor()) {
                refreshGames();
                lastActivity = now;
                lastDraw = 0;
            }
            return;
        }
        const int vertical = axis(s.ly, s.dpad, 1, 2);
        const int horizontal = axis(s.lx, s.dpad, 8, 4);
        if (c64) {
            if (ready && !options) c64ExitArmed = true;
            if (ready && options && c64ExitArmed) {
                stopC64();
                return;
            }
            const unsigned dir = (vertical < 0 ? 1u : vertical > 0 ? 2u : 0u) |
                (horizontal < 0 ? 4u : horizontal > 0 ? 8u : 0u);
            const unsigned keys = (s.buttons & 1 ? 1u : 0u) | (s.buttons & 2 ? 2u : 0u) |
                (s.buttons & 4 ? 4u : 0u) | (s.buttons & 8 ? 8u : 0u) | (s.misc & 2 ? 16u : 0u);
            arcadeC64Input(c64, dir, keys);
            return;
        }
        const auto previousPage = selection.page();
        const auto action = selection.update(gameCount, ready, vertical,
            horizontal, s.buttons & 1, (s.buttons & 2) || options, !sdTransferBusy());
        if (exitHold.update(ready && options, now)) selection.showGames();
        if (previousPage != selection.page()) {
            lastDraw = 0;
            if (previousPage == MenuSelection::Page::Animation) ArcadeLog::line("ARCADE: effect closed by gamepad");
        }
        if (action == MenuSelection::Action::LaunchGame) {
            if (selection.game() == lodeRunnerIndex) {
                if (!startLodeRunner(now)) lastLaunchError = now;
            } else {
                requestLaunch(installed[selection.game()], selection.demo());
                lastLaunchError = now;
            }
        } else if (action == MenuSelection::Action::OpenUpdate) {
            if (!openUpdate()) lastLaunchError = now;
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
    ArcadeLog::print("ARCADE: launcher ready, SD=%u, default Doom demos after 30 s\n", card);

    const auto dispatchCommand = [&](char* command, uint32_t now, bool fromUsb) {
        if (!strcmp(command, "MENU")) {
            if (WifiUpdate::showsScreen(WifiUpdate::state()) && !WifiUpdate::monitor()) {
                ArcadeLog::line("FILE ERROR wifi_update_active");
                return;
            }
            if (c64) stopC64();
            refreshGames();
            selection.showGames();
            lastDraw = 0;
            ArcadeLog::line("FILE OK menu");
        } else if (!strcmp(command, "PING")) {
            sdTransferCommand(command);
        } else if (!strcmp(command, "WIFI UPDATE STOP")) {
            const bool stopped = WifiUpdate::monitor();
            if (stopped) { refreshGames(); lastDraw = 0; }
            ArcadeLog::line(stopped ? "FILE OK update" : "FILE ERROR wifi_update");
        } else if (!strcmp(command, "WIFI LOG MONITOR")) {
            const bool started = WifiUpdate::monitor();
            if (started) lastDraw = 0;
            ArcadeLog::line(started ? "FILE OK log" : "FILE ERROR wifi_update");
        } else if (WifiUpdate::showsScreen(WifiUpdate::state())) {
            ArcadeLog::line("FILE ERROR wifi_update_active");
        } else if (!strcmp(command, "WIFI UPDATE START")) {
            const bool opened = openUpdate();
            if (opened) selection.showGames();
            ArcadeLog::line(opened ? "FILE OK update" : "FILE ERROR wifi_update");
        } else if (!strcmp(command, "GAME loderunner play") && !sdTransferBusy()) {
            ArcadeLog::line(startLodeRunner(now) ? "FILE OK game" : "FILE ERROR loderunner_data");
        } else if (!strcmp(command, "GAME loderunner exit") && c64) {
            stopC64();
            ArcadeLog::line("FILE OK game");
        } else if (!strncmp(command, "GAME ", 5) && !sdTransferBusy()) {
            char game[16], mode[16];
            if (sscanf(command, "GAME %15s %15s", game, mode) == 2 &&
                (!strcmp(mode, "play") || !strcmp(mode, "demo"))) {
                for (int i = 0; i < lodeRunnerIndex; ++i)
                    if (!strcmp(game, ArcadeBoot::label(installed[i]))) {
                        requestLaunch(installed[i], !strcmp(mode, "demo"));
                        lastLaunchError = now;
                        break;
                    }
            }
            ArcadeLog::line("FILE ERROR game");
        } else if (!strncmp(command, "EFFECT ", 7) && !sdTransferBusy() && !c64) {
            const char* name = command + 7;
            const int option = parseEffect(name);
            if (!strcmp(name, "menu")) {
                selection.showEffects(gameCount);
                lastDraw = 0;
                ArcadeLog::line("FILE OK effects");
            } else if (option >= 0) {
                ArcadeLog::line(startEffect(option, esp_timer_get_time() / 1000) ? "FILE OK effect" : "FILE ERROR model_data");
            } else {
                ArcadeLog::line("FILE ERROR effect");
            }
        } else if (fromUsb) {
            sdTransferCommand(command);
        } else {
            ArcadeLog::line("FILE ERROR control");
        }
    };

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
        char remote[WifiUpdate::ControlSize];
        if (WifiUpdate::takeControl(remote)) {
            dispatchCommand(remote, now, false);
            lastActivity = esp_timer_get_time() / 1000;
        }

        n = usb_serial_jtag_ll_read_rxfifo(usbBytes, sizeof(usbBytes));
        for (int i = 0; i < n; ++i) {
            char c = usbBytes[i];
            if (c == '\n') {
                if (!overflow && used) {
                    command[used] = 0;
                    dispatchCommand(command, now, true);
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
        WifiUpdate::restartIfPending(now);
        const auto updateState = WifiUpdate::state();
        if (WifiUpdate::showsScreen(updateState)) {
            if (!lastDraw || now - lastDraw >= 100) {
                lastDraw = now;
                constexpr const char* labels[] = {"", "WAITING FOR PC", "RECEIVING", "CHECKING",
                                                  "WRITING FLASH", "VERIFIED", "UPDATE FAILED"};
                effects.fillPalette(palette, VisualEffect::Flame, 255);
                const unsigned progress = WifiUpdate::progress();
                LauncherScreen::drawWifiUpdate(wire, labels[static_cast<unsigned>(updateState)], progress);
                uint32_t changed;
                if (!panel->drawIndexedFrameRgb101010(wire, WireWidth, WireHeight, palette, xMap, yMap, changed))
                    abort();
            }
            vTaskDelay(pdMS_TO_TICKS(1));
            continue;
        }
        const bool copying = sdTransferBusy();
        if (c64) {
            if (now - c64LastStep >= C64StepMs) {
                // Keep short steps so input and housekeeping run even under load.
                // Drop stale time after a long stall rather than accumulating an unbounded backlog.
                if (now - c64LastStep > 100) c64LastStep = now - 100;
                c64LastStep += C64StepMs;
                const auto stepStarted = esp_timer_get_time();
                arcadeC64Step(c64, C64StepMs * 1000);
                c64StepUs += esp_timer_get_time() - stepStarted;
                c64EmulatedMs += C64StepMs;
                if (c64Program) {
                    c64BootTime += C64StepMs;
                    if (c64BootTime >= 2000) {
                        const bool loaded = arcadeC64LoadProgram(c64, c64Program, c64ProgramSize);
                        heap_caps_free(c64Program);
                        c64Program = nullptr;
                        if (!loaded) { stopC64(); lastLaunchError = now; continue; }
                        ArcadeLog::line("ARCADE: C64 PRG loaded");
                    }
                }
            }
            if (now - c64LastFrame >= C64FrameMs) {
                c64LastFrame = now;
                const auto drawStarted = esp_timer_get_time();
                int pitch;
                const auto* pixels = arcadeC64Pixels(c64, &pitch);
                constexpr int TileWidth = 64;
                constexpr int TileHeight = 128;
                constexpr int ImageHeight = 120;
                for (int x = 0; x < LauncherScreen::Width; ++x) {
                    const int tile = x / TileWidth;
                    const bool rotated = tile == 2;
                    auto* dest = wire + arcadePanelWireIndex(x, rotated ? TileHeight - 1 : 0);
                    const int sourceX = x * 320 / LauncherScreen::Width;
                    for (int wireX = 0; wireX < TileHeight; ++wireX) {
                        const int pictureY = (rotated ? TileHeight - 1 - wireX : wireX) - 4;
                        dest[wireX] = pictureY < 0 || pictureY >= ImageHeight ? 0 :
                            pixels[pictureY * 200 / ImageHeight * pitch + sourceX] & 15;
                    }
                }
                uint32_t changed;
                if (!panel->drawIndexedFrameRgb888(wire, WireWidth, WireHeight, palette, xMap, yMap, changed)) abort();
                c64DrawUs += esp_timer_get_time() - drawStarted;
                ++c64Frames;
            }
            if (now - c64ProfileStart >= 5000) {
                ArcadeLog::print("ARCADE: C64 %u%% real time, step %u us, display %u us, %u fps\n",
                    unsigned(c64EmulatedMs * 100 / (now - c64ProfileStart)),
                    unsigned(c64StepUs / (c64EmulatedMs / C64StepMs)),
                    unsigned(c64DrawUs / c64Frames), unsigned(c64Frames * 1000 / (now - c64ProfileStart)));
                c64ProfileStart = now;
                c64EmulatedMs = c64Frames = 0;
                c64StepUs = c64DrawUs = 0;
            }
            if (now - c64LastStep < C64StepMs || now - c64LastYield >= C64FrameMs) {
                c64LastYield = now;
                vTaskDelay(pdMS_TO_TICKS(1));
            }
            continue;
        }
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
            ArcadeLog::line("ARCADE: idle -> Doom demos");
            requestLaunch(ArcadeBoot::Game::Doom, true);
            lastLaunchError = lastActivity = now;
            elapsed = 0;
        }
        if (page == MenuSelection::Page::Animation && effectCycle.update(now)) {
            effects.resetMorph();
            ArcadeLog::print("ARCADE: effect %s (random)\n", effectCommand(effectCycle.effect()));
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
                                (elapsed < IdleDemoMs ? (IdleDemoMs - elapsed + 999) / 1000 : 0), status, host.batteryPercent(now));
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
