"""Prepare the pinned, external Chocolate Stunts engine for a native ESP32 build."""

from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
UPSTREAM = ROOT / ".tools/stunts-upstream"
PORT = ROOT / ".tools/stunts-native-src"
TAG = "v1.3.0"
REVISION = "b9b56579c7fce79356729a6f48647d60e30619fe"


def replace_once(source, old, new):
    if source.count(old) != 1:
        raise RuntimeError(f"Unexpected Chocolate Stunts source: {old!r}")
    return source.replace(old, new)


def generate(name, contents):
    path = PORT / name
    if not path.exists() or path.read_text() != contents:
        path.write_text(contents)


def between(source, start, end):
    begin = source.index(start)
    return source[begin:source.index(end, begin)]


def prepare_adlib(native):
    source = (native / "audio.c").read_text()
    definitions = between(source, "#define ADLIB_VOICES", "#ifndef __DJGPP__\nstatic opl2_chip")
    definitions = replace_once(
        definitions, "static legacy_u8 adlib_output_registers[ADLIB_REGISTER_COUNT];\n", "",
    )
    definitions = replace_once(definitions, "static legacy_s32 adlib_music_muted;\n", "")
    voice_controls = between(
        source, "static legacy_s32 adlib_voice_index(", "legacy_u8 dos_audio_driver_initialize(",
    )
    voice_interface = between(source, "void dos_audio_driver_prepare_context(", "void dos_audio_shutdown(")
    voice_interface = replace_once(
        voice_interface, "sdl3_timer_pump();", "(void)dos_timer_get_realtime_counter();",
    )
    shutdown = between(
        source, "\taudio_update_lock = AUDIO_UPDATE_LOCKED;\n\ttimer_remove_callback",
        "\tadlib_music_muted = 0;\n#ifndef __DJGPP__",
    )
    shutdown += source[source.index("\tdos_audio_driver_binary = NULL;"):]
    generate("adlib.c", '''/* AdLib sequencer interface from Chocolate Stunts with an ESP32 PCM sink. */
#include "audio_output.h"
#include "audio.h"
#include "audio_internal.h"
#include "platform.h"
#include "resource_bytes.h"
#include "timing.h"
#include <string.h>

''' + definitions + '''static bool adlib_initializing;

static void adlib_write(legacy_u32 reg, legacy_u32 value)
{
	legacy_u8 byte = (legacy_u8)value;
	if (!adlib_ready || reg >= sizeof(adlib_registers) ||
		(adlib_register_valid[reg] && adlib_registers[reg] == byte)) {
		return;
	}
	adlib_registers[reg] = byte;
	adlib_register_valid[reg] = 1;
	stuntsAudioRegister((legacy_u8)reg, byte, !adlib_initializing);
}

''' + voice_controls + '''legacy_u8 dos_audio_driver_initialize(void)
{
	adlib_ready = stuntsAudioReset();
	memset(adlib_register_valid, 0, sizeof(adlib_register_valid));
	memset(adlib_voices, 0, sizeof(adlib_voices));
	adlib_initializing = true;
	for (legacy_u32 reg = 0; reg < ADLIB_REGISTER_COUNT; ++reg) {
		adlib_write(reg, 0);
	}
	adlib_write(ADLIB_REGISTER_TEST, ADLIB_WAVEFORM_ENABLE);
	adlib_write(ADLIB_REGISTER_NOTE_SELECT, ADLIB_NOTE_SELECT_FLAG);
	adlib_initializing = false;
	return ADLIB_CONTEXTS;
}

''' + voice_interface + "void dos_audio_shutdown(void)\n{\n" + shutdown)


