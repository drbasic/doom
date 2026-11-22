#include "board.h"

#include <stdio.h>
#include <string.h>
#include "game_input.h"
#include "keyboard.h"
#include "platform.h"
#include "restunts.h"

enum { VgaSegment = 0xa000, ScreenBytes = 320 * 200 };

static uint8_t palette[256 * 3];
static uint64_t last_frame;
static int auto_refresh = 1;
static int polling;
static uint16_t keys;
static legacy_s16 key_queue[16];
static unsigned key_head, key_count;
static void (*callbacks[DOS_TIMER_USABLE_CALLBACK_COUNT])(void);
static uint32_t last_tick, game_tick, previous_tick, real_tick;
static int timer_active, timer_suspended;

static const struct {
    uint16_t button;
    int scan;
    legacy_s16 event;
} bindings[] = {
    {StuntsUp, 72, KEY_UP}, {StuntsDown, 80, KEY_DOWN},
    {StuntsLeft, 75, KEY_LEFT}, {StuntsRight, 77, KEY_RIGHT},
    {StuntsEnter, 28, KEY_ENTER}, {StuntsBack, 1, KEY_ESCAPE},
    {StuntsGearUp, 30, 'a'}, {StuntsGearDown, 44, 'z'},
    {StuntsCamera, 61, KEY_F3}, {StuntsSpace, 57, KEY_SPACE},
};

static uint32_t clock_ticks(void)
{
    return stuntsClockUs() / 10000;
}

uint8_t *amiga_video_pixels(void)
{
    return dos_memory_make_pointer(VgaSegment, 0);
}

// Races present their frames directly. Menus and modal dialogs use auto-refresh.
bool stuntsRaceActive(void) { return !auto_refresh; }

void amiga_video_present(void)
{
    last_frame = stuntsClockUs();
    stuntsPresent(amiga_video_pixels(), palette);
}

static void poll_platform(int refresh)
{
    if (polling)
        return;
    polling = 1;
    uint16_t now = stuntsReadButtons();
    unsigned capacity = sizeof(key_queue) / sizeof(key_queue[0]);
    for (unsigned i = 0; i < sizeof(bindings) / sizeof(bindings[0]); ++i) {
        if ((now & ~keys & bindings[i].button) && key_count < capacity) {
            key_queue[(key_head + key_count) % capacity] = bindings[i].event;
            ++key_count;
        }
    }
    keys = now;
    if (timer_active) {
        uint32_t current = clock_ticks();
        while (last_tick != current) {
            ++last_tick;
            ++real_tick;
            if (timer_suspended)
                continue;
            ++game_tick;
            void (*pending[DOS_TIMER_USABLE_CALLBACK_COUNT])(void);
            memcpy(pending, callbacks, sizeof(pending));
            for (unsigned i = 0; i < DOS_TIMER_USABLE_CALLBACK_COUNT; ++i)
                if (pending[i])
                    pending[i]();
        }
    }
    if (refresh && auto_refresh && stuntsClockUs() - last_frame >= 50000)
        amiga_video_present();
    stuntsYield();
    polling = 0;
}

void amiga_video_begin_frame(void) {}
void amiga_video_palette_scene(const legacy_char *resource, const legacy_char *chunk)
{
    (void)resource;
    (void)chunk;
}
void amiga_video_palette_race(const legacy_char *car, legacy_u8 active)
{
    (void)car;
    (void)active;
}
legacy_u8 amiga_video_set_auto_refresh(legacy_u8 enabled)
{
    legacy_u8 old = auto_refresh;
    auto_refresh = enabled;
    return old;
}

void dos_video_set_mode_13h(void)
{
    memset(amiga_video_pixels(), 0, ScreenBytes);
}
void dos_video_set_mode4(void) { dos_video_set_mode_13h(); }
void dos_video_set_mode7(void) {}
void dos_video_set_palette(legacy_u16 start, legacy_u16 count, legacy_u8 *colors)
{
    for (unsigned i = start; i < 256 && count; ++i, --count) {
        for (unsigned c = 0; c < 3; ++c)
            palette[3 * i + c] = (*colors++ & 63) * 255 / 63;
    }
    if (auto_refresh)
        amiga_video_present();
}
legacy_s16 dos_video_get_status(void)
{
    poll_platform(1);
    return stuntsClockUs() % 16667 < 1500 ? DOS_VIDEO_RETRACE_STATUS_BIT : 0;
}
legacy_s16 video_get_status(void) { return dos_video_get_status(); }
legacy_u8 dos_video_enable_planar_pages(void) { return 0; }
void dos_video_set_write_planes(legacy_u8 mask) { (void)mask; }
void dos_video_set_read_plane(legacy_u8 plane) { (void)plane; }
void dos_video_show_page(legacy_u16 address)
{
    (void)address;
    amiga_video_present();
}

