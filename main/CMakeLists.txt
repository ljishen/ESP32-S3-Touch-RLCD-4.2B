# Sources are picked up by directory, so adding a file needs no edit here.
set(source_dirs core gfx gfx/assets ui ui/controls sys sys/shell svc wasm platform/esp32)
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
# micro-ecc (tools/vendor_uecc.sh), with its options in core/uecc_config.h.
set(uecc "${CMAKE_CURRENT_LIST_DIR}/../third_party/micro-ecc")
# WebAssembly Micro Runtime (tools/vendor_wamr.sh) for installed apps, with the
# options in wasm/wamr_config.h and the ESP-IDF platform layer. The vendored
# tree also holds the Linux layer and the other architectures' native-call
# bridges, which the simulator builds. The ESP-IDF layer's espidf_platform.c
# defines nanosleep, openat, readv and other POSIX calls as stubs (most fail
# with ENOSYS) for the whole firmware; nothing links them today, but a new
# caller (std::this_thread::sleep_for uses nanosleep) would get the stub.
set(wamr "${CMAKE_CURRENT_LIST_DIR}/../third_party/wamr/core")
file(GLOB_RECURSE wamr_sources ${watch} "${wamr}/*.c")
list(FILTER wamr_sources EXCLUDE REGEX "/platform/(linux|common/posix)/")
set(wamr_bridge "${wamr}/iwasm/common/arch/invokeNative_xtensa.s")
# This project's replacement for the layer's thread functions.
set(wamr_thread "${CMAKE_CURRENT_LIST_DIR}/platform/esp32/wamr_thread.c")

idf_component_register(
    SRCS ${sources} ${vendored} "${uecc}/uECC.c" ${wamr_sources} ${wamr_bridge} ${wamr_thread}
    INCLUDE_DIRS "."
    PRIV_INCLUDE_DIRS "${wamr}/iwasm/include" "${uecc}"
    PRIV_REQUIRES
        app_update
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
        esp_rom
        esp_timer
        esp_wifi
        fatfs
        mbedtls
        nvs_flash
        pthread
        sdmmc
        tcp_transport
        wear_levelling
)

target_compile_options(${COMPONENT_LIB} PRIVATE
    -Werror
    $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++20>
)
# Vendored code is built without this project's warnings.
set_source_files_properties(${vendored} PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties("${uecc}/uECC.c" PROPERTIES
    COMPILE_OPTIONS "-w;-include;${CMAKE_CURRENT_LIST_DIR}/core/uecc_config.h")
# WAMR's headers stay out of the rest of the component: names like config.h
# and bh_platform.h are its own. It is built for speed: the interpreter is
# where an installed app spends its budget. WASM_MEM_DUAL_BUS_MIRROR puts the
# apps' linear memory in PSRAM (wamr_config.h explains the rest).
set(wamr_includes "${wamr}/iwasm/include;${wamr}/iwasm/common;${wamr}/iwasm/interpreter;${wamr}/shared/platform/esp-idf;${wamr}/shared/platform/include;${wamr}/shared/mem-alloc;${wamr}/shared/utils")
set(wamr_definitions "BUILD_TARGET_XTENSA;BH_PLATFORM_ESP_IDF;WASM_MEM_DUAL_BUS_MIRROR=1")
set_source_files_properties(${wamr_sources} PROPERTIES
    COMPILE_OPTIONS "-w;-include;${CMAKE_CURRENT_LIST_DIR}/wasm/wamr_config.h"
    COMPILE_DEFINITIONS "${wamr_definitions}"
    INCLUDE_DIRECTORIES "${wamr_includes}"
)
set_source_files_properties(${wamr_thread} PROPERTIES
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/wasm/wamr_config.h"
    COMPILE_DEFINITIONS "${wamr_definitions}"
    INCLUDE_DIRECTORIES "${wamr_includes}"
)
# The build is optimised for speed (sdkconfig.defaults), which only the renderer, the
# picture decoder and the board's drivers (display, audio, voice, media) need: the rest
# is built for size, about 300 KB less flash with no change in frame or audio times
# measured on the board.
file(GLOB speed_sources "${CMAKE_CURRENT_LIST_DIR}/gfx/*.cpp" "${CMAKE_CURRENT_LIST_DIR}/platform/esp32/*.cpp")
list(APPEND speed_sources "${CMAKE_CURRENT_LIST_DIR}/svc/photos_decode.cpp")
foreach(source ${sources})
    if(NOT source IN_LIST speed_sources)
        set_source_files_properties(${source} PROPERTIES COMPILE_OPTIONS "-Os")
    endif()
endforeach()
