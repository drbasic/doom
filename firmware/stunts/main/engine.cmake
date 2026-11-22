set(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(STUNTS "${ROOT}/.tools/stunts-upstream/src/restunts")
set(STUNTS_CORE "${STUNTS}/c")
set(STUNTS_OPL "${STUNTS}/../../third_party/nuked-opl2-lite")
set(STUNTS_GENERATED "${ROOT}/.tools/stunts-native-src")
if(NOT EXISTS "${STUNTS_GENERATED}/adlib.c" OR NOT EXISTS "${STUNTS_OPL}/opl2.c")
    message(FATAL_ERROR "Run python3 tools/prepare_stunts.py first")
endif()

# Upstream uses this same C source list for its no-SDL Amiga target.
file(READ "${STUNTS}/dos/full-game-objects.mk" game_objects)
string(REGEX MATCHALL "[a-zA-Z0-9_]+\\.obj" game_objects "${game_objects}")
list(REMOVE_ITEM game_objects dosstart.obj full_data.obj audio_engine.obj restunts.obj race.obj menu_main.obj)
list(REMOVE_DUPLICATES game_objects)
set(STUNTS_SOURCES
    "${STUNTS_GENERATED}/memory.c"
    "${STUNTS_GENERATED}/file.c"
    "${STUNTS_GENERATED}/full_data.c"
    "${STUNTS_GENERATED}/audio_engine.c"
    "${STUNTS_GENERATED}/restunts.c"
    "${STUNTS_GENERATED}/race.c"
    "${STUNTS_GENERATED}/menu_main.c"
    "${STUNTS_GENERATED}/adlib.c"
    "${STUNTS_OPL}/opl2.c")
foreach(object IN LISTS game_objects)
    string(REPLACE ".obj" ".c" source "${object}")
    list(APPEND STUNTS_SOURCES "${STUNTS_CORE}/${source}")
endforeach()
