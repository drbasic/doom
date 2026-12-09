set(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(HUB "${ROOT}/lib/HUB75/src")
set(RENFS "${ROOT}/.tools/renfs/port/src")
file(GLOB RENFS_SOURCES "${RENFS}/*.c")
list(FILTER RENFS_SOURCES EXCLUDE REGEX "/(main|video|audio|ffdev|config)\\.c$")
idf_component_register(
    SRCS main.cpp platform.c panic_trace.c ${RENFS_SOURCES}
         "${ROOT}/.tools/renfs-esp32/config.c"
         "${ROOT}/lib/ArcadeLog/src/arcade_log.cpp" "${ROOT}/lib/ArcadeLog/src/arcade_log_network.cpp"
         "${HUB}/ESP32-HUB75-MatrixPanel-I2S-DMA.cpp"
         "${HUB}/ESP32-HUB75-MatrixPanel-leddrivers.cpp"
         "${HUB}/platforms/esp32s3/gdma_lcd_parallel16.cpp"
    INCLUDE_DIRS . compat "${ROOT}/.tools" "${ROOT}/lib/ArcadeLog/src" "${HUB}" "${ROOT}/src" "${ROOT}/lib/GamepadLink/src" "${ROOT}/lib/ArcadeBoot/src"
    LDFRAGMENTS renfs_memory.lf
    REQUIRES xtensa app_update esp_driver_uart esp_driver_gpio esp_driver_spi esp_driver_sdspi esp_timer esp_lcd esp_psram
             esp_hw_support fatfs sdmmc esp_wifi esp_http_server esp_event esp_netif nvs_flash log
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE NO_GFX=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -fwrapv "-idirafter${RENFS}")
target_compile_options(${COMPONENT_LIB} PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:-include${ROOT}/firmware/quake/main/matrix_cpp_compat.h>")

target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler" "-Wl,--wrap=file_load")
