#include <stdio.h>
#include <string.h>
#include "attract.h"
#include "externs.h"
#include "gamestate.h"
#include "platform.h"
#include "replay.h"
#include "trackdata_layout.h"

legacy_u8 stunts_demo_completed;

legacy_s16 stuntsLoadDemo(void)
{
    legacy_u16 file = dos_file_open("default.rpl", DOS_FILE_OPEN_EXISTING);
    if (!file) {
        puts("STUNTS: DEFAULT.RPL unavailable");
        return 0;
    }

    legacy_u8 header[REPLAY_GAMEINFO_SIZE];
    struct GAMEINFO config = {0};
    if (dos_file_read(file, header, sizeof(header)) == sizeof(header))
        replay_gameinfo_decode(&config, header);

    legacy_u8 extra;
    const legacy_u16 frames = config.game_recordedframes;
    const legacy_s16 valid = frames > 0 && frames <= TRACKDATA_REPLAY_INPUT_BUFFER_SIZE
        && (config.game_framespersec == GAME_FRAME_RATE_LOW || config.game_framespersec == GAME_FRAME_RATE_NORMAL)
        && dos_file_read(file, track_element_map, REPLAY_TRACK_SIZE) == REPLAY_TRACK_SIZE
        && dos_file_read(file, replay_input_buffer, frames) == frames
        && dos_file_read(file, &extra, sizeof(extra)) == 0 && !dos_file_error();
    dos_file_close(file);
    if (!valid) {
        puts("STUNTS: invalid DEFAULT.RPL");
        return 0;
    }

    memcpy(replay_header_buffer, header, sizeof(header));
    memcpy(replay_filename, "DEFAULT", sizeof("DEFAULT"));
    gameconfig = config;
    return 1;
}
