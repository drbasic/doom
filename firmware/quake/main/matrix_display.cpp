#include <algorithm>
#include <cstdlib>
#include <cstring>
#include "esp_timer.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "matrix_hooks.h"
#include "portrait_panel_layout.h"

static MatrixPanel_I2S_DMA *panel;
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
    if (!panel->begin() || !panel->verifyIndexedFrame()) abort();
    panel->setBrightness8(255);
    wire = static_cast<uint8_t*>(heap_caps_calloc(384*64,sizeof(uint16_t),MALLOC_CAP_SPIRAM));
    if (!wire) abort();
    for (int x=0;x<384;++x) xMap[x]=x;
    for (int y=0;y<64;++y) yMap[y]=y;
    printf("QUAKE HUB75: 3 panels, 8 planes, refresh=%d Hz, 3D=192x128, UI=320x200\n",panel->calculated_refresh_rate);
}
extern "C" bool displayIsReady(void) { return panel != nullptr; }
extern "C" void matrixPresent(int) {
    uint16_t palette[256];
    const volatile uint16_t *srcPalette=matrixFramePalette();
    // Both the prepared console palette and engine palette have 256 entries.
    for(int i=0;i<256;++i) { uint16_t p=srcPalette[i];palette[i]=(p>>8)|(p<<8); }
    const bool world=matrixWorldView();
    for(int y=0;y<128;++y) {
        const uint8_t *src=matrixFrameLine(world ? y : y*200/128);
        for(int x=0;x<192;++x)
            wire[arcadePanelWireIndex(x,y)]=src[world ? x : x*320/192];
    }
    uint32_t changed;
    if(!panel->drawIndexedFrame(wire,384,64,palette,xMap,yMap,nullptr,false,changed)) abort();
}
extern "C" void matrixPhotoPresent(const uint16_t *image, const uint32_t *palette, uint8_t *scratch) {
    auto *indices = reinterpret_cast<uint16_t *>(wire);
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x < 192; ++x)
            indices[arcadePanelWireIndex(x, y)] = image[y * 192 + x];
    }
    uint32_t changed;
    if (!panel->drawIndexedFrame1024(indices, 384, 64, palette, scratch, xMap, yMap, changed)) abort();
}
// The SPI-specific display functions are unused by the matrix graphics path.
extern "C" void displaySetWindow(int,int) {}
extern "C" void displaySendPixels(const uint16_t*,size_t,bool) {}
extern "C" int displayWaitOne(void) { return 0; }
extern "C" void displayWaitAll(void) {}
