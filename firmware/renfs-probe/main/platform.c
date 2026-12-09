#include "audio.h"
#include "ffdev.h"
#include "video.h"

#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_timer.h"

EXT_RAM_BSS_ATTR unsigned char g_fb[FB_MAX_W * FB_MAX_H];
int g_fb_w = 320, g_fb_h = 200, g_quit;
void (*g_retrace_hook)(void);
static unsigned char palette[768], dac[768], held[128];
static int scans[16], read_scan, write_scan;
static int mouse_x, mouse_y;
static uint64_t start_us;
static unsigned timeout;
static unsigned long counter_bias;

extern void renfsPanelPresent(void);

void renfsKey(int scan, int down) {
    if ((unsigned)scan >= sizeof(held)) return;
    if (down && !held[scan] && (write_scan + 1) % 16 != read_scan) {
        scans[write_scan] = scan;
        write_scan = (write_scan + 1) % 16;
    }
    held[scan] = !!down;
}

int video_init(const char *shot, int frames) {
    start_us = esp_timer_get_time();
    return !shot && !frames;
}
void video_done(void) {}
void video_mode(int w, int h) {
    if (w <= 0 || h <= 0 || w > FB_MAX_W || h > FB_MAX_H) return;
    g_fb_w = w;
    g_fb_h = h;
    memset(g_fb, 0, (size_t)w * h);
}
void video_palette(const unsigned char *p, int first, int count) {
    if (first < 0 || first >= 256 || count <= 0 || count > 256 - first) return;
    memcpy(palette + first * 3, p, count * 3);
    for (int i = 0; i < count * 3; ++i)
        dac[first * 3 + i] = (p[i] & 252) | (p[i] >> 6);
}
void video_get_palette(unsigned char *p, int first, int count) {
    if (first >= 0 && first < 256 && count > 0 && count <= 256 - first)
        memcpy(p, dac + first * 3, count * 3);
}
const unsigned char *video_palette8(void) { return palette; }
void video_retrace(void) {
    if (g_retrace_hook) g_retrace_hook();
    renfsPanelPresent();
}
unsigned clock_ticks(void) { return (esp_timer_get_time() - start_us) / 10000; }
double clock_fine(void) { return (esp_timer_get_time() - start_us) / 10000.0; }
unsigned long timer_counter(void) { return clock_ticks() + counter_bias; }
void timer_counter_set(unsigned long value) { counter_bias = value - clock_ticks(); }
void settimeout(unsigned n) { timeout = clock_ticks() + n; }
int timedout(void) { return (int)(clock_ticks() - timeout) >= 0; }
int scan_get(void) {
    if (read_scan == write_scan) return 0;
    const int scan = scans[read_scan];
    read_scan = (read_scan + 1) % 16;
    return scan;
}
int key_get(void) {
    switch (scan_get()) {
        case 0x01: return 0x1b;
        case 0x1c: return 0x0d;
        case 0x39: return 0x20;
        default: return 0;
    }
}
int key_down(int scan) { return (unsigned)scan < sizeof(held) && held[scan]; }
int mouse_read(int *x, int *y) { *x = mouse_x; *y = mouse_y; return 0; }
void mouse_limits(int x0, int y0, int x1, int y1) {}
void mouse_place(int x, int y) { mouse_x = x; mouse_y = y; }
void mouse_relative(int on) {}
void mouse_pointer(const unsigned char *pixels, int w, int h) {}
void mouse_show(int on) {}
int joy_device(int count[4], int *buttons) { return 0; }
void *joy_sdl(void) { return NULL; }

void *(*g_ffdev_joystick)(void);
unsigned char *g_ffdev_rec;
int g_ffdev_rec_len, g_ffdev_rec_cap;
int ffdev_open(void) { return 0; }
void ffdev_close(void) {}
void ffdev_send(int cmd, const unsigned char *data, int size) {}
void ffdev_tick(void) {}

int audio_init(void) { return 0; }
void audio_done(void) {}
void audio_mode(int mode) {}
int audio_stream_open(int rate, int channels) { return -1; }
void audio_stream_put(int stream, const short *samples, int frames) {}
int audio_stream_queued(int stream) { return 0; }
void audio_stream_volume(int stream, int volume) {}
void audio_stream_release(int stream) {}
void audio_stream_close(int stream) {}
void audio_voice_start(int voice, const void *data, int bytes, int channels,
                       unsigned long frames, long loop, unsigned long loop_len,
                       unsigned long freq, int left, int right) {}
void audio_voice_rate(int voice, unsigned long freq) {}
void audio_voice_volume(int voice, int left, int right) {}
void audio_voice_stop(int voice) {}
