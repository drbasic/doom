#include <cassert>
#include <cstdio>
#include "portrait_panel_layout.h"

inline int threePanelWireIndex(int x, int y) {
    return portraitPanelWireIndex(x, y, 3, 1);
}

int main() {
    bool visited[384 * 64] = {};
    // The first physical panel shows the middle tile, rotated clockwise.
    assert(threePanelWireIndex(64, 0) == 383);
    assert(threePanelWireIndex(127, 0) == 63 * 384 + 383);
    assert(threePanelWireIndex(64, 127) == 256);
    assert(threePanelWireIndex(127, 127) == 63 * 384 + 256);
    assert(threePanelWireIndex(0, 127) == 0);
    assert(threePanelWireIndex(191, 0) == 63 * 384 + 255);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 192; ++x) {
            const int index = threePanelWireIndex(x, y);
            assert(index >= 0 && index < 384 * 64);
            assert(!visited[index]);
            visited[index] = true;
            const int slot = index % 384 / 128;
            assert(slot == (x < 64 ? 0 : (x < 128 ? 2 : 1)));
        }
    for (bool pixel : visited) assert(pixel);
    // FPS at the portrait tile's top-right remains on the connected panel.
    for (int y = 0; y < 5; ++y)
        for (int x = 121; x < 128; ++x) {
            const int index = threePanelWireIndex(x, y);
            assert(index % 384 >= 379 && index % 384 < 384);
            assert(index / 384 >= 57 && index / 384 < 64);
        }
    bool pairVisited[256 * 64] = {};
    assert(portraitPanelWireIndex(64, 0, 2, 1) == 255);
    assert(portraitPanelWireIndex(127, 127, 2, 1) == 63 * 256 + 128);
    assert(portraitPanelWireIndex(0, 127, 2, 1) == 0);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) {
            const int index = portraitPanelWireIndex(x, y, 2, 1);
            assert(index >= 0 && index < 256 * 64);
            assert(!pairVisited[index]);
            pairVisited[index] = true;
            assert(index % 256 / 128 == x / 64);
        }
    for (bool pixel : pairVisited) assert(pixel);
    bool supersampledVisited[512 * 128] = {};
    for (int y = 0; y < 256; ++y)
        for (int x = 0; x < 256; ++x) {
            const int index = portraitPanelWireIndex(x, y, 2, 1, 2);
            assert(index >= 0 && index < 512 * 128);
            assert(!supersampledVisited[index]);
            supersampledVisited[index] = true;
            // Rotation and tile rearrangement preserve every 2x2 sample block.
            const int parent = (index / 512 / 2) * 256 + (index % 512 / 2);
            assert(parent == portraitPanelWireIndex(x / 2, y / 2, 2, 1));
        }
    for (bool pixel : supersampledVisited) assert(pixel);
    for (int y = 0; y < 5; ++y)
        for (int x = 121; x < 128; ++x) {
            const int index = portraitPanelWireIndex(x, y, 2, 1);
            assert(index % 256 >= 251 && index % 256 < 256);
            assert(index / 256 >= 57 && index / 256 < 64);
        }
    std::puts("Portrait layouts: all 24576/16384 pixels mapped once; selected tiles and FPS verified");
}
