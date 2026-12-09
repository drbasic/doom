"""Fetch a pinned Quake port and prepare the Waveshare platform hooks."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
REVISION = 'b4c8c22bae3298b98c02166116eaeb91a34ffc24'
UPSTREAM = 'https://github.com/recrof/Quake-ESP32S3.git'

def prepare():
    checkout = ROOT / '.tools/quake-upstream'
    if not checkout.exists():
        subprocess.run(['git', 'clone', '--no-checkout', UPSTREAM, str(checkout)], check=True)
        subprocess.run(['git', '-C', str(checkout), 'checkout', '--detach', REVISION], check=True)
    actual = subprocess.check_output(['git', '-C', str(checkout), 'rev-parse', 'HEAD'], text=True).strip()
    if actual != REVISION:
        raise SystemExit(f'Expected upstream {REVISION}, got {actual}')
    dest = ROOT / '.tools/quake-matrix-src'
    marker = dest / '.matrix-prepared.json'
    stamp = {'revision': REVISION, 'patch_sha256': hashlib.sha256(Path(__file__).read_bytes()).hexdigest()}
    if marker.exists() and json.loads(marker.read_text()) == stamp:
        print(f'Quake source already prepared: {dest}')
        return
    if dest.exists(): shutil.rmtree(dest)
    shutil.copytree(checkout / 'QuakeESP32S3', dest)
    def change(path, old, new):
        p = dest / path
        s = p.read_text()
        if old not in s: raise RuntimeError(f'Patch anchor missing: {path}: {old[:60]}')
        p.write_text(s.replace(old, new))
    change('quake/client.h', '#define\tMAX_DEMOS\t\t4', '#define MAX_DEMOS 32')
    change('quake/cl_main.c', 'if (!_g->cls.demos[_g->cls.demonum][0] || _g->cls.demonum == MAX_DEMOS)', 'if (_g->cls.demonum >= MAX_DEMOS || !_g->cls.demos[_g->cls.demonum][0])')
    # Professional demos use "scr_conspeed 99999". A signed 16-bit CVAR
    # wraps to -31073 and makes the console grow beyond its framebuffer.
    # Match the original engine's floating-point range; this CVAR is not saved.
    change('quake/cvar.h', 'CVARDECLEXT(scr_conspeed, "300", false, false, CV_SHORT);', 'CVARDECLEXT(scr_conspeed, "300", false, false, CV_FLOAT);')
    change('quake/cvar.c', 'CVARDECL(scr_conspeed, "300", false, false, CV_SHORT);', 'CVARDECL(scr_conspeed, "300", false, false, CV_FLOAT);')
    change('quake/cvar.c', 'CVARDEF( scr_conspeed ,"300", false, false, CV_SHORT)', 'CVARDEF( scr_conspeed ,"300", false, false, CV_FLOAT)')
    # The embedded port brightens the palette for an LCD. HUB75 already applies CIE at output.
    change('quake/quakedef.h', '#define MAX_GAMMA       0.5f', '#define MAX_GAMMA       1.0f')
    change('quake/cvar.c', 'CVARDEFDIFF(v_gamma, "gamma", "0.4", true, false, CV_FLOAT)', 'CVARDEFDIFF(v_gamma, "gamma", "1", true, false, CV_FLOAT)')
    change('quake/view.c', '    BuildGammaTable(v_gamma);', '    BuildGammaTable(v_gamma);\n    printf("QUAKE COLOR: palette gamma=%.2f\\n", (double)v_gamma);')
    # Console animation and its public drawing entry points must stay on screen.
    change('quake/screen.c', '    if (clearconsole++ < VID_NUMPAGES)', '    if (!(scr_con_current >= 0)) scr_con_current=0;\n    if (scr_con_current > VID_HEIGHT) scr_con_current=VID_HEIGHT;\n    if (clearconsole++ < VID_NUMPAGES)')
    change('quake/console.c', '    Draw_ConsoleBackground(lines);', '    if (lines > VID_HEIGHT) lines=VID_HEIGHT;\n    Draw_ConsoleBackground(lines);')
    change('quake/draw.c', '    conback = Draw_CachePic("gfx/conback.lmp");', '    if (lines <= 0) return;\n    if (lines > VID_HEIGHT) lines=VID_HEIGHT;\n    conback = Draw_CachePic("gfx/conback.lmp");')
    # Qd100Q ends recordings by opening its mod-only menu map. Keep our
    # base-game playlist running; EOF/disconnect will advance normally.
    change('quake/cl_parse.c', 'Cbuf_AddText(MSG_ReadString(strbuf, 2048));', '{ const char *demoText = MSG_ReadString(strbuf, 2048);\n                extern int matrixDemoStuffText(const char *);\n                if (!matrixDemoStuffText(demoText)) Cbuf_AddText(demoText); }')
    change('quake/cl_demo.c', 'Con_Printf("Playing demo from %s.\\n", name);', 'printf("ARCADE: playing demo %s\\n", name);')
    # With HOST_ABORT_SERVER disabled, svc_disconnect must stop playback
    # before queuing the next demo, otherwise EOF queues a second one.
    change('quake/host.c', '    if (_g->cls.demonum != -1)\n        CL_NextDemo();', '    if (_g->cls.demonum != -1) {\n        if (_g->cls.demoplayback) CL_StopPlayback();\n        CL_NextDemo();\n    }')
    # Reaching a demo file's exact end is normal: consume its last packet and
    # advance the playlist instead of reading a header beyond the resource.
    change('quake/cl_demo.c', '        extMemGetDataFromAddress(&message, &_g->cls.demoBase[_g->cls.demoPos], sizeof(message));', '        if (_g->cls.demoPos > _g->cls.demoSize || _g->cls.demoSize - _g->cls.demoPos < sizeof(message)) {\n            CL_StopPlayback(); if (_g->cls.demonum >= 0) CL_NextDemo(); return 0;\n        }\n        extMemGetDataFromAddress(&message, &_g->cls.demoBase[_g->cls.demoPos], sizeof(message));')
    change('quake/cl_demo.c', 'r = (_g->cls.demoPos + net_message.cursize < _g->cls.demoSize);', 'r = net_message.cursize >= 0 && net_message.cursize <= net_message.maxsize &&\n            (unsigned)net_message.cursize <= _g->cls.demoSize - _g->cls.demoPos;')
    change('quake/cl_demo.c', '            CL_StopPlayback();\n            return 0;', '            CL_StopPlayback();\n            if (_g->cls.demonum >= 0) CL_NextDemo();\n            return 0;')
    # Reserve internal SRAM for HUB75's 192 KiB DMA buffer.
    change('quake/d_vars.c', 'short d_zbuffer[_3D_VIEWPORT_SIZE];', 'AUX_SECTION short d_zbuffer[_3D_VIEWPORT_SIZE];')
    change('quake/z_zone.c', '__attribute__ ((aligned (CHUNK_SIZE)))  uint8_t staticZone[MAX_STATIC_ZONE];', 'AUX_SECTION __attribute__ ((aligned (CHUNK_SIZE))) uint8_t staticZone[MAX_STATIC_ZONE];')
    change('quake/d_surf.c', 'uint8_t textureCacheBuffer[MAX_TEXTURE_SIZE];', 'AUX_SECTION uint8_t textureCacheBuffer[MAX_TEXTURE_SIZE];')
    # Preserve the engine's 320x200 UI and stride; rasterize only 192x128.
    change('quake/r_main.c', '    int h;\n    float size;', '    pvrect->x = pvrect->y = 0;\n    pvrect->width = 192; pvrect->height = 128;\n    return;\n    int h;\n    float size;')
    change('quake/d_iface.h', '#define xcenter (SCREEN_WIDTH / 2 - 0.5f)', '#define xcenter (192 / 2 - 0.5f)')
    change('quake/d_iface.h', '#define ycenter (DRAW_BUFFER_HEIGHT / 2 - 0.5f)', '#define ycenter (128 / 2 - 0.5f)')
    change('quake/d_iface.h', '#define xscale (SCREEN_WIDTH / 2)', '#define xscale (192 / 2)')
    change('quake/d_iface.h', '#define pixelAspect (((float)SCREEN_HEIGHT / (float)SCREEN_WIDTH) * (320.0f / 240.0f))', '#define pixelAspect 1.0f')
    change('quake/host.c', '    Sys_SendKeyEvents();', '    Sys_SendKeyEvents();\n    extern int matrixPhotoActive(void);\n    if (matrixPhotoActive()) return;')
    change('main/esp_main.c', '        Host_Frame(time);', '        extern int matrixPhotoFrame(void);\n        if (matrixPhotoFrame()) {\n            oldtime = Sys_FloatTime();\n            vTaskDelay(1);\n            continue;\n        }\n        Host_Frame(time);')
    player_loop = """    for (i = 0; i < _g->cl_numvisedicts; i++)
    {

#if POINTER_CL_VISEDICT
		currententity = cl_visedicts[i];
#else
        _g->currententity = &cl_entities[_g->cl_visedicts[i]];
#endif
        if (_g->currententity == &cl_entities[_g->cl.viewentity])
            continue;	// don't draw the player
"""
    change('quake/r_main.c', player_loop, """    extern int matrixPhotoActive(void);
    const int showPlayer = matrixPhotoActive();
    entity_t *player = &cl_entities[_g->cl.viewentity];
    for (i = 0; i < _g->cl_numvisedicts + showPlayer; i++)
    {
        if (i == _g->cl_numvisedicts)
        {
            _g->currententity = player;
            if (!getEntityModel(player)) continue;
        }
        else
        {
#if POINTER_CL_VISEDICT
            currententity = cl_visedicts[i];
#else
            _g->currententity = &cl_entities[_g->cl_visedicts[i]];
#endif
            if (_g->currententity == player) continue;
        }
""")
    change('quake/r_main.c', '    R_DrawViewModel();', '    extern int matrixPhotoActive(void);\n    if (!matrixPhotoActive()) R_DrawViewModel();')
    change('quake/r_misc.c', '    r_dowarp = r_waterwarp && (r_viewleaf->contents <= CONTENTS_WATER);', '    extern int matrixPhotoActive(void);\n    r_dowarp = !matrixPhotoActive() && r_waterwarp && (r_viewleaf->contents <= CONTENTS_WATER);')
    change('quake/r_part.c', '        D_DrawParticle(p);', '        D_DrawParticle(p);\n        extern int matrixPhotoActive(void);\n        if (matrixPhotoActive()) continue;')
    change('quake/r_main.c', 'void R_RenderView(void)\n{', 'extern int matrix_world_rendered;\nvoid R_RenderView(void)\n{\n    matrix_world_rendered = 1;')
    change('quake/vid_sdl.c', 'uint16_t g_palette[256];\nvoid VID_ShiftPalette(unsigned char *palette)\n{', 'uint16_t g_palette[256];\nvoid VID_ShiftPalette(unsigned char *palette)\n{\n    extern void matrixStorePaletteRgb888(const unsigned char *);\n    matrixStorePaletteRgb888(palette);')
    change('main/esp_printf.c', '    putchar(character);', '    extern void arcadeLogBytes(const char *, size_t);\n    arcadeLogBytes(&character, 1);\n    putchar(character);')
    change('main/esp_graphics.c', 'displayData_t displayData;', 'EXT_RAM_BSS_ATTR displayData_t displayData;')
    p = dest / 'main/esp_graphics.c';s = p.read_text();a = s.index('        int srcLines =');b = s.index('        displayData.displayDmaLineBuffersSent = NUMBER_OF_DMA_LINES + 1;', a)
    s = s[:a] + '        extern void matrixPresent(int updateAll);\n        matrixPresent(displayData.updateAll);\n' + s[b:]
    a=s.index('    for (int i = 0; i < DISPLAY_MAX_QUEUED; i++)',s.index('void initGraphics'))
    b=s.index('    // stack in PSRAM:',a);s=s[:a]+s[b:];p.write_text(s)
    change('main/esp_graphics.c', 'static const uint16_t palette16[]', 'static const uint16_t palette16[256]')
    # Raw read-only PAK partition: no SD card is required for the initial port.
    change('main/esp_extmem.c', '#include "board_config.h"', '#include "board_config.h"\n#include "matrix_hooks.h"')
    p=dest/'main/esp_extmem.c';s=p.read_text();a=s.index('    pakFile = open(');b=s.index('    numBlocks =',a)
    s=s[:a]+'    pakSize = matrixPakSize();\n    if (!pakSize) return -1;\n'+s[b:]
    a=s.index('    if (lseek(pakFile, position, SEEK_SET)');b=s.index('    if (rd != (ssize_t) size)',a)
    s=s[:a]+'    rd = matrixPakRead(position, bounceBuffer, size);\n'+s[b:];p.write_text(s)
    # Mounting an SD card is replaced by checking the raw flash image header.
    p=dest/'main/esp_main.c';s=p.read_text();a=s.index('static esp_err_t mountSdCard(void)');b=s.index('static void gameTask',a)
    s=s[:a]+'static esp_err_t mountSdCard(void) { return ESP_OK; }\n\n'+s[b:]
    s=s.replace('Mounting SD card...', 'Checking Quake resources...').replace('Copy the converted PAK (MCUPackConverter) as PAK0.PAK','Insert microSD with converted PAK0.PAK')
    s=s.replace('    Host_Init(NULL);', '    Host_Init(NULL);\n    extern void matrixGameStarted(void);\n    matrixGameStarted();')
    s=s.replace('void app_main(void)\n{', 'void app_main(void)\n{\n    extern void matrixArcadeBoot(void);\n    matrixArcadeBoot();')
    s=s.replace('Starting Bluetooth LE HID host...', 'DualSense UART receiver ready')
    s=s.replace('    bleHidInit();','    // DualSense arrives through the existing UART receiver.')
    p.write_text(s)
    # Keep the mixer's 16-bit precision through the codec; resample with a
    # band-limited FIR instead of repeating 8-bit samples four times.
    change('main/port/audio.h', 'extern int8_t audioBuffer', 'extern int16_t audioBuffer')
    change('main/esp_audio.c', '#include "audio.h"', '#include "audio.h"\n#include "audio_resampler.h"')
    change('main/esp_audio.c', 'int8_t audioBuffer', 'int16_t audioBuffer')
    change('main/esp_audio.c', 'int16_t out[AUDIO_CHUNK_FRAMES * 2];', 'int16_t out[AUDIO_CHUNK_FRAMES * 2 * 4];')
    change('main/esp_audio.c', 'const uint8_t *in = (const uint8_t*) audioBuffer;', 'const int16_t *in = audioBuffer;\n    QuakeResampler resampler; quakeResamplerInit(&resampler);')
    change('main/esp_audio.c', 'out[2 * i] = (int16_t) ((in[f] - 128) << AUDIO_SAMPLE_SHIFT);\n            out[2 * i + 1] = (int16_t) ((in[f + 1] - 128) << AUDIO_SAMPLE_SHIFT);', 'extern int32_t matrixAudioGain(void);\n            quakeResampleFrame(&resampler, &in[f], matrixAudioGain(), &out[i*8]);')
    change('main/esp_audio.c', 'I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE)', 'I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE * 4)')
    change('main/esp_audio.c', 'memset(audioBuffer, 0x80, sizeof(audioBuffer));', 'memset(audioBuffer, 0, sizeof(audioBuffer));')
    change('quake/snd_dma.c', 'Q_memset(audioBuffer, 0x80, sizeof(audioBuffer));', 'Q_memset(audioBuffer, 0, sizeof(audioBuffer));')
    change('quake/snd_dma.c', 'unsigned short *out = (unsigned short*) audioBuffer;', 'int16_t *out = audioBuffer;')
    change('quake/snd_dma.c', 'unsigned char v0 = ((val >> 8) + 128);', 'int16_t v0 = val;')
    change('quake/snd_dma.c', 'unsigned char v1 = ((val >> 8) + 128);\n        out[i] = (v1 << 8) | v0;', 'out[i*2] = v0;\n        out[i*2+1] = val;')
    change('quake/snd_mix.c', 'unsigned char *out = (unsigned char *) audioBuffer;', 'int16_t *out = audioBuffer;')
    change('quake/snd_mix.c', 'out[out_idx] = (val>>8) + 128;', 'out[out_idx] = val;')
    change('quake/snd_mix.c', 'int lvol = ch->leftvol & ~7;', 'int lvol = ch->leftvol;')
    change('quake/snd_mix.c', 'int rvol = ch->rightvol & ~7;', 'int rvol = ch->rightvol;')
    # Input keeps upstream key handling; our UART feeds its virtual gamepad.
    change('main/esp_input.c', 'void Sys_SendKeyEvents(void)\n{', 'void Sys_SendKeyEvents(void)\n{\n    extern void matrixReadInput(void);\n    matrixReadInput();')
    p=dest/'main/esp_input.c';s=p.read_text();s+='''\nvoid matrixSetInput(uint32_t buttons, int lx, int ly, int rx, int ry) {
    hidGamepadButtons = buttons;
    stickLX = lx; stickLY = ly; stickRX = rx; stickRY = ry;
}
''';p.write_text(s)
    # No radio or touch task; board I/O is supplied by matrix_board.c.
    p=dest/'main/board_config.h';s=p.read_text();idx=s.rfind('#endif')
    s=s[:idx]+'''#undef AUDIO_OUTPUT
#define AUDIO_OUTPUT AUDIO_OUTPUT_ES8311
#undef AUDIO_PIN_MCLK
#define AUDIO_PIN_MCLK 12
#undef AUDIO_PIN_BCLK
#define AUDIO_PIN_BCLK 43
#undef AUDIO_PIN_WS
#define AUDIO_PIN_WS 38
#undef AUDIO_PIN_DOUT
#define AUDIO_PIN_DOUT 21
#undef AUDIO_SAMPLE_SHIFT
#define AUDIO_SAMPLE_SHIFT 1
#undef DISPLAY_STRETCH_TO_FULL_HEIGHT
#define DISPLAY_STRETCH_TO_FULL_HEIGHT 0
#undef BLE_HID_ENABLED
#define BLE_HID_ENABLED 0
#undef TOUCH_CONTROLS_ENABLED
#define TOUCH_CONTROLS_ENABLED 0
'''+s[idx:];p.write_text(s)
    marker.write_text(json.dumps(stamp, indent=2) + '\n')
    print(f'Prepared Quake {REVISION}: {dest}')

if __name__ == '__main__':
    prepare()
