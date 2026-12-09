include("${CMAKE_CURRENT_LIST_DIR}/engine.cmake")
set(HUB "${ROOT}/lib/HUB75/src")
idf_component_register(
    SRCS ${STUNTS_SOURCES} platform.c audio_output.c attract.c board.cpp
        "${ROOT}/lib/ArcadeLog/src/arcade_log.cpp" "${ROOT}/lib/ArcadeLog/src/arcade_log_network.cpp"
    "${HUB}/ESP32-HUB75-MatrixPanel-I2S-DMA.cpp"
        "${HUB}/ESP32-HUB75-MatrixPanel-leddrivers.cpp"
        "${HUB}/platforms/esp32s3/gdma_lcd_parallel16.cpp"
    INCLUDE_DIRS . "${ROOT}/.tools" "${ROOT}/lib/ArcadeLog/src" "${HUB}" "${ROOT}/src" "${STUNTS_OPL}"
        "${ROOT}/lib/GamepadLink/src" "${ROOT}/lib/ArcadeBoot/src"
    LDFRAGMENTS audio.lf
    REQUIRES esp_driver_spi esp_driver_gpio esp_driver_uart esp_driver_sdspi esp_driver_i2c esp_driver_i2s
        sdmmc fatfs esp_partition esp_psram esp_timer nvs_flash esp_lcd esp_hw_support app_update esp_wifi esp_http_server esp_event esp_netif log)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    NO_GFX=1 RESTUNTS_FULL RESTUNTS_AMIGA RESTUNTS_ESP32 RESTUNTS_GIT_HASH="b9b5657")
target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wno-error
    "$<$<COMPILE_LANGUAGE:C>:-I${STUNTS_CORE};-fsigned-char;-fno-strict-aliasing;-Wno-pointer-sign>"
    "$<$<COMPILE_LANGUAGE:CXX>:-include${ROOT}/firmware/quake/main/matrix_cpp_compat.h>")
set_source_files_properties("${STUNTS_OPL}/opl2.c" PROPERTIES COMPILE_OPTIONS -O3)
