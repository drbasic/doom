#ifdef DOOM_WIFI_LOG
#include "arcade_log.h"
#include "arcade_log_network.h"
#define DOOM_LOGF(...) do { Serial.printf(__VA_ARGS__); ArcadeLog::record(__VA_ARGS__); } while (0)
#else
#define DOOM_LOGF(...) Serial.printf(__VA_ARGS__)
#endif
#include <Arduino.h>
#include <DoomGlue.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "game_storage.h"
#ifdef DOOM_MULTIGAME
#include <arcade_boot.h>
#endif
#include <doomgeneric_fs.h>
#include <esp_heap_caps.h>
#include "portrait_panel_layout.h"
#include "smooth_sprite_storage.h"
#if defined(DOOM_SUPERSAMPLE2X) && !defined(DOOM_STACKED_PANELS) && !defined(DOOM_PORTRAIT_PANELS)
#define DOOM_COMPOSED_OVERLAY 1
#endif
#if defined(DOOM_USB_DUALSENSE) || defined(DOOM_UART_DUALSENSE)
#define DOOM_GAMEPLAY_INPUT 1
#endif
#ifdef DOOM_BOARD_AUDIO
#include <DoomSound.h>
#include "board_audio.h"
#endif
#ifdef DOOM_USB_DUALSENSE
#include "dualsense_usb.h"
#endif
#ifdef DOOM_UART_DUALSENSE
#include "dualsense_uart.h"
#include "damage_haptics.h"
#include <idle_demo_timer.h>
#endif
#ifdef DOOM_DUAL_CORE_OUTPUT
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#if !defined(DOOM_SUPERSAMPLE2X) || defined(DOOM_RENDER_AB) || defined(DOOM_PORTRAIT_PANELS)
#error Dual-core output requires fixed supersampling without rotation
#endif
#endif

extern "C" {
#include <doomgeneric.h>
#ifdef DOOM_PSRAM_TABLES
#include <doom_psram_tables.h>
#endif
#include <doomstat.h>
#include <g_game.h>
#include <d_main.h>
#include <r_interp.h>
#include <r_main.h>
#include <r_state.h>
#include <palette_esp32.h>
#include <r_smooth_imp.h>
#ifdef DOOM_GAMEPLAY_INPUT
#include <m_controls.h>
#include <doomkeys.h>
#endif
#ifdef DOOM_UART_DUALSENSE
#include <m_menu.h>
#endif
#include <i_video.h>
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
#ifdef DOOM_PORTRAIT_RIGHT_TO_LEFT
    static_assert(kChainLength == 3, "The arcade layout uses three panels");
    return arcadePanelWireIndex(x, y, scale);
#else
    return portraitPanelWireIndex(x, y, kChainLength, DOOM_CONNECTED_TILE, scale);
#endif
}
#else
constexpr int kChainLength = 1;
#endif
constexpr int kWidth = kPanelWidth * kChainLength;
constexpr int kHeight = 64;
constexpr uint8_t kBrightness = 255;
#ifdef DOOM_HUB75_DMA_BENCH
uint32_t dmaSampleStarted;
uint32_t dmaSampleFrames;

