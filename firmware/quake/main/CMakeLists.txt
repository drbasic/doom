set(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(QUAKE "${ROOT}/.tools/quake-matrix-src")
if(NOT EXISTS "${QUAKE}/quake/quakedef.h")
    message(FATAL_ERROR "Run python3 tools/prepare_quake.py first")
endif()
file(GLOB ENGINE "${QUAKE}/quake/*.c")
set(PORT "${QUAKE}/main")
set(HUB "${ROOT}/lib/HUB75/src")
idf_component_register(SRCS ${ENGINE}
    "${PORT}/esp_main.c" "${PORT}/esp_graphics.c" "${PORT}/esp_extmem.c"
    "${PORT}/esp_audio.c" "${PORT}/esp_input.c" "${PORT}/esp_hid_parser.c"
    "${PORT}/esp_parallel.c" "${PORT}/esp_printf.c" "${PORT}/font8x8.c"
    matrix_display.cpp matrix_input.cpp matrix_photo.cpp matrix_frame.c matrix_board.c matrix_pak.c matrix_arcade.c
    "${ROOT}/lib/ArcadeLog/src/arcade_log.cpp" "${ROOT}/lib/ArcadeLog/src/arcade_log_network.cpp"
    "${HUB}/ESP32-HUB75-MatrixPanel-I2S-DMA.cpp"
    "${HUB}/ESP32-HUB75-MatrixPanel-leddrivers.cpp"
    "${HUB}/platforms/esp32s3/gdma_lcd_parallel16.cpp"
    INCLUDE_DIRS . "${ROOT}/.tools" "${ROOT}/lib/ArcadeLog/src" "${PORT}/port" "${PORT}" "${QUAKE}/quake" "${HUB}" "${ROOT}/src" "${ROOT}/lib/GamepadLink/src" "${ROOT}/lib/ArcadeBoot/src"
    REQUIRES esp_driver_spi esp_driver_gpio esp_driver_i2c esp_driver_uart esp_driver_usb_serial_jtag
    esp_driver_i2s esp_driver_sdmmc esp_driver_sdspi sdmmc fatfs esp_partition esp_psram esp_timer nvs_flash esp_lcd esp_hw_support app_update esp_wifi esp_http_server esp_event esp_netif log)
target_compile_definitions(${COMPONENT_LIB} PRIVATE BOARD=BOARD_GENERIC NO_GFX=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error -fno-strict-aliasing)
target_compile_options(${COMPONENT_LIB} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-include${CMAKE_CURRENT_LIST_DIR}/matrix_cpp_compat.h>")
set_source_files_properties(${ENGINE} PROPERTIES COMPILE_OPTIONS "-O2;-fpermissive;-Wno-error;-w;-fno-strict-aliasing")
set_source_files_properties("${QUAKE}/quake/d_scan.c" "${QUAKE}/quake/d_polyse.c" PROPERTIES COMPILE_OPTIONS "-O3;-fpermissive;-Wno-error;-w;-fno-strict-aliasing")