void kb_init_interrupt(void)
{
    keys = stuntsReadButtons();
    key_head = key_count = 0;
}
void kb_exit_handler(void) { key_count = 0; }
legacy_s16 kb_get_key_state(legacy_s16 scan)
{
    poll_platform(0);
    for (unsigned i = 0; i < sizeof(bindings) / sizeof(bindings[0]); ++i)
        if (bindings[i].scan == scan)
            return (keys & bindings[i].button) != 0;
    return 0;
}
legacy_s16 kb_read_char(void)
{
    poll_platform(1);
    if (!key_count)
        return 0;
    legacy_s16 value = key_queue[key_head];
    key_head = (key_head + 1) % (sizeof(key_queue) / sizeof(key_queue[0]));
    --key_count;
    return value;
}
legacy_s16 dos_kb_get_char(void) { return kb_parse_key(kb_read_char()); }
legacy_s16 kb_call_readchar_callback(void) { return kb_read_char(); }
legacy_s16 kb_checking(void)
{
    poll_platform(1);
    return key_count ? key_queue[key_head] : 0;
}
legacy_s16 kb_check(void)
{
    poll_platform(1);
    key_count = 0;
    return 0;
}
void flush_stdin(void) { key_count = 0; }
void dos_kb_set_numlock(void) {}
void dos_kb_clear_numlock(void) {}

legacy_s16 dos_mouse_init(legacy_s16 width, legacy_s16 height)
{
    (void)width;
    (void)height;
    return 0;
}
void dos_mouse_set_minmax(legacy_s16 x0, legacy_s16 y0, legacy_s16 x1, legacy_s16 y1)
{
    (void)x0; (void)y0; (void)x1; (void)y1;
}
void dos_mouse_set_position(legacy_s16 x, legacy_s16 y) { (void)x; (void)y; }
void dos_mouse_get_state(legacy_s16 *buttons, legacy_s16 *x, legacy_s16 *y)
{
    poll_platform(1);
    *buttons = *x = *y = 0;
}
legacy_u16 dos_mouse_get_button_count(void) { return 0; }
void dos_joystick_reset_calibration(void) {}
void dos_joystick_set_enabled(legacy_u8 enabled) { (void)enabled; }
legacy_u8 dos_joystick_is_enabled(void) { return 0; }
legacy_s16 dos_joystick_get_scaled_axis(legacy_u16 axis) { (void)axis; return 0; }
legacy_s16 dos_get_joy_flags(void) { return 0; }

void dos_timer_setup_interrupt(void)
{
    last_tick = clock_ticks();
    real_tick = game_tick = previous_tick = 0;
    timer_active = 1;
    timer_suspended = 0;
}
void dos_timer_shutdown(void)
{
    timer_active = 0;
    memset(callbacks, 0, sizeof(callbacks));
}
legacy_s16 dos_timer_register_callback(void (*callback)(void))
{
    poll_platform(0);
    for (unsigned i = 0; i < DOS_TIMER_USABLE_CALLBACK_COUNT; ++i) {
        if (!callbacks[i]) {
            callbacks[i] = callback;
            return DOS_TIMER_CALLBACK_REGISTRATION_SUCCEEDED;
        }
    }
    return DOS_TIMER_CALLBACK_REGISTRATION_FAILED;
}
void dos_timer_unregister_callback(void (*callback)(void))
{
    for (unsigned i = 0; i < DOS_TIMER_USABLE_CALLBACK_COUNT; ++i)
        if (callbacks[i] == callback)
            callbacks[i] = NULL;
}
void dos_timer_reset_counter(void)
{
    poll_platform(0);
    game_tick = previous_tick = 0;
}
void dos_timer_set_callbacks_suspended(legacy_s16 suspended)
{
    poll_platform(0);
    timer_suspended = suspended != 0;
}
legacy_u32 dos_timer_get_realtime_counter(void)
{
    poll_platform(0);
    return real_tick;
}
legacy_u32 timer_get_counter(void)
{
    poll_platform(0);
    return game_tick;
}
legacy_u32 timer_get_delta(void)
{
    uint32_t current = timer_get_counter();
    uint32_t delta = current - previous_tick;
    previous_tick = current;
    return delta;
}
legacy_u32 timer_get_slow_counter(void)
{
    return dos_timer_get_realtime_counter() / DOS_TIMER_DEFAULT_DIVIDER_PERIOD;
}
legacy_u64 presentation_now(void) { return 1000ULL * stuntsClockUs(); }

void *_memcpy(void *dst, const void *src, legacy_u16 bytes) { return memcpy(dst, src, bytes); }
void *__fmemcpy(void *dst, const void *src, legacy_u16 bytes) { return memcpy(dst, src, bytes); }
legacy_s16 dos_write_stdout(const legacy_s8 *msg, legacy_u16 len)
{
    return fwrite(msg, 1, len, stdout) == len ? (legacy_s16)len : -1;
}
legacy_s16 dos_write_stderr(const legacy_s8 *msg, legacy_u16 len)
{
    return fwrite(msg, 1, len, stderr) == len ? (legacy_s16)len : -1;
}
void dos_show_startup_error(const legacy_s8 *message) { fputs((const char *)message, stderr); }
void dos_process_exit(legacy_s16 status) { stuntsExit(status); }
void headless_exit(legacy_s16 status) { stuntsExit(status); }
legacy_s16 dos_data_stack_segments_match(void) { return 1; }
void dos_install_divide_error_handler(void) {}
void dos_interrupts_disable(void) {}
void dos_interrupts_enable(void) {}
void dos_set_critical_error_handler(legacy_s16 (*callback)(void)) { (void)callback; }

extern void full_data_initialize(void);

int stuntsRun(int argc, char **argv)
{
    full_data_initialize();
    return run_main_menu_loop(argc, (legacy_s8 **)argv);
}
