#include <Arduino.h>
#include <DoomGlue.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <LittleFS.h>
#include <doomgeneric_fs.h>
#include <esp_heap_caps.h>
#include "portrait_panel_layout.h"
#include "smooth_sprite_storage.h"

extern "C" {
#include <doomgeneric.h>
#include <doomstat.h>
#include <g_game.h>
#include <d_main.h>
#include <r_interp.h>
#include <r_main.h>
#include <r_state.h>
#include <palette_esp32.h>
#include <r_smooth_imp.h>
extern doom_boolean advancedemo;
extern int demosequence;
}

#ifdef DOOM_IMP_SHOWCASE
#include "imp_showcase.h"
#endif

SET_LOOP_TASK_STACK_SIZE(24576);

namespace {
constexpr int kPanelWidth = 128;
#ifdef DOOM_STACKED_PANELS
constexpr int kChainLength = DOOM_STACKED_PANELS;
#elif defined(DOOM_PORTRAIT_PANELS)
constexpr int kChainLength = DOOM_PORTRAIT_PANELS;
inline int mapPortraitPixel(int x, int y, int scale = 1) {
    return portraitPanelWireIndex(x, y, kChainLength, DOOM_CONNECTED_TILE, scale);
}
#else
constexpr int kChainLength = 1;
#endif
constexpr int kWidth = kPanelWidth * kChainLength;
constexpr int kHeight = 64;
constexpr uint8_t kBrightness = 255;
#ifdef DOOM_RENDER_AB
bool supersampleEnabled = true;
#endif
#ifdef DOOM_RENDER_PROFILE
struct ProfileSample {
    uint32_t render = 0, rotate = 0, sample = 0, reduce = 0, pack = 0, dma = 0, palette = 0;
} latestProfile;
uint32_t presentedFrames = 0;
struct ProfileTotals {
    uint64_t render = 0, rotate = 0, sample = 0, reduce = 0, pack = 0, dma = 0, palette = 0, tick = 0;
    uint64_t intervals = 0;
    uint32_t frames = 0, intervalCount = 0, lastStart = 0;
} profileTotals;

void reportProfile() {
    const auto& p = profileTotals;
    if (p.frames) {
        const double divisor = p.frames * 1000.0;
        const uint64_t accounted = p.render + p.rotate + p.sample + p.reduce + p.pack + p.dma + p.palette;
        const double cpuMs = p.tick / divisor;
        const double frameMs = p.intervalCount ? p.intervals / (p.intervalCount * 1000.0) : cpuMs;
        Serial.printf("PROFILE x%d: n=%u, render=%.3f, rotate=%.3f, sample=%.3f, reduce=%.3f, "
                      "pack=%.3f, dma_write=%.3f, palette=%.3f, other=%.3f, "
                      "cpu=%.3f, frame=%.3f, wait=%.3f ms\n",
                      supersampleEnabled ? 2 : 1, p.frames,
                      p.render / divisor, p.rotate / divisor, p.sample / divisor, p.reduce / divisor,
                      p.pack / divisor, p.dma / divisor, p.palette / divisor,
                      p.tick >= accounted ? (p.tick - accounted) / divisor : 0.0,
                      cpuMs, frameMs, max(0.0, frameMs - cpuMs));
    }
    profileTotals = {};
}
#endif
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
        HUB75_I2S_CFG config(kPanelWidth, kHeight, kChainLength);
        config.gpio = {4, 5, 6, 7, 15, 16, 18, 8, 3, 42, 9, 40, 2, 41};
        config.i2sspeed = HUB75_I2S_CFG::HZ_10M;
        config.clkphase = false;
        config.driver = HUB75_I2S_CFG::SHIFTREG;
        config.double_buff = false;
#if defined(DOOM_PORTRAIT_PANELS) && DOOM_PORTRAIT_PANELS == 3
        config.setPixelColorDepthBits(6);
#endif
        Serial.printf("Before HUB75: internal free=%u, DMA free=%u, largest=%u\n",
                      heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                      heap_caps_get_free_size(MALLOC_CAP_DMA),
                      heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
        panel = new MatrixPanel_I2S_DMA(config);
        panel->setBrightness8(0);
        if (!panel->begin()) return false;
        if (!panel->verifyIndexedFrame()) {
            Serial.println("HUB75 bulk output differs from drawPixel");
            return false;
        }
        Serial.println("HUB75 bulk output verified: DMA words match drawPixel");
        Serial.printf("HUB75: %d panels, wire=%dx%d, depth=%u, refresh=%d Hz\n",
                      kChainLength, kWidth, kHeight, config.getPixelColorDepthBits(),
                      panel->calculated_refresh_rate);
#ifdef DOOM_PORTRAIT_PANELS
        wireFrame_ = static_cast<uint8_t*>(heap_caps_malloc(
#ifdef DOOM_RENDER_AB
            kWidth * kHeight * 4,
#else
            kWidth * kHeight,
#endif
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!wireFrame_) return false;
        for (int x = 0; x < kWidth; ++x) wireX_[x] = x;
        for (int y = 0; y < kHeight; ++y) wireY_[y] = y;
#endif
#ifdef DOOM_SUPERSAMPLE2X
        if (!panel->verifySupersampledFrame()) {
            Serial.println("HUB75 supersampling verification failed");
            return false;
        }
        Serial.println("HUB75 supersampling verified: colors and linear-light averaging");
#endif
#ifdef DOOM_STACKED_PANELS
        if (!panel->verifyStackedFrame()) return false;
        Serial.println("HUB75 stacked output verified: native, 2x2, colors and DMA control bits");
#endif
        panel->setBrightness8(kBrightness);
#if defined(DOOM_SUPERSAMPLE2X) || defined(DOOM_STACKED_PANELS)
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
        for (int i = 0; i < count; ++i) {
#ifdef DOOM_PORTRAIT_PANELS
            const int index = mapPortraitPixel(x + i, y);
#elif defined(DOOM_STACKED_PANELS)
            const int index = (y % 64) * kWidth + (y / 64) * 128 + x + i;
#else
            const int index = y * kWidth + x + i;
#endif
            const int wireX = index % kWidth, wireY = index / kWidth;
            const uint16_t color = rgb565[i];
            // Restore the overlay area even on unchanged game frames.
#ifdef DOOM_PORTRAIT_PANELS
            const bool overlay = wireX >= kWidth - 5 && wireY >=
#ifdef DOOM_RENDER_AB
                                 49;
#else
                                 57;
#endif
#else
            const bool overlay = wireX >= kWidth -
#ifdef DOOM_RENDER_AB
                                 15
#else
                                 7
#endif
                                 && wireY < 5;
#endif
            if (previousFrame_ && frameValid_ && previousFrame_[index] == color && !overlay) continue;
            panel->drawPixel(wireX, wireY, color);
            if (previousFrame_) previousFrame_[index] = color;
            ++updatedPixels_;
            frameChanged_ = true;
        }
    }

    bool writeIndexedFrame(const uint8_t* source, int sourceWidth, int sourceHeight,
                            const uint16_t* palette, const uint16_t* xMap,
                            const uint16_t* yMap) override {
        uint32_t changed = 0;
#ifdef DOOM_STACKED_PANELS
        uint32_t palette888[256];
        for (int i = 0; i < 256; ++i) palette888[i] = DG_PaletteColor888(i);
        if (!panel->drawStackedFrame(source, sourceWidth, sourceHeight, 1, palette888,
                                     previousLinear_, frameValid_, changed)) return false;
#else
#ifdef DOOM_PORTRAIT_PANELS
        if (sourceWidth != DOOM_PANEL_W || sourceHeight != DOOM_PANEL_H) return false;
        for (int y = 0; y < DOOM_PANEL_H; ++y)
            for (int x = 0; x < DOOM_PANEL_W; ++x)
                wireFrame_[mapPortraitPixel(x, y)] = source[y * sourceWidth + x];
        source = wireFrame_;
        sourceWidth = kWidth;
        sourceHeight = kHeight;
        xMap = wireX_;
        yMap = wireY_;
#endif
        if (!panel->drawIndexedFrame(source, sourceWidth, sourceHeight, palette,
                                    xMap, yMap, previousFrame_, frameValid_, changed)) return false;
#endif
        updatedPixels_ += changed;
        frameChanged_ = changed > 0;
        return true;
    }

    void endFrame() override {
#ifdef DOOM_RENDER_PROFILE
        latestProfile.render = R_LastRenderTimeUs;
        ++presentedFrames;
#endif
#ifdef DOOM_RENDER_AB
        if (gamestate == GS_LEVEL && lastRenderWidth_ != viewwidth) {
            Serial.printf("Render active: %dx%d, buffer pitch=%d\n",
                          viewwidth, viewheight, DOOMGENERIC_RESX);
            lastRenderWidth_ = viewwidth;
        }
#endif
        drawFps();
#ifdef DOOM_IMP_SHOWCASE
        drawOverlayGlyph(0b010110010010111, 1);
        drawOverlayGlyph(0b111001111100111, 65);
#endif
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
                          "pixels=%.0f%%, smooth=%u, PSRAM free=%u, sprite_cache=%u KiB, cache_miss=%u, cache_fail=%u\n",
                          frames_ * 1000.0f / (now - lastReport_),
                          uniqueFrames_ * 1000.0f / (now - lastReport_),
                          logicTics_ * 1000.0f / (now - lastReport_),
                          static_cast<int>(demoplayback), gametic,
                          outputTimeUs_ / (frames_ * 1000.0f),
                          updatedPixels_ * 100.0f / (frames_ * kWidth * kHeight),
                          smooth_imp_draw_count,
                          heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                          smooth_sprite_pack.used / 1024, smooth_sprite_pack.misses, smooth_sprite_pack.failures);
            frames_ = 0;
            uniqueFrames_ = 0;
            logicTics_ = 0;
            outputTimeUs_ = 0;
            updatedPixels_ = 0;
            lastReport_ = now;
        }
    }

    int width() const override { return DOOM_PANEL_W; }
    int height() const override { return DOOM_PANEL_H; }

    bool writeSupersampledFrame(const uint8_t* source, int width, int height,
                                 const uint32_t* palette) override {
        uint32_t changed = 0;
#ifdef DOOM_STACKED_PANELS
#ifdef DOOM_RENDER_AB
        const int scale = supersampleEnabled || gamestate != GS_LEVEL ? 2 : 1;
#else
        const int scale = 2;
#endif
        if (!panel->drawStackedFrame(source, width, height, scale, palette,
                                     previousLinear_, frameValid_, changed)) return false;
#ifdef DOOM_RENDER_PROFILE
        latestProfile.rotate = 0;
        latestProfile.sample = panel->frameTimings.sampleUs;
        latestProfile.reduce = panel->frameTimings.reduceUs;
        latestProfile.pack = panel->frameTimings.packUs;
        latestProfile.dma = panel->frameTimings.dmaUs;
        latestProfile.palette = panel->frameTimings.paletteUs;
#endif
#else
        if (!panel->drawSupersampledFrame(source, width, height, palette,
                                         previousLinear_, frameValid_, changed)) return false;
#endif
        updatedPixels_ += changed;
        frameChanged_ = changed > 0;
        return true;
    }

