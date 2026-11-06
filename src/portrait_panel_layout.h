#pragma once

// Portrait 64x128 tiles form a horizontal canvas. The first physical HUB75
// panel retains the final 128 shifted columns. Send its selected tile last.
inline int portraitPanelWireIndex(int x, int y, int panelCount, int connectedTile, int scale = 1) {
    const int tileWidth = 64 * scale;
    const int tileHeight = 128 * scale;
    const int tile = x / tileWidth;
    const int slot = tile == connectedTile ? panelCount - 1
                                           : tile - (tile > connectedTile ? 1 : 0);
    return (x % tileWidth) * (panelCount * tileHeight) + slot * tileHeight + tileHeight - 1 - y;
}