void pollDmaProbe(const MatrixPanel_I2S_DMA& display) {
    const uint32_t now = micros();
    const uint32_t elapsed = now - dmaSampleStarted;
    if (elapsed < 500000) return;
    const uint32_t frames = display.completedDmaFrames();
    if (demoplayback)
        DOOM_LOGF("HUB75 GDMA: %.2f scans/s, gametic=%d\n",
                      (frames - dmaSampleFrames) * 1000000.0 / elapsed, gametic);
    dmaSampleFrames = frames;
    dmaSampleStarted = now;
}
#endif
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
        DOOM_LOGF("PROFILE x%d: n=%u, render=%.3f, rotate=%.3f, sample=%.3f, reduce=%.3f, "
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
unsigned demoStart = 0;

[[noreturn]] void fail(const char* message);

void loadPlaylist() {
    File file = GameStorage::fs().open("/playlist.txt");
    while (file && file.available() && demoCount < kMaxDemos) {
        String path = file.readStringUntil('\n');
        path.trim();
        if (path.isEmpty() || path.startsWith("#")) continue;
        const int nameLength = path.length() - 5; // Leading slash and .lmp.
        if (!path.startsWith("/") || !path.endsWith(".lmp") ||
            nameLength < 1 || nameLength > 8 || path.indexOf('/', 1) >= 0 ||
            !GameStorage::fs().exists(path)) fail("Invalid playlist");
        path.toCharArray(demoPaths[demoCount], sizeof(demoPaths[0]));
        path.substring(1, path.length() - 4).toCharArray(
            demoNames[demoCount], sizeof(demoNames[0]));
        playlistNames[demoCount] = demoNames[demoCount];
        ++demoCount;
    }
    if (!demoCount && GameStorage::fs().exists("/ep1m1617.lmp")) {
        strcpy(demoPaths[0], "/ep1m1617.lmp");
        strcpy(demoNames[0], "ep1m1617");
        playlistNames[0] = demoNames[0];
        demoCount = 1;
    }
}
MatrixPanel_I2S_DMA* panel = nullptr;

#ifdef DOOM_PORTRAIT_PANELS
class PortraitText : public Adafruit_GFX {
public:
    PortraitText() : Adafruit_GFX(DOOM_VIEWPORT_W, DOOM_VIEWPORT_H) {}

    void drawPixel(int16_t x, int16_t y, uint16_t color) override {
        if (x < 0 || x >= width() || y < 0 || y >= height()) return;
        const int index = mapPortraitPixel(x, y);
        panel->drawPixel(index % kWidth, index / kWidth, color);
    }
};
#endif

void drawPanelText(const char* text, uint16_t color, int16_t x, int16_t y) {
#ifdef DOOM_PORTRAIT_PANELS
    PortraitText surface;
#else
    auto& surface = *panel;
#endif
    surface.setTextWrap(true);
    surface.setTextColor(color);
    surface.setCursor(x, y);
    surface.print(text);
}

int usbWrite(void*, const char* data, int length) {
#ifdef DOOM_WIFI_LOG
    if (length > 0) ArcadeLog::bytes(data, length);
#endif
    Serial.write(reinterpret_cast<const uint8_t*>(data), length);
    return length;
}

[[noreturn]] void fail(const char* message) {
    Serial.println(message);
    if (panel) {
        panel->clearScreen();
        drawPanelText(message, panel->color565(255, 0, 0), 0, 8);
    }
    while (true) delay(1000);
}

#if defined(DOOM_UART_DUALSENSE) && defined(DOOM_BOARD_AUDIO)
int volumeOverlayLevel = -1;
uint32_t volumeOverlayTime = 0;
#endif

struct FrameInfo {
    int tic = 0, episode = 0, map = 0, demo = 0, renderCore = 0, kills = 0;
    int volume = -1;
    bool level = false, synchronous = false;
    uint32_t render = 0, copy = 0, wait = 0, smooth = 0, psram = 0;
    uint32_t cache = 0, misses = 0, failures = 0, cacheSlots = 0, cacheCapacity = 0, evictions = 0, reloads = 0;
    SmoothSpriteStorage::Timings assets;
    static FrameInfo capture() {
        FrameInfo info;
        info.tic = gametic; info.episode = gameepisode; info.map = gamemap;
        info.demo = demoplayback; info.level = gamestate == GS_LEVEL;
        info.kills = info.level ? players[displayplayer].killcount : 0;
#if defined(DOOM_UART_DUALSENSE) && defined(DOOM_BOARD_AUDIO)
        if (volumeOverlayLevel >= 0 && uint32_t(millis() - volumeOverlayTime) < 2000)
            info.volume = volumeOverlayLevel;
#endif
        info.renderCore = xPortGetCoreID();
        info.synchronous = DG_OutputSynchronous();
#ifdef DOOM_PIPELINE_PROFILE
        info.render = info.level ? R_LastRenderTimeUs : 0;
#endif
        info.smooth = smooth_imp_draw_count;
        info.psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        info.assets = SmoothSpriteStorage::timings();
        info.cacheSlots = smooth_sprite_pack.resident;
        info.cacheCapacity = smooth_sprite_pack.count;
        info.evictions = smooth_sprite_pack.evictions;
        info.reloads = smooth_sprite_pack.reloads;
        info.cache = smooth_sprite_pack.used / 1024;
        info.misses = smooth_sprite_pack.misses; info.failures = smooth_sprite_pack.failures;
        return info;
    }
};

class Hub75Display final : public IDoomDisplay {
public:
    bool begin() override {
        HUB75_I2S_CFG config(kPanelWidth, kHeight, kChainLength);
        config.gpio = {4, 5, 6, 7, 15, 16, 18, 8, 3, 42, 9, 40, 2, 41};
        config.i2sspeed = HUB75_I2S_CFG::HZ_10M;
        config.clkphase = false;
        config.driver = HUB75_I2S_CFG::SHIFTREG;
        config.double_buff = false;
#ifdef DOOM_PORTRAIT_RIGHT_TO_LEFT
        config.swap_red_blue_columns = kPortraitSwapRedBlueColumns;
#endif
#ifdef DOOM_DMA_COLOR_BITS
        config.setPixelColorDepthBits(DOOM_DMA_COLOR_BITS);
        config.exact_pwm = DOOM_DMA_COLOR_BITS == 8 && kPanelWidth * kChainLength >= 132;
#elif defined(DOOM_PORTRAIT_PANELS) && DOOM_PORTRAIT_PANELS == 3
        config.setPixelColorDepthBits(6);
#endif
        DOOM_LOGF("Before HUB75: internal free=%u, DMA free=%u, largest=%u\n",
                      heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                      heap_caps_get_free_size(MALLOC_CAP_DMA),
                      heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
        panel = new MatrixPanel_I2S_DMA(config);
        panel->setBrightness8(0);
        if (!panel->begin()) return false;
#ifdef DOOM_HUB75_DMA_BENCH
        DOOM_LOGF("After HUB75: internal free=%u, DMA free=%u, PSRAM free=%u\n",
                      heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                      heap_caps_get_free_size(MALLOC_CAP_DMA),
                      heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
#endif
        if (!panel->verifyIndexedFrame()) {
            Serial.println("HUB75 bulk output differs from drawPixel");
            return false;
        }
        Serial.println("HUB75 bulk output verified: DMA words match drawPixel");
        DOOM_LOGF("HUB75: %d panels, wire=%dx%d, depth=%u, refresh=%d Hz\n",
                      kChainLength, kWidth, kHeight, config.getPixelColorDepthBits(),
                      panel->calculated_refresh_rate);
#ifdef DOOM_PSRAM_TABLES
#ifdef SPIRAM_DMA_BUFFER
        const char* dmaMemory = "PSRAM";
#else
        const char* dmaMemory = "internal RAM";
#endif
        DOOM_LOGF("HUB75 DMA: %u bytes in %s, BCM transition=%d\n",
                      unsigned(kWidth * kHeight / 2 * config.getPixelColorDepthBits() * sizeof(uint16_t)),
                      dmaMemory, panel->getLsbMsbTransitionBit());
#endif
#ifdef DOOM_HUB75_DMA_BENCH
        dmaSampleStarted = micros();
        dmaSampleFrames = panel->completedDmaFrames();
#endif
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
#ifdef DOOM_COMPOSED_OVERLAY
        overlay_ = static_cast<uint32_t*>(heap_caps_calloc(kWidth * 5, sizeof(uint32_t),
                                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!overlay_) return false;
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
        const uint16_t loadingColor = panel->color565(255, 128, 0);
#ifdef DOOM_PORTRAIT_PANELS
        constexpr int centerX = DOOM_CONNECTED_TILE * 64 + 32;
        constexpr int centerY = DOOM_VIEWPORT_H / 2;
        drawPanelText("DOOM", loadingColor, centerX - 12, centerY - 11);
        drawPanelText("loading...", loadingColor, centerX - 30, centerY + 1);
#else
        drawPanelText("DOOM loading...", loadingColor, 10, 20);
#endif
        return true;
    }

    void beginFrame() override {
        frameInfo_ = FrameInfo::capture();
        frameStartUs_ = micros();
        frameChanged_ = false;
    }

#ifdef DOOM_DUAL_CORE_OUTPUT
    bool prepareOutputTask() {
        freeFrames_ = xQueueCreate(1, sizeof(FrameSlot*));
        readyFrames_ = xQueueCreate(1, sizeof(FrameSlot*));
        synchronousDone_ = xSemaphoreCreateBinary();
        if (!freeFrames_ || !readyFrames_ || !synchronousDone_) return false;
        frameSlots_[1].pixels = static_cast<uint8_t*>(heap_caps_malloc(
            DOOMGENERIC_RESX * DOOMGENERIC_RESY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!frameSlots_[1].pixels) return false;
        FrameSlot* available = &frameSlots_[1];
        xQueueSend(freeFrames_, &available, 0);
        const int renderCore = xPortGetCoreID(), outputCore = 1 - renderCore;
        DOOM_LOGF("Pipeline reserve: render core=%d, output core=%d, 2 render buffers x %u bytes, no frame copy, shared palette ID\n",
                      renderCore, outputCore, DOOMGENERIC_RESX * DOOMGENERIC_RESY);
        DOOM_LOGF("Before output task: internal=%u, largest=%u\n",
                      heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        if (xTaskCreatePinnedToCore(outputTask, "matrix-output", 10240, this, 1,
                                   &outputTask_, outputCore) != pdPASS) return false;
        return true;
    }

    void activateOutputTask() {
        frameSlots_[0].pixels = I_VideoBuffer;
        renderingSlot_ = &frameSlots_[0];
        pipelineActive_ = true;
        Serial.println("Pipeline active: render core=1, output core=0, buffer ownership swapping");
    }

    bool queueSupersampledFrame(const uint8_t* source, int width, int height,
                                const uint32_t* palette) override {
        if (!pipelineActive_) return false; // Startup frames still use the synchronous path.
        if (width != DOOMGENERIC_RESX || height != DOOMGENERIC_RESY) fail("Pipeline size");
        FrameSlot* slot = renderingSlot_;
        if (source != slot->pixels) fail("Render buffer bind");
        slot->info = FrameInfo::capture();
        slot->info.wait = previousWaitUs_;
        const unsigned sequence = submittedFrames_++;
        slot->verify = sequence < 8 || sequence % 120 == 0;
        if (slot->verify) slot->crc = payloadCRC(source, palette);
        slot->paletteIndex = DG_PaletteIndex();
        lastSubmittedBuffer_ = slot->pixels;
        // Ownership crosses the queue. Rendering may resume only in a free
        // buffer, after rebinding both the 2D target and renderer row pointers.
        const uint32_t waiting = micros();
        xQueueSend(readyFrames_, &slot, portMAX_DELAY);
        if (slot->info.synchronous) {
            // Wipes update one image incrementally and retain a pointer to it.
            // Return the same buffer only after the output task finishes.
            xSemaphoreTake(synchronousDone_, portMAX_DELAY);
        } else {
            xQueueReceive(freeFrames_, &renderingSlot_, portMAX_DELAY);
            I_SetRenderBuffer(renderingSlot_->pixels);
        }
        previousWaitUs_ = micros() - waiting;
        return true;
    }

    void restoreFrameForWipe(uint8_t* destination) override {
        // Transition-only copy. Both CPU accesses to the previous buffer are
        // reads; the producer owns the destination and no other renderer runs.
        if (lastSubmittedBuffer_ && destination != lastSubmittedBuffer_)
            memcpy(destination, lastSubmittedBuffer_, DOOMGENERIC_RESX * DOOMGENERIC_RESY);
    }
#endif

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
            const bool overlay = (wireX < 43 && wireY < 5) || wireX >= kWidth - 5 && wireY >=
#ifdef DOOM_RENDER_AB
                                 49;
#else
                                 57;
#endif
#else
            const bool overlay = (wireX < 43 && wireY < 5) || wireX >= kWidth -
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
            DOOM_LOGF("Render active: %dx%d, buffer pitch=%d\n",
                          viewwidth, viewheight, DOOMGENERIC_RESX);
            lastRenderWidth_ = viewwidth;
        }
#endif
        if (!overlayPrepared_) drawFps();
        overlayPrepared_ = false;
#ifdef DOOM_IMP_SHOWCASE
        drawOverlayGlyph(0b010110010010111, 1);
        drawOverlayGlyph(0b111001111100111, 65);
#endif
        outputTimeUs_ += micros() - frameStartUs_;
#ifdef DOOM_HUB75_DMA_BENCH
        pollDmaProbe(*panel);
#endif
        frameValid_ = true;
        ++frames_;
        if (frameChanged_) ++uniqueFrames_;
        if (lastFrameTic_ >= 0 && frameInfo_.tic > lastFrameTic_)
            logicTics_ += frameInfo_.tic - lastFrameTic_;
        lastFrameTic_ = frameInfo_.tic;
#ifdef DOOM_PIPELINE_PROFILE
        if (frameInfo_.level && !frameInfo_.synchronous) {
            if (pipelineTotals_.frames && (pipelineTotals_.episode != frameInfo_.episode || pipelineTotals_.map != frameInfo_.map))
                pipelineTotals_ = {};
            auto& p = pipelineTotals_;
            if (!p.frames) { p.assetStart = frameInfo_.assets; p.missesStart = frameInfo_.misses; }
            p.assetEnd = frameInfo_.assets; p.missesEnd = frameInfo_.misses;
            p.slots = frameInfo_.cacheSlots;
            p.maxRender = max(p.maxRender, frameInfo_.render);
            ++p.frames; p.episode = frameInfo_.episode; p.map = frameInfo_.map;
            p.render += frameInfo_.render; p.copy += frameInfo_.copy; p.wait += frameInfo_.wait;
            p.reduce += panel->frameTimings.reduceUs; p.pack += panel->frameTimings.packUs;
            p.dma += panel->frameTimings.dmaUs; p.palette += panel->frameTimings.paletteUs;
            p.output += micros() - frameStartUs_;
        }
#endif
        const uint32_t now = millis();
        if (now - lastReport_ >= 5000) {
            DOOM_LOGF("DOOM: %.1f FPS, unique=%.1f FPS, logic=%.1f TPS, demo=%d, gametic=%d, output=%.2f ms, "
                          "pixels=%.0f%%, smooth=%u, PSRAM free=%u, sprite_cache=%u KiB, cache_miss=%u, cache_fail=%u\n",
                          frames_ * 1000.0f / (now - lastReport_),
                          uniqueFrames_ * 1000.0f / (now - lastReport_),
                          logicTics_ * 1000.0f / (now - lastReport_),
                          frameInfo_.demo, frameInfo_.tic,
                          outputTimeUs_ / (frames_ * 1000.0f),
                          updatedPixels_ * 100.0f / (frames_ * kWidth * kHeight),
                          frameInfo_.smooth, frameInfo_.psram,
                          frameInfo_.cache, frameInfo_.misses, frameInfo_.failures);
#ifdef DOOM_PIPELINE_PROFILE
            const auto& p = pipelineTotals_;
            if (p.frames) {
                const double divisor = p.frames * 1000.0;
                DOOM_LOGF("PIPE: mode=%s, render_core=%d, output_core=%d, E%dM%d, n=%u, "
                              "render=%.3f, copy=%.3f, wait=%.3f, reduce=%.3f, pack=%.3f, dma=%.3f, palette=%.3f, output=%.3f ms, verified=%u\n",
#ifdef DOOM_DUAL_CORE_OUTPUT
                              pipelineActive_ ? "dual" : "startup",
#else
                              "single",
#endif
                              frameInfo_.renderCore, xPortGetCoreID(), p.episode, p.map, p.frames,
                              p.render/divisor, p.copy/divisor, p.wait/divisor, p.reduce/divisor,
                              p.pack/divisor, p.dma/divisor, p.palette/divisor, p.output/divisor,
#ifdef DOOM_DUAL_CORE_OUTPUT
                              verifiedFrames_
#else
                              0u
#endif
                              );
                DOOM_LOGF("ASSET: E%dM%d, render_max=%.1f ms, read=%.3f, inflate=%.3f, crc=%.3f ms/frame, loads=%u, slots=%u/%u, used=%u KiB, evictions=%u, reloads=%u\n",
                              p.episode, p.map, p.maxRender / 1000.0,
                              (p.assetEnd.readUs - p.assetStart.readUs) / divisor,
                              (p.assetEnd.inflateUs - p.assetStart.inflateUs) / divisor,
                              (p.assetEnd.crcUs - p.assetStart.crcUs) / divisor,
                              p.missesEnd - p.missesStart, p.slots, frameInfo_.cacheCapacity, frameInfo_.cache, frameInfo_.evictions, frameInfo_.reloads);
            }
            pipelineTotals_ = {};
#endif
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
#ifdef DOOM_COMPOSED_OVERLAY
        memset(overlay_, 0, kWidth * 5 * sizeof(uint32_t));
        composingOverlay_ = true;
        drawFps();
        composingOverlay_ = false;
        overlayPrepared_ = true;
        if (!panel->drawSupersampledFrame(source, width, height, palette,
                                         previousLinear_, frameValid_, changed, overlay_)) return false;
#else
        if (!panel->drawSupersampledFrame(source, width, height, palette,
                                         previousLinear_, frameValid_, changed)) return false;
#endif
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
        DOOM_LOGF("Render: x%d, %dx%d -> 128x128, millis=%lu\n", enabled ? 2 : 1,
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
        DOOM_LOGF("Internal RAM free: %u bytes\n", ESP.getFreeHeap());
    }

private:
    FrameInfo frameInfo_;
#ifdef DOOM_PIPELINE_PROFILE
    struct PipelineTotals {
        uint64_t render = 0, copy = 0, wait = 0, reduce = 0, pack = 0, dma = 0, palette = 0, output = 0;
        unsigned frames = 0;
        uint32_t maxRender = 0, missesStart = 0, missesEnd = 0, slots = 0;
        SmoothSpriteStorage::Timings assetStart, assetEnd;
        int episode = 0, map = 0;
    } pipelineTotals_;
#endif
#ifdef DOOM_DUAL_CORE_OUTPUT
    struct FrameSlot {
        uint8_t* pixels = nullptr;
        uint32_t paletteIndex = 0, crc = 0;
        FrameInfo info;
        bool verify = false;
    } frameSlots_[2];
    QueueHandle_t freeFrames_ = nullptr, readyFrames_ = nullptr;
    SemaphoreHandle_t synchronousDone_ = nullptr;
    FrameSlot* renderingSlot_ = nullptr;
    const uint8_t* lastSubmittedBuffer_ = nullptr;
    uint32_t previousWaitUs_ = 0;
    TaskHandle_t outputTask_ = nullptr;
    bool pipelineActive_ = false;
    uint32_t submittedFrames_ = 0, verifiedFrames_ = 0;
    static uint32_t payloadCRC(const uint8_t* source, const uint32_t* palette) {
        uint32_t crc = mz_crc32(0, source, DOOMGENERIC_RESX * DOOMGENERIC_RESY);
        return mz_crc32(crc, reinterpret_cast<const uint8_t*>(palette), 256 * sizeof(uint32_t));
    }
    static void outputTask(void* context) {
        auto& display = *static_cast<Hub75Display*>(context);
        while (true) {
            FrameSlot* slot = nullptr;
            xQueueReceive(display.readyFrames_, &slot, portMAX_DELAY);
            const uint32_t* palette = DG_PaletteRGB(slot->paletteIndex);
            if (!palette) fail("Palette index");
            if (slot->verify && payloadCRC(slot->pixels, palette) != slot->crc) fail("Frame CRC before");
            display.frameInfo_ = slot->info;
            display.frameStartUs_ = micros();
            display.frameChanged_ = false;
            if (!display.writeSupersampledFrame(slot->pixels, DOOMGENERIC_RESX, DOOMGENERIC_RESY, palette))
                fail("Pipeline output");
            if (slot->verify) {
                if (payloadCRC(slot->pixels, palette) != slot->crc) fail("Frame CRC after");
                ++display.verifiedFrames_;
            }
            display.endFrame();
            if (slot->info.synchronous) xSemaphoreGive(display.synchronousDone_);
            else xQueueSend(display.freeFrames_, &slot, portMAX_DELAY);
        }
    }
#endif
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
#ifdef DOOM_PORTRAIT_RIGHT_TO_LEFT
        if (fpsValue_ >= 10) drawOverlayGlyph(digits[fpsValue_ / 10], 1);
        drawOverlayGlyph(digits[fpsValue_ % 10], fpsValue_ >= 10 ? 5 : 1);
#else
        for (int column = 0; column < 2; ++column) {
            if (column == 0 && fpsValue_ < 10) continue;
            const uint16_t glyph = digits[column == 0 ? fpsValue_ / 10 : fpsValue_ % 10];
#ifdef DOOM_PORTRAIT_PANELS
            drawOverlayGlyph(glyph, 57 + column * 4);
#else
            drawOverlayGlyph(glyph,
#ifdef DOOM_STACKED_PANELS
                             kPanelWidth - 7 + column * 4);
#else
                             kWidth - 7 + column * 4);
#endif
#endif
        }
#endif
        if (frameInfo_.level) {
            char kills[12];
            snprintf(kills, sizeof(kills), "%d", max(0, frameInfo_.kills));
#ifdef DOOM_PORTRAIT_RIGHT_TO_LEFT
            const int killLeft = DOOM_VIEWPORT_W - static_cast<int>(strlen(kills)) * 4;
#else
            const int killLeft = 0;
#endif
            for (int i = 0; kills[i]; ++i)
                drawOverlayGlyph(digits[kills[i] - '0'], killLeft + i * 4, 255, 0, 0);
        }
#if defined(DOOM_UART_DUALSENSE) && defined(DOOM_BOARD_AUDIO)
        if (frameInfo_.volume >= 0) {
#ifdef DOOM_PORTRAIT_RIGHT_TO_LEFT
            constexpr int volumeOrigin = DOOM_CONNECTED_TILE * 64;
#else
            constexpr int volumeOrigin = 0;
#endif
            drawOverlayGlyph(0b101101101101010, volumeOrigin + 16, 180, 180, 180); // V
            for (int x = 0; x < 20; ++x)
                for (int y = 1; y < 4; ++y) {
                    const uint8_t value = x < frameInfo_.volume ? 160 : 12;
                    overlayPixel(volumeOrigin + 21 + x, y, value, value, value);
                }
        }
#endif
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

    void drawOverlayGlyph(uint16_t glyph, int left, uint8_t red = 128,
                          uint8_t green = 128, uint8_t blue = 128) {
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 3; ++x)
                if (glyph & (1u << (14 - y * 3 - x))) {
                    overlayPixel(left + x, y, red, green, blue);
                }
    }

    void overlayPixel(int x, int y, uint8_t red, uint8_t green, uint8_t blue) {
#ifdef DOOM_COMPOSED_OVERLAY
        if (composingOverlay_) {
            if (x >= 0 && x < kWidth && y >= 0 && y < 5)
                overlay_[y * kWidth + x] = 0x01000000u | (uint32_t(red) << 16) | (uint32_t(green) << 8) | blue;
            return;
        }
#endif
#ifdef DOOM_PORTRAIT_PANELS
#ifndef DOOM_PORTRAIT_RIGHT_TO_LEFT
        x += DOOM_CONNECTED_TILE * 64;
#endif
        const int index = mapPortraitPixel(x, y);
        panel->drawPixelRGB888(index % kWidth, index / kWidth, red, green, blue);
#else
                    panel->drawPixelRGB888(x, y, red, green, blue);
#endif
    }

    bool overlayPrepared_ = false;
#ifdef DOOM_COMPOSED_OVERLAY
    uint32_t* overlay_ = nullptr;
    bool composingOverlay_ = false;
#endif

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
#ifdef DOOM_BOARD_AUDIO
BoardAudio audio;
#endif
#ifdef DOOM_USB_DUALSENSE
DualSenseUsb controller;
#endif
#ifdef DOOM_UART_DUALSENSE
DualSenseUart controller;
DamageHaptics damageHaptics;
PickupHaptics pickupHaptics;
IdleDemoTimer idleDemoTimer;
bool bootIntoDemo = false;

void startDemoMode() {
    controller.rumble(0, 0, 0);
    damageHaptics.clear(); pickupHaptics.clear();
    M_ClearMenus();
    if (demoplayback) { singledemo = false; G_CheckDemoStatus(); }
    advancedemo = false;
    singledemo = false;
    if (demoCount) {
#ifdef DOOM_BENCH_FIXED_DEMO
        demoStart = 0;
#else
        demoStart = esp_random() % demoCount;
#endif
        for (unsigned i = 0; i < demoCount; ++i)
            playlistNames[i] = demoNames[(demoStart + i) % demoCount];
        D_SetDemoPlaylist(playlistNames, demoCount);
        G_DeferedPlayDemo(demoNames[demoStart]);
        DOOM_LOGF("DEMO MODE: playlist=%u first=%s\n", demoCount, demoNames[demoStart]);
    } else {
        D_ClearDemoPlaylist();
        D_StartTitle();
        Serial.println("DEMO MODE: built-in attract sequence");
    }
}

void playerDamaged(int healthLost, uint32_t relativeAngle, int directional) {
    if (!demoplayback) damageHaptics.hit(healthLost, relativeAngle, directional != 0);
}

void playerPickedUp() { if (!demoplayback) pickupHaptics.pickedUp(); }

int gamepadAnalogTurn() {
    return gamestate == GS_LEVEL && !demoplayback && !paused && !menuactive ? controller.analogTurn() : 0;
}

void updateGamepadFeedback() {
    static bool armed = false, damageFlash = false;
    static uint32_t damageTime = 0;
    const uint32_t now = millis();
#ifdef DOOM_BOARD_AUDIO
    static unsigned volumeLevel = kDefaultAudioVolume;
    if (volumeLevel != controller.volumeLevel()) {
        volumeLevel = controller.volumeLevel();
        audio.setVolume(volumeLevel);
        volumeOverlayLevel = volumeLevel; volumeOverlayTime = now;
        DOOM_LOGF("VOLUME: %u/20\n", volumeLevel);
    }
#endif
    if (gamestate != GS_LEVEL || demoplayback || paused || menuactive) {
        if (armed) controller.rumble(0, 0, 0);
        damageHaptics.clear();
        pickupHaptics.clear();
        armed = damageFlash = false;
        controller.color(0, 40, 160);
        return;
    }
    const auto& player = players[consoleplayer];
    armed = true;
    if (!controller.ready()) { damageHaptics.clear(); pickupHaptics.clear(); }
    const DamagePulse pulse = damageHaptics.poll(now);
    if (pulse.send) {
        controller.rumble(pulse.durationMs, pulse.weak, pulse.strong);
        damageFlash = true; damageTime = now;
        if (pulse.newHit)
            DOOM_LOGF("HIT: hp_lost=%u left=%u right=%u duration=%u ms\n",
                          pulse.damage, pulse.strong, pulse.weak, pulse.durationMs);
    }
    if (pickupHaptics.poll(now, controller.ready() && !pulse.send && !damageHaptics.active(now))) {
        controller.rumble(40, 35, 25);
        Serial.println("PICKUP: light rumble, 40 ms");
    }
    if (damageFlash && uint32_t(now - damageTime) >= 150) damageFlash = false;
    if (damageFlash || player.health <= 25) controller.color(160, 0, 0);
    else if (player.health <= 50) controller.color(140, 80, 0);
    else controller.color(0, 120, 0);
}
#endif
}  // namespace

void setup() {
#ifdef DOOM_MULTIGAME
    bootIntoDemo = ArcadeBoot::enterGame(ArcadeBoot::Game::Doom);
#endif
#ifndef DOOM_BOARD_AUDIO
    pinMode(11, OUTPUT);
    digitalWrite(11, LOW); // Keep the speaker amplifier disabled in silent modes.
#endif
    Serial.begin(115200);
#ifdef DOOM_WIFI_LOG
    ArcadeLog::init();
#endif
    delay(1500);
    // Route Doom's C stdio to Serial (UART0 in the USB host profile).
    FILE* console = funopen(nullptr, nullptr, usbWrite, nullptr, nullptr);
    if (console) {
        setvbuf(console, nullptr, _IONBF, 0);
        stdout = console;
        stderr = console;
    }
    DOOM_LOGF("\nDOOM HUB75: render %dx%d, HUD off, brightness 100%%, flash=%u, PSRAM=%u\n",
                  DOOMGENERIC_RESX, DOOMGENERIC_RESY,
                  ESP.getFlashChipSize(), ESP.getPsramSize());
    if (!psramFound() || ESP.getFreePsram() < 7 * 1024 * 1024) {
        fail("PSRAM missing");
    }
#ifdef DOOM_PSRAM_TABLES
    if (!D_ReserveExternalTables()) fail("PSRAM game tables");
    Serial.println("PSRAM tables: states, objects, tic history, projection reserved before HUB75");
#endif
    if (!display.begin()) fail("HUB75 init failed");
#ifdef DOOM_DUAL_CORE_OUTPUT
    if (!display.prepareOutputTask()) fail("Output task reserve");
#endif
#ifdef DOOM_BOARD_AUDIO
    // Reserve internal DMA buffers before the game fragments the heap.
    if (audio.begin(11025)) {
        DG_PCM = &audio;
        if (!DoomSound_ReserveMixer()) fail("Audio task reserve failed");
    }
    else Serial.println("AUDIO: codec init failed, continuing silently");
#endif
    // Never format automatically: a missing WAD needs uploadfs, not data loss.
#ifdef DOOM_WIFI_LOG
    ArcadeLogNetwork::startGame("doom");
#endif
    if (!GameStorage::begin(kMaxDemos + 4)) fail("Game storage missing");
#ifndef DOOM_GAMEPLAY_INPUT
    if (GameStorage::fs().exists("/doom.wad")) loadPlaylist();
    const bool longDemo = GameStorage::fs().exists("/doom.wad") && demoCount > 0;
    const bool fullGame = longDemo;
#else
    const bool longDemo = false;
    const bool fullGame = GameStorage::fs().exists("/doom.wad");
#ifdef DOOM_UART_DUALSENSE
    if (fullGame) loadPlaylist();
#endif
#endif
    if (longDemo) {
#if !defined(DOOM_VERIFY_DEMO) && !defined(DOOM_BENCH_FIXED_DEMO)
        demoStart = esp_random() % demoCount;
#endif
        for (unsigned i = 0; i < demoCount; ++i) playlistNames[i] = demoNames[(demoStart + i) % demoCount];
    }
    if (!fullGame && !GameStorage::fs().exists("/doom1.wad")) fail("Missing doom1.wad");
    if (fullGame) {
        File iwad = GameStorage::fs().open("/doom.wad");
        if (iwad.size() != 12408292) fail("Wrong Ultimate WAD");
    }

    DG_FS = &GameStorage::fs();
    DG_Display = &display;
    DG_Input = nullptr;
#ifdef DOOM_USB_DUALSENSE
    if (!controller.start()) fail("USB host init failed");
    DG_Input = &controller;
#endif
#ifdef DOOM_UART_DUALSENSE
    controller.begin();
    DG_Input = &controller;
    DG_Damage = playerDamaged;
    DG_AnalogTurn = gamepadAnalogTurn;
    DG_Pickup = playerPickedUp;
    DG_DemoMode = startDemoMode;
#endif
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
#ifndef DOOM_BOARD_AUDIO
    static char arg3[] = "-nosound";
#endif
    static char arg4[] = "-mb";
    static char arg5[] = "6";
    static char fullWad[] = "/doom.wad";
    static char playDemo[] = "-playdemo";
    static char fileOption[] = "-file";
    static char* args[12 + kMaxDemos];
    args[0] = arg0; args[1] = arg1;
#ifdef DOOM_GAMEPLAY_INPUT
    args[2] = fullGame ? fullWad : arg2;
#else
    args[2] = longDemo ? fullWad : arg2;
#endif
    int argc = 3;
#ifndef DOOM_BOARD_AUDIO
    args[argc++] = arg3;
#endif
    args[argc++] = arg4;
    args[argc++] = arg5;
#ifdef DOOM_GAMEPLAY_INPUT
    static char warp[] = "-warp";
    static char one[] = "1";
    args[argc++] = warp;
    args[argc++] = one;
    args[argc++] = one;
#endif
#ifdef DOOM_UART_DUALSENSE
    // Register external demo lumps without starting playback. They are then
    // available to the menu action and the unattended-start timer.
    if (demoCount) {
        args[argc++] = fileOption;
        for (unsigned i = 0; i < demoCount; ++i) args[argc++] = demoPaths[i];
    }
#endif
    if (longDemo) {
        if (demoCount > 1) {
            args[argc++] = fileOption;
            for (unsigned i = 0; i < demoCount; ++i) if (i != demoStart) args[argc++] = demoPaths[i];
        }
        args[argc++] = playDemo;
        args[argc++] = demoPaths[demoStart];
    }
    doomgeneric_Create(argc, args);
    display.promoteFrameCache();
    R_SetInterpolation(true);

    advancedemo = false;
#ifdef DOOM_GAMEPLAY_INPUT
    key_prevweapon = '[';
    key_nextweapon = ']';
    key_menu_confirm = KEY_ENTER;
    key_menu_abort = KEY_ESCAPE;
#ifdef DOOM_UART_DUALSENSE
    Serial.println("UART play: E1M1, skill 3; waiting for DualSense receiver");
#else
    Serial.println("USB play: E1M1, skill 3; waiting for DualSense input");
#endif
#else
    if (longDemo) {
        // -playdemo selected the first recording. Continue through the playlist
        // instead of quitting or returning to the built-in attract demos.
        singledemo = false;
        D_SetDemoPlaylist(playlistNames, demoCount);
        DOOM_LOGF("Playing playlist: %u demos in a loop, first=%s\n",
                      demoCount, demoNames[demoStart]);
    } else {
        demosequence = 1;
        static char demoName[] = "demo1";
        G_DeferedPlayDemo(demoName);
        Serial.println("Playing built-in DEMO1 attract sequence");
    }
#endif
    Serial.println("Interpolation on, target 60 FPS / 35 TPS");
#ifdef DOOM_DUAL_CORE_OUTPUT
    display.activateOutputTask();
#endif
#ifdef DOOM_RENDER_AB
    display.setSupersampling(true);
#endif
#ifdef DOOM_UART_DUALSENSE
    idleDemoTimer.start(millis());
    if (bootIntoDemo) startDemoMode();
    Serial.println("DEMO MODE: 30 s idle timeout; hold Options 2 s for game selection");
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
            DOOM_LOGF("VERIFY: finished %s, route=%s\n", demoNames[lastDemo],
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
                DOOM_LOGF("VERIFY: demo=%u E%dM%d, gametic=%d, health=%d\n",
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
        DOOM_LOGF("VERIFY: %s, finished=%u/%u, gametic=%d, elapsed=%lu ms\n",
                      routesOk && D_DemoLoopCount() == demoCount ? "PASS" : "FAIL",
                      D_DemoLoopCount(), demoCount, gametic,
                      static_cast<unsigned long>(elapsed));
        delay(2000);
    }
#endif
}

void loop() {
#ifdef DOOM_UART_DUALSENSE
    controller.service();
    if (idleDemoTimer.poll(millis(), controller.active(), demoplayback && !menuactive && !paused)) startDemoMode();
#endif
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
#ifdef DOOM_UART_DUALSENSE
    updateGamepadFeedback();
#endif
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