def prepare_demo(core):
    menu = (core / "menu_main.c").read_text()
    menu = replace_once(menu, "MAIN_MENU_IDLE_LIMIT_TICKS 6000", "MAIN_MENU_IDLE_LIMIT_TICKS 3000")
    menu = replace_once(
        menu,
        "\t\tmenu_update_idle_counter(elapsed, MAIN_MENU_IDLE_LIMIT_TICKS);",
        "\t\tif (key == MAIN_MENU_KEY_NONE) {\n"
        "\t\t\tmenu_update_idle_counter(elapsed, MAIN_MENU_IDLE_LIMIT_TICKS);\n"
        "\t\t} else {\n"
        "\t\t\tmenu_idle_counter = 0;\n"
        "\t\t}",
    )
    generate("menu_main.c", menu)

    race = (core / "race.c").read_text()
    race = replace_once(race, '#include "dashboard.h"', '#include <stdio.h>\n#include "attract.h"\n#include "dashboard.h"')
    race = replace_once(
        race,
        '\t\tif (file_load_replay(0, "default") != 0) {\n\t\t\treturn 0;\n\t\t}\n\t\ttrack_setup();',
        '\t\tif (!stuntsLoadDemo() || track_setup() != 0) {\n\t\t\treturn 0;\n\t\t}\n'
        '\t\tputs("STUNTS: playing DEFAULT.RPL");',
    )
    race = replace_once(
        race,
        "\t\tif (dos_kb_get_char() != 0 || race_exit_request != 0 || get_kb_or_joy_flags() != 0) {",
        "\t\tif (dos_kb_get_char() != 0 || get_kb_or_joy_flags() != 0) {\n"
        "\t\t\treturn 1;\n"
        "\t\t}\n"
        "\t\tif (race_exit_request != 0) {\n"
        "\t\t\tstunts_demo_completed = 1;",
    )
    race = replace_once(
        race, '\tAMIGA_NORMAL_RACE_TRACE("run_game begin");',
        '\tAMIGA_NORMAL_RACE_TRACE("run_game begin");\n\tstunts_demo_completed = 0;',
    )
    generate("race.c", race)

    main = (core / "restunts.c").read_text()
    main = replace_once(main, '#include "audio.h"', '#include "attract.h"\n#include "audio.h"')
    main = replace_once(main, "\tlegacy_u8 skip_intro;", "\tlegacy_u8 skip_intro;\n\tlegacy_u8 demo;")
    main = replace_once(main, "\toptions->skip_intro = 0;", "\toptions->skip_intro = 0;\n\toptions->demo = 0;")
    main = replace_once(
        main,
        "\t\tif (strcmp(argv[i], STARTUP_SKIP_INTRO_OPTION) == 0) {",
        '\t\tif (strcmp(argv[i], "--demo") == 0) {\n\t\t\toptions->demo = 1;\n\t\t}\n'
        "\t\tif (strcmp(argv[i], STARTUP_SKIP_INTRO_OPTION) == 0) {",
    )
    main = replace_once(
        main, "\tlegacy_s8 start_in_replay;", "\tlegacy_s8 start_in_replay;\n\tlegacy_u8 demo = startup_options.demo;",
    )
    main = replace_once(
        main,
        "\t\t\tresult = main_menu_select_race(run_menu(), &start_in_replay);",
        "\t\t\tif (demo != 0) {\n"
        "\t\t\t\tidle_expired = 1;\n"
        "\t\t\t\tstart_in_replay = 1;\n"
        "\t\t\t\tresult = 1;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tresult = main_menu_select_race(run_menu(), &start_in_replay);\n"
        "\t\t\t}",
    )
    main = replace_once(
        main,
        "\t\t\taudio_unload();\n\t\t\tif (result == -1) {",
        "\t\t\tif (is_audioloaded != 0) {\n\t\t\t\taudio_unload();\n\t\t\t}\n"
        "\t\t\tif (result == -1) {",
    )
    main = replace_once(
        main,
        "\t\t\tif (result == -1) {\n\t\t\t\treload_track = 0;\n\t\t\t\tbreak;\n\t\t\t}\n\t\t\tmain_menu_run_race",
        "\t\t\tif (result == -1) {\n"
        "\t\t\t\tif (idle_expired != 0) {\n"
        "\t\t\t\t\tdemo = 0;\n"
        "\t\t\t\t\tstartup_options.skip_intro = 1;\n"
        "\t\t\t\t}\n"
        "\t\t\t\treload_track = 0;\n"
        "\t\t\t\tbreak;\n"
        "\t\t\t}\n"
        "\t\t\tmain_menu_run_race",
    )
    main = replace_once(
        main,
        "\t\t\tif (idle_expired != 0) {\n\t\t\t\treload_track = 0;\n\t\t\t\tbreak;\n\t\t\t}",
        "\t\t\tif (idle_expired != 0) {\n"
        "\t\t\t\tdemo = stunts_demo_completed;\n"
        "\t\t\t\tidle_expired = 0;\n"
        "\t\t\t}",
    )
    generate("restunts.c", main)


