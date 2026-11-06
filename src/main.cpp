#include <Arduino.h>
#include <DoomGlue.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <LittleFS.h>
#include <doomgeneric_fs.h>
#include <esp_heap_caps.h>

extern "C" {
#include <doomgeneric.h>
#include <doomstat.h>
#include <g_game.h>
#include <d_main.h>
#include <r_interp.h>
extern doom_boolean advancedemo;
extern int demosequence;
}

SET_LOOP_TASK_STACK_SIZE(24576);

namespace {
constexpr int kWidth = 128;
constexpr int kHeight = 64;
constexpr uint8_t kBrightness = 255;
constexpr unsigned kMaxDemos = 16;
char demoPaths[kMaxDemos][14];
char demoNames[kMaxDemos][9];
const char* playlistNames[kMaxDemos];
unsigned demoCount = 0;

[[noreturn]] void fail(const char* message);

void loadPlaylist() {
    File file = LittleFS.open("/playlist.txt");
    while (file && file.available() && demoCount < kMaxDemos) {
        String path = file.readStringUntil('\n');
        path.trim();
        if (path.isEmpty() || path.startsWith("#")) continue;
        const int nameLength = path.length() - 5; // Leading slash and .lmp.
        if (!path.startsWith("/") || !path.endsWith(".lmp") ||
            nameLength < 1 || nameLength > 8 || path.indexOf('/', 1) >= 0 ||
            !LittleFS.exists(path)) fail("Invalid playlist");
        path.toCharArray(demoPaths[demoCount], sizeof(demoPaths[0]));
        path.substring(1, path.length() - 4).toCharArray(
            demoNames[demoCount], sizeof(demoNames[0]));
        playlistNames[demoCount] = demoNames[demoCount];
        ++demoCount;
    }
    if (!demoCount && LittleFS.exists("/ep1m1617.lmp")) {
        strcpy(demoPaths[0], "/ep1m1617.lmp");
        strcpy(demoNames[0], "ep1m1617");
        playlistNames[0] = demoNames[0];
        demoCount = 1;
    }
}
MatrixPanel_I2S_DMA* panel = nullptr;
int usbWrite(void*, const char* data, int length) {
    Serial.write(reinterpret_cast<const uint8_t*>(data), length);
    return length;
}

[[noreturn]] void fail(const char* message) {
    Serial.println(message);
    if (panel) {
        panel->clearScreen();
        panel->setTextColor(panel->color565(255, 0, 0));
        panel->setCursor(0, 8);
        panel->print(message);
    }
    while (true) delay(1000);
}

class Hub75Display final : public IDoomDisplay {
public:
    bool begin() override {
        HUB75_I2S_CFG config(kWidth, kHeight, 1);
        config.gpio = {4, 5, 6, 7, 15, 16, 18, 8, 3, 42, 9, 40, 2, 41};
        config.i2sspeed = HUB75_I2S_CFG::HZ_10M;
        config.clkphase = false;
        config.driver = HUB75_I2S_CFG::SHIFTREG;
        config.double_buff = false;
        panel = new MatrixPanel_I2S_DMA(config);
        panel->setBrightness8(0);
        if (!panel->begin()) return false;
        if (!panel->verifyIndexedFrame()) {
            Serial.println("HUB75 bulk output differs from drawPixel");
            return false;
        }
        Serial.println("HUB75 bulk output verified: DMA words match drawPixel");
#ifdef DOOM_SUPERSAMPLE2X
        if (!panel->verifySupersampledFrame()) {
            Serial.println("HUB75 supersampling verification failed");
            return false;
        }
        Serial.println("HUB75 supersampling verified: colors and linear-light averaging");
#endif
        panel->setBrightness8(kBrightness);
#ifdef DOOM_SUPERSAMPLE2X
        previousLinear_ = static_cast<uint32_t*>(heap_caps_malloc(
            kWidth * kHeight * sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
        previousFrame_ = static_cast<uint16_t*>(heap_caps_malloc(
            kWidth * kHeight * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!previousFrame_) Serial.println("Frame cache unavailable; using full redraw");
#endif
        panel->clearScreen();
        panel->setTextWrap(true);
        panel->setTextColor(panel->color565(255, 128, 0));
        panel->setCursor(10, 20);
        panel->print("DOOM loading...");
        return true;
    }

    void beginFrame() override {
        frameStartUs_ = micros();
        frameChanged_ = false;
    }

    void writeRow(int x, int y, const uint16_t* rgb565, int count) override {
        uint16_t* previous = previousFrame_ ? previousFrame_ + y * kWidth + x : nullptr;
        for (int i = 0; i < count; ++i) {
            const uint16_t color = rgb565[i];
            // Restore the overlay area even on unchanged game frames.
            if (previous && frameValid_ && previous[i] == color &&
                !(x + i >= kWidth - 7 && y < 5)) continue;
            panel->drawPixel(x + i, y, color);
            if (previous) previous[i] = color;
            ++updatedPixels_;
            frameChanged_ = true;
        }
    }

    bool writeIndexedFrame(const uint8_t* source, int sourceWidth, int sourceHeight,
                            const uint16_t* palette, const uint16_t* xMap,
                            const uint16_t* yMap) override {
        uint32_t changed = 0;
        if (!panel->drawIndexedFrame(source, sourceWidth, sourceHeight, palette,
                                    xMap, yMap, previousFrame_, frameValid_, changed)) return false;
        updatedPixels_ += changed;
        frameChanged_ = changed > 0;
        return true;
    }

    void endFrame() override {
        drawFps();
        outputTimeUs_ += micros() - frameStartUs_;
        frameValid_ = true;
        ++frames_;
        if (frameChanged_) ++uniqueFrames_;
        if (lastFrameTic_ >= 0 && gametic > lastFrameTic_)
            logicTics_ += gametic - lastFrameTic_;
        lastFrameTic_ = gametic;
        const uint32_t now = millis();
        if (now - lastReport_ >= 5000) {
            Serial.printf("DOOM: %.1f FPS, unique=%.1f FPS, logic=%.1f TPS, demo=%d, gametic=%d, output=%.2f ms, "
                          "pixels=%.0f%%, PSRAM free=%u\n",
                          frames_ * 1000.0f / (now - lastReport_),
                          uniqueFrames_ * 1000.0f / (now - lastReport_),
                          logicTics_ * 1000.0f / (now - lastReport_),
                          static_cast<int>(demoplayback), gametic,
                          outputTimeUs_ / (frames_ * 1000.0f),
                          updatedPixels_ * 100.0f / (frames_ * kWidth * kHeight),
                          heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
            frames_ = 0;
            uniqueFrames_ = 0;
            logicTics_ = 0;
            outputTimeUs_ = 0;
            updatedPixels_ = 0;
            lastReport_ = now;
        }
    }

    int width() const override { return kWidth; }
    int height() const override { return kHeight; }

    bool writeSupersampledFrame(const uint8_t* source, int width, int height,
                                 const uint32_t* palette) override {
        uint32_t changed = 0;
        if (!panel->drawSupersampledFrame(source, width, height, palette,
                                         previousLinear_, frameValid_, changed)) return false;
        updatedPixels_ += changed;
        frameChanged_ = changed > 0;
        return true;
    }

    void promoteFrameCache() {
#ifdef DOOM_SUPERSAMPLE2X
        constexpr size_t bytes = kWidth * kHeight * sizeof(uint32_t);
        constexpr size_t reserve = 32 * 1024;
        if (previousLinear_ && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) > bytes + reserve) {
            auto* faster = static_cast<uint32_t*>(heap_caps_malloc(
                bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
            if (faster) {
                if (frameValid_) memcpy(faster, previousLinear_, bytes);
                free(previousLinear_);
                previousLinear_ = faster;
                Serial.println("Supersample cache promoted to internal RAM");
            }
        }
#else
        constexpr size_t bytes = kWidth * kHeight * sizeof(uint16_t);
        constexpr size_t reserve = 32 * 1024;
        if (previousFrame_ && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) > bytes + reserve) {
            auto* faster = static_cast<uint16_t*>(heap_caps_malloc(
                bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
            if (faster) {
                if (frameValid_) memcpy(faster, previousFrame_, bytes);
                free(previousFrame_);
                previousFrame_ = faster;
                Serial.println("Frame cache promoted to internal RAM");
            }
        }
#endif
        Serial.printf("Internal RAM free: %u bytes\n", ESP.getFreeHeap());
    }

private:
    void drawFps() {
        // Physical panel pixels: keep this legible after 2x downsampling.
        static constexpr uint16_t digits[] = {
            0b111101101101111, 0b010110010010111,
            0b111001111100111, 0b111001111001111,
            0b101101111001001, 0b111100111001111,
            0b111100111101111, 0b111001001001001,
            0b111101111101111, 0b111101111001111,
        };
        const uint32_t now = millis();
        if (!fpsStarted_) { fpsStarted_ = true; fpsSampleMs_ = now; }
        ++fpsSampleFrames_;
        const uint32_t elapsed = now - fpsSampleMs_;
        if (elapsed >= 1000) {
            fpsValue_ = min(99u, (fpsSampleFrames_ * 1000u + elapsed / 2) / elapsed);
            fpsSampleFrames_ = 0;
            fpsSampleMs_ = now;
        }
        // Bulk output redraws the game underneath each frame. Paint only the
        // glyph pixels, keeping the background transparent and avoiding trails.
        for (int column = 0; column < 2; ++column) {
            if (column == 0 && fpsValue_ < 10) continue;
            const uint16_t glyph = digits[column == 0 ? fpsValue_ / 10 : fpsValue_ % 10];
            for (int y = 0; y < 5; ++y)
                for (int x = 0; x < 3; ++x)
                    if (glyph & (1u << (14 - y * 3 - x)))
                        panel->drawPixelRGB888(kWidth - 7 + column * 4 + x, y,
                                               128, 128, 128);
        }
    }

    bool fpsStarted_ = false;
    uint32_t fpsSampleMs_ = 0;
    uint32_t fpsSampleFrames_ = 0;
    unsigned fpsValue_ = 0;
    uint16_t* previousFrame_ = nullptr;
    uint32_t* previousLinear_ = nullptr;
    bool frameValid_ = false;
    bool frameChanged_ = false;
    uint32_t frameStartUs_ = 0;
    uint32_t outputTimeUs_ = 0;
    uint32_t updatedPixels_ = 0;
    uint32_t frames_ = 0;
    uint32_t uniqueFrames_ = 0;
    uint32_t logicTics_ = 0;
    int lastFrameTic_ = -1;
    uint32_t lastReport_ = 0;
};

Hub75Display display;
}  // namespace

void setup() {
    Serial.begin(115200);
    delay(1500);
    // Doom uses C stdio; route its diagnostics to the same USB port as Serial.
    FILE* console = funopen(nullptr, nullptr, usbWrite, nullptr, nullptr);
    if (console) {
        setvbuf(console, nullptr, _IONBF, 0);
        stdout = console;
        stderr = console;
    }
    Serial.printf("\nDOOM HUB75: render %dx%d, HUD off, brightness 100%%, flash=%u, PSRAM=%u\n",
                  DOOMGENERIC_RESX, DOOMGENERIC_RESY,
                  ESP.getFlashChipSize(), ESP.getPsramSize());
    if (!psramFound() || ESP.getFreePsram() < 7 * 1024 * 1024) {
        fail("PSRAM missing");
    }
    if (!display.begin()) fail("HUB75 init failed");
    // Never format automatically: a missing WAD needs uploadfs, not data loss.
    if (!LittleFS.begin(false, "/littlefs", kMaxDemos + 4)) fail("Upload LittleFS!");
    if (LittleFS.exists("/doom.wad")) loadPlaylist();
    const bool longDemo = LittleFS.exists("/doom.wad") && demoCount > 0;
    if (!longDemo && !LittleFS.exists("/doom1.wad")) fail("Missing doom1.wad");
    if (longDemo) {
        File iwad = LittleFS.open("/doom.wad");
        if (iwad.size() != 12408292) fail("Wrong Ultimate WAD");
    }

    DG_FS = &LittleFS;
    DG_Display = &display;
    DG_Input = nullptr;

    static char arg0[] = "doom";
    static char arg1[] = "-iwad";
    static char arg2[] = "/doom1.wad";
    static char arg3[] = "-nosound";
    static char arg4[] = "-mb";
    static char arg5[] = "6";
    static char fullWad[] = "/doom.wad";
    static char playDemo[] = "-playdemo";
    static char fileOption[] = "-file";
    static char* args[9 + kMaxDemos];
    args[0] = arg0; args[1] = arg1; args[2] = longDemo ? fullWad : arg2;
    args[3] = arg3; args[4] = arg4; args[5] = arg5;
    int argc = 6;
    if (longDemo) {
        if (demoCount > 1) {
            args[argc++] = fileOption;
            for (unsigned i = 1; i < demoCount; ++i) args[argc++] = demoPaths[i];
        }
        args[argc++] = playDemo;
        args[argc++] = demoPaths[0];
    }
    doomgeneric_Create(argc, args);
    display.promoteFrameCache();
    R_SetInterpolation(true);

    advancedemo = false;
    if (longDemo) {
        // -playdemo selected the first recording. Continue through the playlist
        // instead of quitting or returning to the built-in attract demos.
        singledemo = false;
        D_SetDemoPlaylist(playlistNames, demoCount);
        Serial.printf("Playing playlist: %u demos in a loop, first=%s\n",
                      demoCount, demoNames[0]);
    } else {
        demosequence = 1;
        static char demoName[] = "demo1";
        G_DeferedPlayDemo(demoName);
        Serial.println("Playing built-in DEMO1 attract sequence");
    }
    Serial.println("Interpolation on, target 60 FPS / 35 TPS");
#ifdef DOOM_VERIFY_DEMO
    // Development-only deterministic replay check. Run the actual game logic
    // without rendering or real-time pacing, until the playlist loops once.
    if (!longDemo) fail("Need long demo");
    nodrawers = true;
    singletics = true;
    unsigned visited[4] = {};
    int lastMap = -1;
    unsigned lastDemo = 0;
    bool routesOk = true;
    const uint32_t started = millis();
    // A generous bound covers 16 recordings of up to 90 minutes each.
    while (D_DemoLoopCount() < demoCount && gametic < 16 * 90 * 60 * 35) {
        const unsigned finished = D_DemoLoopCount();
        if (finished != lastDemo) {
            const unsigned episode = static_cast<unsigned>(demoNames[lastDemo][2] - '1');
            routesOk = routesOk && episode < 4 && visited[episode] == 0x1ff;
            Serial.printf("VERIFY: finished %s, route=%s\n", demoNames[lastDemo],
                          routesOk ? "PASS" : "FAIL");
            memset(visited, 0, sizeof(visited));
            lastMap = -1;
            lastDemo = finished;
        }
        if (gamestate == GS_LEVEL && gameepisode >= 1 && gameepisode <= 4 &&
            gamemap >= 1 && gamemap <= 9) {
            visited[gameepisode - 1] |= 1u << (gamemap - 1);
            const int map = gameepisode * 10 + gamemap;
            if (map != lastMap) {
                Serial.printf("VERIFY: demo=%u E%dM%d, gametic=%d, health=%d\n",
                              finished + 1, gameepisode, gamemap, gametic,
                              players[consoleplayer].health);
                lastMap = map;
            }
        }
        doomgeneric_Tick();
        if ((gametic & 31) == 0) delay(1);
    }
    const unsigned episode = static_cast<unsigned>(demoNames[lastDemo][2] - '1');
    routesOk = routesOk && episode < 4 && visited[episode] == 0x1ff;
    const uint32_t elapsed = millis() - started;
    while (true) {
        Serial.printf("VERIFY: %s, finished=%u/%u, gametic=%d, elapsed=%lu ms\n",
                      routesOk && D_DemoLoopCount() == demoCount ? "PASS" : "FAIL",
                      D_DemoLoopCount(), demoCount, gametic,
                      static_cast<unsigned long>(elapsed));
        delay(2000);
    }
#endif
}

void loop() {
    constexpr uint32_t frameIntervalUs = 1000000 / 60;
    static uint32_t nextFrameUs = micros();
    if (static_cast<int32_t>(micros() - nextFrameUs) < 0) {
        delay(1);
        return;
    }
    doomgeneric_Tick();
    nextFrameUs += frameIntervalUs;
    const uint32_t now = micros();
    if (static_cast<int32_t>(now - nextFrameUs) > static_cast<int32_t>(frameIntervalUs))
        nextFrameUs = now;  // Drop overdue render slots, never accelerate simulation.
    delay(1);  // Let the idle task run between engine frames.
}
