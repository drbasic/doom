#include "c64_core.h"
#include <stdalign.h>
#include <stdio.h>
// The chips and lwIP libraries both export a global mem_init.
#define mem_init c64_mem_init
#define CHIPS_IMPL
#include "chips/chips_common.h"
#include "chips/m6502.h"
#include "chips/m6522.h"
#include "chips/m6526.h"
#include "chips/m6569.h"
#include "chips/m6581.h"
#include "chips/kbd.h"
#include "chips/mem.h"
#include "chips/clk.h"
#include "systems/c1530.h"
#include "systems/c1541.h"
#include "systems/c64.h"

size_t arcadeC64StateSize(void) { return sizeof(c64_t); }

void arcadeC64Init(void *state, const uint8_t *basic, const uint8_t *kernal, const uint8_t *characters) {
    const c64_desc_t desc = {
        .roms = {.basic = {(void *)basic, 8192}, .kernal = {(void *)kernal, 8192}, .chars = {(void *)characters, 4096}},
    };
    c64_init(state, &desc);
}

bool arcadeC64LoadProgram(void *state, const uint8_t *program, size_t size) {
    c64_t *c64 = state;
    if (size <= 2 || program[0] != 1 || program[1] != 8 || size > 0xa000 - 0x0801 + 2)
        return false;
    if (!c64_quickload(c64, (chips_range_t){(void *)program, size})) return false;
    // Use the machine-code entry in a BASIC SYS loader directly. Old launchers
    // can put a publisher string after SYS, which Open ROMs treats as syntax.
    char command[16] = "RUN\r";
    if (size > 7 && program[6] == 0x9e) {
        size_t pos = 7;
        while (pos < size && (program[pos] == ' ' || program[pos] == '(')) ++pos;
        unsigned entry = 0;
        while (pos < size && program[pos] >= '0' && program[pos] <= '9' && entry <= 65535)
            entry = entry * 10 + program[pos++] - '0';
        if (entry >= 0x0801 && entry < 0x0801 + size - 2)
            snprintf(command, sizeof(command), "SYS %u\r", entry);
    }
    // The KERNAL consumes this keyboard buffer at the BASIC prompt.
    const size_t length = strlen(command);
    memcpy(c64->ram + 0x277, command, length);
    c64->ram[0xc6] = length;
    return true;
}

void arcadeC64Step(void *state, uint32_t microseconds) {
    c64_exec(state, microseconds);
}

void arcadeC64Input(void *state, unsigned direction, unsigned buttons) {
    c64_t *c64 = state;
    const unsigned joystick = (direction & 15) | ((buttons & 1) ? C64_JOYSTICK_BTN : 0);
    c64_joystick(c64, 0, joystick);
    static const int keys[] = {C64_KEY_RETURN, ' ', C64_KEY_F1, C64_KEY_STOP};
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        if (buttons & (1u << (i + 1))) c64_key_down(c64, keys[i]);
        else c64_key_up(c64, keys[i]);
    }
}

const uint8_t *arcadeC64Pixels(void *state, int *pitch) {
    const chips_display_info_t display = c64_display_info(state);
    *pitch = display.frame.dim.width;
    // The 320x200 picture starts at the 40-column, 25-row VIC-II border.
    const int x = (16 - 4) * 8 - 64;
    const int y = 51 + (M6569_VTOTAL - 303) - 24;
    return (const uint8_t *)display.frame.buffer.ptr + y * *pitch + x;
}

uint32_t arcadeC64Color(unsigned index) {
    const uint32_t abgr = m6569_color(index);
    return ((abgr & 255) << 16) | (abgr & 0xff00) | ((abgr >> 16) & 255);
}
