#include "quakedef.h"
#include "graphics.h"
#include "matrix_hooks.h"
#include "r_local.h"
#include "freertos/FreeRTOS.h"
int matrix_world_rendered;
const uint8_t *matrixFrameLine(int y) {
    if (y < DRAW_BUFFER_HEIGHT) return displayData.displayFrameBuffer[0] + y * SCREEN_WIDTH;
    return (const uint8_t *)aux_buffer + (y - DRAW_BUFFER_HEIGHT) * SCREEN_WIDTH;
}
static portMUX_TYPE paletteLock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t paletteRgb888[256];
static bool quakePaletteReady;

void matrixStorePaletteRgb888(const uint8_t *rgb) {
    portENTER_CRITICAL(&paletteLock);
    for (int i = 0; i < 256; ++i, rgb += 3)
        paletteRgb888[i] = ((uint32_t)rgb[0] << 16) | ((uint32_t)rgb[1] << 8) | rgb[2];
    quakePaletteReady = true;
    portEXIT_CRITICAL(&paletteLock);
}

void matrixCopyPaletteRgb888(uint32_t colors[256]) {
    portENTER_CRITICAL(&paletteLock);
    if (quakePaletteReady) {
        memcpy(colors, paletteRgb888, sizeof(paletteRgb888));
        portEXIT_CRITICAL(&paletteLock);
        return;
    }
    portEXIT_CRITICAL(&paletteLock);

    // Until Quake sets its palette, the port supplies a built-in RGB565 console palette.
    const volatile uint16_t *bootPalette = displayData.pPalette;
    for (int i = 0; i < 256; ++i) {
        const uint16_t swapped = bootPalette[i];
        const uint16_t value = (swapped >> 8) | (swapped << 8);
        const uint32_t r = (value >> 8) & 0xf8, g = (value >> 3) & 0xfc, b = (value << 3) & 0xf8;
        colors[i] = ((r | (r >> 5)) << 16) | ((g | (g >> 6)) << 8) | (b | (b >> 5));
    }
}
int matrixWorldView(void) { return matrix_world_rendered && key_dest == key_game && !_g->cl.intermission; }
int matrixInputInMenu(void) { return key_dest != key_game; }

int matrixPhotoCamera(float origin[3], float angles[3]) {
    if (!matrixWorldView() || !_g->cl.worldmodel || _g->cls.demoplayback ||
        _g->cl.maxclients > 1) return 0;
    entity_t *player = &cl_entities[_g->cl.viewentity];
    if (!getEntityModel(player)) return 0;

    vec3_t eye, target, heading, forward, right, up;
    VectorCopy(VEC(getEntityOrigins(player)), target);
    target[2] += 8;
    VectorCopy(_g->r_refdef.vieworg, eye);
    VectorCopy(eye, origin);
    VectorCopy(_g->r_refdef.viewangles, angles);
    VectorCopy(angles, heading);
    heading[PITCH] = heading[ROLL] = 0;
    AngleVectors(heading, forward, right, up);

    // Try behind the player first. Near a wall, look from the clearest side.
    static const float offsets[][2] = {{-86, 30}, {-86, -30}, {0, 84}, {0, -84}, {84, 0}};
    float best = -1;
    for (unsigned i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        vec3_t desired, candidate, fromTarget;
        VectorMA(eye, offsets[i][0], forward, desired);
        VectorMA(desired, offsets[i][1], right, desired);
        desired[2] += 18;
        const float clear = matrixPhotoTrace(eye, desired);
        VectorSubtract(desired, eye, candidate);
        VectorMA(eye, clear < 1 ? clear * 0.94f : clear, candidate, candidate);
        if (matrixPhotoTrace(candidate, target) < 1) continue;
        VectorSubtract(candidate, target, fromTarget);
        const float distance = DotProduct(fromTarget, fromTarget);
        if (distance <= best) continue;
        best = distance;
        VectorCopy(candidate, origin);
        if (distance >= 65 * 65) break;
    }
    if (best >= 0) {
        vec3_t look;
        VectorSubtract(target, origin, look);
        angles[YAW] = atan2f(look[1], look[0]) * (180.f / M_PI);
        angles[PITCH] = -atan2f(look[2], hypotf(look[0], look[1])) * (180.f / M_PI);
        angles[ROLL] = 0;
    }
    return 1;
}

void matrixPhotoBasis(float angles[3], float forward[3], float right[3], float up[3]) {
    AngleVectors(angles, forward, right, up);
}

void matrixPhotoProjection(float projection[4]) {
    projection[0] = xcenter;
    projection[1] = ycenter;
    projection[2] = xscaleinv;
    projection[3] = yscaleinv;
}

const int16_t *matrixPhotoDepthLine(int y) {
    return _g->d_pzbuffer + y * SCREEN_WIDTH;
}

float matrixPhotoTrace(float from[3], float to[3]) {
    hull_t *hull = _g->cl.worldmodel->brushModelData->hulls;
    trace_t trace = {0};
    trace.fraction = 1;
    trace.allsolid = true;
    VectorCopy(to, trace.endpos);
    SV_RecursiveHullCheck(hull, hull->firstclipnode, 0, 1, from, to, &trace);
    return trace.startsolid ? 0 : trace.fraction;
}

void matrixPhotoPreview(float origin[3], float angles[3]) {
    while (displayData.dmaBusy) {}
    vec3_t oldOrigin, oldAngles;
    VectorCopy(_g->r_refdef.vieworg, oldOrigin);
    VectorCopy(_g->r_refdef.viewangles, oldAngles);
    VectorCopy(origin, _g->r_refdef.vieworg);
    VectorCopy(angles, _g->r_refdef.viewangles);
#if !NODE_HAS_CHILDREN_POINTERS
    _g->currententity = &cl_entities[0];
#endif
    R_RenderView();
    VectorCopy(oldOrigin, _g->r_refdef.vieworg);
    VectorCopy(oldAngles, _g->r_refdef.viewangles);
    matrixPresent(0);
}