#ifdef DOOM_RENDER_AB
    void setSupersampling(bool enabled) {
        supersampleEnabled = enabled;
        frameValid_ = false;
        R_SetRenderDivisor(enabled ? 1 : 2);
        Serial.printf("Render: x%d, %dx%d -> 128x128, millis=%lu\n", enabled ? 2 : 1,
                      enabled ? 256 : 128, enabled ? 256 : 128,
                      static_cast<unsigned long>(millis()));
    }
#endif

    void promoteFrameCache() {
#if defined(DOOM_SUPERSAMPLE2X) || defined(DOOM_STACKED_PANELS)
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
#ifdef DOOM_PORTRAIT_PANELS
            drawOverlayGlyph(glyph, 57 + column * 4);
#else
            drawOverlayGlyph(glyph, kWidth - 7 + column * 4);
#endif
        }
#ifdef DOOM_RENDER_AB
#ifdef DOOM_PORTRAIT_PANELS
        constexpr int overlayWidth = 64;
#else
        constexpr int overlayWidth = kWidth;
#endif
        drawOverlayGlyph(0b000101010101000, overlayWidth - 15); // Multiplication sign.
        drawOverlayGlyph(digits[supersampleEnabled ? 2 : 1], overlayWidth - 11);
#endif
    }

    void drawOverlayGlyph(uint16_t glyph, int left) {
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 3; ++x)
                if (glyph & (1u << (14 - y * 3 - x))) {
#ifdef DOOM_PORTRAIT_PANELS
                    const int index = mapPortraitPixel(DOOM_CONNECTED_TILE * 64 + left + x, y);
                    panel->drawPixelRGB888(index % kWidth, index / kWidth, 128, 128, 128);
#else
                    panel->drawPixelRGB888(left + x, y, 128, 128, 128);
#endif
                }
    }

    bool fpsStarted_ = false;
    uint32_t fpsSampleMs_ = 0;
    uint32_t fpsSampleFrames_ = 0;
    unsigned fpsValue_ = 0;
