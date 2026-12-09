# Sources are picked up by directory, so adding a file needs no edit here.
# Directories that do not exist yet or are still empty contribute nothing.
set(source_dirs core gfx gfx/assets ui ui/controls sys sys/shell svc platform/esp32)
set(sources)
# Re-run CMake when files come or go. IDF also evaluates this file in script
# mode to read the requirements, where that option is not allowed.
set(watch)
if(NOT CMAKE_SCRIPT_MODE_FILE)
    set(watch CONFIGURE_DEPENDS)
endif()
foreach(dir ${source_dirs})
    file(GLOB found ${watch} "${CMAKE_CURRENT_LIST_DIR}/${dir}/*.cpp")
    list(APPEND sources ${found})
endforeach()
# Each app has its own directory and may nest further.
file(GLOB_RECURSE found ${watch} "${CMAKE_CURRENT_LIST_DIR}/apps/*.cpp")
list(APPEND sources ${found})
# Vendored C (see THIRD_PARTY_NOTICES.md).
set(vendored "${CMAKE_CURRENT_LIST_DIR}/../third_party/tjpgd/tjpgd.c")

idf_component_register(
    SRCS ${sources} ${vendored}
    INCLUDE_DIRS "."
    PRIV_REQUIRES
        app_update
        esp-tls
        esp_adc
        esp_app_format
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_i2s
        esp_driver_sdmmc
        esp_driver_spi
        esp_driver_usb_serial_jtag
        esp_event
        esp_http_client
        esp_hw_support
        esp_netif
        esp_pm
        esp_psram
        esp_rom
        esp_timer
        esp_wifi
        fatfs
        lwip
        mbedtls
        nvs_flash
        sdmmc
        tcp_transport
        vfs
        wear_levelling
)

target_compile_options(${COMPONENT_LIB} PRIVATE
    -Werror
    $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++20>
)
# Vendored code is built without this project's warnings.
set_source_files_properties(${vendored} PROPERTIES COMPILE_OPTIONS "-w")
