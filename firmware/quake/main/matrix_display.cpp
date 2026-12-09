#include <algorithm>
#include "arcade_log.h"
#include "arcade_log_network.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include "esp_timer.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "matrix_hooks.h"
#include "portrait_panel_layout.h"

static MatrixPanel_I2S_DMA *panel;
static std::atomic<bool> useMinimumPwm{true};
static std::atomic<uint32_t> colorNoticeMs;
extern "C" const uint8_t font8x8_basic[128][8];

extern "C" void matrixToggleColorCurve(void) {
    const bool enabled = !useMinimumPwm.load(std::memory_order_relaxed);
    useMinimumPwm.store(enabled, std::memory_order_relaxed);
    colorNoticeMs.store(esp_timer_get_time() / 1000, std::memory_order_release);
    ArcadeLog::print("QUAKE COLOR: %s\n", enabled ? "CIE+MIN" : "CIE1931");
}
extern "C" int matrixColorCurveNotice(void) {
    const uint32_t changed = colorNoticeMs.load(std::memory_order_acquire);
    const uint32_t now = esp_timer_get_time() / 1000;
    if (!changed || now - changed >= 2000) return 0;
    return useMinimumPwm.load(std::memory_order_relaxed) ? 1 : 2;
}

template <typename Index>
static void drawCurveNotice(Index *frame, const uint32_t *palette, int count, int bits) {
    const int notice = matrixColorCurveNotice();
    if (!notice) return;
    const unsigned mask = (1u << bits) - 1;
    unsigned low = 4 * mask, high = 0;
    Index black = 0, white = 0;
    for (int i = 0; i < count; ++i) {
        const uint32_t rgb = palette[i];
        const unsigned brightness = ((rgb >> (2 * bits)) & mask) +
            2 * ((rgb >> bits) & mask) + (rgb & mask);
        if (brightness < low) { low = brightness; black = i; }
        if (brightness > high) { high = brightness; white = i; }
    }
    const char *label = notice == 1 ? "CIE+MIN" : "CIE1931";
    for (int y = 0; y < 12; ++y) {
        for (int x = 0; x < 64; ++x) {
            const bool inside = y >= 2 && y < 10 && x >= 4 && x < 60;
            const int glyphX = x - 4;
            const bool set = inside && (font8x8_basic[unsigned(label[glyphX / 8])][y - 2] &
                                        (1u << (glyphX % 8)));
            frame[arcadePanelWireIndex(x, y)] = set ? white : black;
        }
    }
}
static uint8_t *wire;
static uint16_t xMap[384], yMap[64];
extern "C" void displayInit(void) {
    HUB75_I2S_CFG cfg(128, 64, 3);
    cfg.swap_red_blue_columns = kPortraitSwapRedBlueColumns;
    cfg.gpio = {4,5,6,7,15,16,18,8,3,42,9,40,2,41};
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_10M;
    cfg.clkphase = false; cfg.double_buff = false;
    cfg.setPixelColorDepthBits(8);
    cfg.exact_pwm = true;
    panel = new MatrixPanel_I2S_DMA(cfg);
    if (!panel->begin() || !panel->verifyIndexedFrame(true)) abort();
    panel->setBrightness8(255);
    wire = static_cast<uint8_t*>(heap_caps_calloc(384*64,sizeof(uint16_t),MALLOC_CAP_SPIRAM));
    if (!wire) abort();
    for (int x=0;x<384;++x) xMap[x]=x;
    for (int y=0;y<64;++y) yMap[y]=y;
    ArcadeLog::line("QUAKE COLOR: CIE+MIN");
    ArcadeLogNetwork::startGame("quake");
    ArcadeLog::print("QUAKE HUB75: 3 panels, RGB888 palette, 8 planes, refresh=%d Hz, 3D=192x128, UI=320x200\n",panel->calculated_refresh_rate);
}
extern "C" bool displayIsReady(void) { return panel != nullptr; }
extern "C" void matrixPresent(int) {
    panel->setIndexedCieMinimumPwm(useMinimumPwm.load(std::memory_order_relaxed));
    uint32_t palette[256];
    matrixCopyPaletteRgb888(palette);
    const bool world=matrixWorldView();
    for(int y=0;y<128;++y) {
        const uint8_t *src=matrixFrameLine(world ? y : y*200/128);
        for(int x=0;x<192;++x)
            wire[arcadePanelWireIndex(x,y)]=src[world ? x : x*320/192];
    }
    uint32_t changed;
    drawCurveNotice(wire, palette, 256, 8);
    if(!panel->drawIndexedFrameRgb888(wire,384,64,palette,xMap,yMap,changed)) abort();
}
extern "C" void matrixPhotoPresent(const uint16_t *image, const uint32_t *palette, uint8_t *scratch) {
    panel->setIndexedCieMinimumPwm(useMinimumPwm.load(std::memory_order_relaxed));
    auto *indices = reinterpret_cast<uint16_t *>(wire);
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x < 192; ++x)
            indices[arcadePanelWireIndex(x, y)] = image[y * 192 + x];
    }
    uint32_t changed;
    drawCurveNotice(indices, palette, 1024, 10);
    if (!panel->drawIndexedFrame1024(indices, 384, 64, palette, scratch, xMap, yMap, changed)) abort();
}
// The SPI-specific display functions are unused by the matrix graphics path.
extern "C" void displaySetWindow(int,int) {}
extern "C" void displaySendPixels(const uint16_t*,size_t,bool) {}
extern "C" int displayWaitOne(void) { return 0; }
extern "C" void displayWaitAll(void) {}