#ifdef DOOM_RENDER_AB
    int lastRenderWidth_ = 0;
#endif
#ifdef DOOM_PORTRAIT_PANELS
    uint8_t* wireFrame_ = nullptr;
    uint16_t wireX_[kWidth];
    uint16_t wireY_[kHeight];
#endif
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
    SmoothSpriteStorage::begin();

#ifdef DOOM_IMP_SHOWCASE
    if (!ImpShowcase::begin()) fail("Preview init failed");
    display.promoteFrameCache();
    Serial.println("Imp showcase: left=original, right=interpolated, native size, 60 FPS");
    return;
#endif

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
#ifdef DOOM_RENDER_AB
    display.setSupersampling(true);
#endif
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
#ifdef DOOM_RENDER_AB
    static uint32_t lastSwitchMs = millis();
    const uint32_t switchNow = millis();
    if (switchNow - lastSwitchMs >= 10000) {
#ifdef DOOM_RENDER_PROFILE
        reportProfile();
#endif
        display.setSupersampling(!supersampleEnabled);
        lastSwitchMs = switchNow;
    }
#endif
#ifdef DOOM_RENDER_PROFILE
    const uint32_t beforeFrames = presentedFrames;
    const bool wasLevel = gamestate == GS_LEVEL;
    const int beforeEpisode = gameepisode, beforeMap = gamemap;
    const uint32_t tickStarted = micros();
