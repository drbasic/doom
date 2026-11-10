#include "quakedef.h"
#include "graphics.h"
#include "matrix_hooks.h"
int matrix_world_rendered;
const uint8_t *matrixFrameLine(int y) {
    if (y < DRAW_BUFFER_HEIGHT) return displayData.displayFrameBuffer[0] + y * SCREEN_WIDTH;
    return (const uint8_t *)aux_buffer + (y - DRAW_BUFFER_HEIGHT) * SCREEN_WIDTH;
}
const volatile uint16_t *matrixFramePalette(void) { return displayData.pPalette; }
int matrixWorldView(void) { return matrix_world_rendered && key_dest == key_game && !_g->cl.intermission; }
int matrixInputInMenu(void) { return key_dest != key_game; }
