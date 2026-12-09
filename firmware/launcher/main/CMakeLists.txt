set(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(HUB "${ROOT}/lib/HUB75/src")
idf_component_register(SRCS main.cpp launcher_screen.cpp sd_transfer.cpp visual_effects.cpp model_demo.cpp ray_demo.cpp c64_core.c wifi_update.cpp
    "${ROOT}/lib/ArcadeLog/src/arcade_log.cpp" "${ROOT}/lib/ArcadeLog/src/arcade_log_network.cpp"
    "${ROOT}/.tools/quake-matrix-src/main/font8x8.c"
    "${HUB}/ESP32-HUB75-MatrixPanel-I2S-DMA.cpp"
    "${HUB}/ESP32-HUB75-MatrixPanel-leddrivers.cpp"
    "${HUB}/platforms/esp32s3/gdma_lcd_parallel16.cpp"
    INCLUDE_DIRS . "${ROOT}/lib/ArcadeLog/src" "${ROOT}/.tools" "${ROOT}/.tools/c64-chips" "${ROOT}/firmware/quake/main" "${HUB}" "${ROOT}/src" "${ROOT}/lib/GamepadLink/src" "${ROOT}/lib/ArcadeBoot/src"
    REQUIRES esp_driver_spi esp_driver_gpio esp_driver_uart esp_driver_usb_serial_jtag fatfs sdmmc esp_driver_sdspi esp_partition esp_psram esp_timer nvs_flash app_update esp_lcd esp_hw_support mbedtls esp_wifi esp_event esp_netif esp_http_server log)
target_compile_definitions(${COMPONENT_LIB} PRIVATE NO_GFX=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error "$<$<COMPILE_LANGUAGE:CXX>:-include${ROOT}/firmware/quake/main/matrix_cpp_compat.h>")

set_source_files_properties(c64_core.c PROPERTIES COMPILE_OPTIONS "-O3")