#endif
#ifdef DOOM_IMP_SHOWCASE
    ImpShowcase::drawFrame();
#else
    doomgeneric_Tick();
#endif
#ifdef DOOM_RENDER_PROFILE
    const uint32_t tickElapsed = micros() - tickStarted;
    if (wasLevel && gamestate == GS_LEVEL && gameepisode == beforeEpisode && gamemap == beforeMap &&
        presentedFrames - beforeFrames == 1) {
        auto& p = profileTotals;
        p.render += latestProfile.render; p.rotate += latestProfile.rotate;
        p.sample += latestProfile.sample;
        p.reduce += latestProfile.reduce; p.pack += latestProfile.pack;
        p.dma += latestProfile.dma; p.palette += latestProfile.palette;
        p.tick += tickElapsed; ++p.frames;
        if (p.lastStart) { p.intervals += tickStarted - p.lastStart; ++p.intervalCount; }
        p.lastStart = tickStarted;
    } else profileTotals.lastStart = 0;
#endif
    nextFrameUs += frameIntervalUs;
    const uint32_t now = micros();
    if (static_cast<int32_t>(now - nextFrameUs) > static_cast<int32_t>(frameIntervalUs))
        nextFrameUs = now;  // Drop overdue render slots, never accelerate simulation.
    delay(1);  // Let the idle task run between engine frames.
}
