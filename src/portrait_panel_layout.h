#pragma once

// The two downstream panels have their red and blue inputs reversed.
constexpr int kPortraitSwapRedBlueColumns = 2 * 128;

inline int portraitPanelSlotWireIndex(int wireX, int wireY, int panelCount, int slot, int scale) {
    const int tileHeight = 128 * scale;
    return wireY * (panelCount * tileHeight) + slot * tileHeight + wireX;
}

enum class PortraitChainOrder { LeftToRight, RightToLeft };

// The panel nearest the controller retains the last tile sent.
// On the installed panels portrait Y follows wire X and portrait X reverses wire Y.
inline int portraitPanelChainWireIndex(int x, int y, int panelCount, int scale = 1,
                                       PortraitChainOrder order = PortraitChainOrder::LeftToRight,
                                       int rotatedTile = -1) {
    const int tileWidth = 64 * scale;
    const int tile = x / tileWidth;
    const int slot = order == PortraitChainOrder::LeftToRight ? panelCount - 1 - tile : tile;
    const int localX = x % tileWidth;
    if (tile == rotatedTile)
        return portraitPanelSlotWireIndex(128 * scale - 1 - y, localX, panelCount, slot, scale);
    return portraitPanelSlotWireIndex(y, tileWidth - 1 - localX, panelCount, slot, scale);
}

inline int arcadePanelWireIndex(int x, int y, int scale = 1) {
    return portraitPanelChainWireIndex(x, y, 3, scale, PortraitChainOrder::RightToLeft, 2);
}

// Portrait 64x128 tiles form a horizontal canvas. The first physical HUB75
// panel retains the final 128 shifted columns. Send its selected tile last.
inline int portraitPanelWireIndex(int x, int y, int panelCount, int connectedTile, int scale = 1) {
    const int tileWidth = 64 * scale;
    const int tile = x / tileWidth;
    const int slot = tile == connectedTile ? panelCount - 1
                                           : tile - (tile > connectedTile ? 1 : 0);
    return portraitPanelSlotWireIndex(128 * scale - 1 - y, x % tileWidth, panelCount, slot, scale);
}