def main():
    if not UPSTREAM.exists():
        UPSTREAM.parent.mkdir(exist_ok=True)
        subprocess.run(
            ["git", "clone", "--filter=blob:none", "--sparse", "--depth=1", "--branch", TAG,
             "https://github.com/CommonLoon102/restunts-bb11.git", str(UPSTREAM)],
            check=True,
        )
    revision = subprocess.check_output(["git", "-C", str(UPSTREAM), "rev-parse", "HEAD"], text=True).strip()
    if revision != REVISION:
        raise SystemExit(f"Expected Chocolate Stunts {REVISION}, found {revision}")
    if not (UPSTREAM / "third_party/nuked-opl2-lite/opl2.c").is_file():
        subprocess.run(
            ["git", "-C", str(UPSTREAM), "sparse-checkout", "add", "src/restunts", "third_party/nuked-opl2-lite"],
            check=True,
        )
    PORT.mkdir(exist_ok=True)
    src = UPSTREAM / "src/restunts"
    native = src / "platform/sdl3"

    memory = (native / "memory.c").read_text().replace("../../c/platform.h", "platform.h")
    memory = replace_once(
        memory,
        "static legacy_u8 memory[MEMORY_BYTES];",
        '#ifdef ESP_PLATFORM\n#include "esp_attr.h"\nEXT_RAM_BSS_ATTR\n#endif\n'
        "static legacy_u8 memory[MEMORY_BYTES];",
    )
    generate("memory.c", memory)

    fileio = (native / "file.c").read_text().replace("../../c/platform.h", "platform.h")
    fileio = replace_once(
        fileio,
        "size_t length = strlen(source);",
        'extern const char *stunts_data_directory;\n'
        '\tif (source[0] != 0 && source[0] != \'/\') {\n'
        '\t\tchar rooted[FILE_PATH_SIZE];\n'
        '\t\tint length = snprintf(rooted, sizeof(rooted), "%s/%s", stunts_data_directory, source);\n'
        '\t\tif (length < 0 || (size_t)length >= sizeof(rooted)) {\n'
        '\t\t\tfile_error = 1;\n'
        '\t\t\treturn 0;\n'
        '\t\t}\n'
        '\t\treturn resolve_path(rooted, result);\n'
        '\t}\n'
        '\tsize_t length = strlen(source);',
    )
    generate("file.c", fileio)

    # Use the classic no-SDL configuration with the original VGA material palette.
    data = (src / "c/full_data.c").read_text()
    data = replace_once(
        data,
        "#ifdef RESTUNTS_AMIGA\n\t/* Original Amiga stunts DATA",
        "#if defined(RESTUNTS_AMIGA) && !defined(RESTUNTS_ESP32)\n\t/* Original Amiga stunts DATA",
    )
    generate("full_data.c", data)

    # Keep the original instrument channel masks for the nine OPL2 voices.
    engine = (src / "c/audio_engine.c").read_text()
    engine = replace_once(
        engine,
        "#ifdef RESTUNTS_AMIGA\n\t/* AdLib percussion masks",
        "#if defined(RESTUNTS_AMIGA) && !defined(RESTUNTS_ESP32)\n\t/* AdLib percussion masks",
    )
    generate("audio_engine.c", engine)
    prepare_adlib(native)
    prepare_demo(src / "c")


if __name__ == "__main__":
    main()
