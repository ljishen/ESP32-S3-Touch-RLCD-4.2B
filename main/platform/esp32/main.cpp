// The device's entry point: brings up the platform, starts the system and runs
// the UI loop on the main task, with the debug console on USB Serial/JTAG.
#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "hal/device.h"
#include "hal/hal.h"
#include "platform/esp32/board.h"
#include "sys/boot.h"
#include "sys/console.h"
#include "sys/runtime.h"
#include "sys/ui_loop.h"
#include "wasm/package.h"

namespace {

constexpr size_t kMaxLineLength = 512;  // room for a URL or a banner text
constexpr UBaseType_t kUiPriority = tskIDLE_PRIORITY + 3;

class UsbWriter : public sys::console::Writer {
public:
    void line(std::string_view text) override { board::consoleLine(text); }
};

// Collects lines from the USB port and hands each to the UI thread, where the
// console's handlers are allowed to touch the UI.
void consoleTask(void*) {
    std::string line;
    for (;;) {
        char c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
        if (c != '\n' && c != '\r') {
            if (line.size() < kMaxLineLength) line += c;
            continue;
        }
        if (line.empty()) continue;
        sys::post([text = std::move(line)] {
            UsbWriter out;
            sys::console::feed(text.c_str(), out);
        });
        line.clear();
    }
}

}  // namespace

namespace board {

// Straight to the port's driver, not through stdio: the VFS layer under stdio
// refuses a write whenever the driver has just seen a few ticks without a USB
// frame (which happens with a host attached each time the scheduler catches up
// on held ticks: a flash write, a task list), and after one slow write it
// drops characters while still reporting success. A reply that goes missing
// stalls whatever is driving the console, so each piece is offered until the
// driver has queued it. stdout stays locked meanwhile, so the line is not
// split by a log line.
void consoleLine(std::string_view text) {
    constexpr size_t kPiece = 1024;  // well inside the driver's 4096-byte queue
    std::string line(text);
    line += "\r\n";
    flockfile(stdout);
    fflush(stdout);
    size_t sent = 0;
    for (int attempt = 0; sent < line.size() && attempt < 50; ++attempt) {
        const size_t piece = std::min(kPiece, line.size() - sent);
        sent += size_t(usb_serial_jtag_write_bytes(line.data() + sent, piece, pdMS_TO_TICKS(100)));
    }
    funlockfile(stdout);
}

}  // namespace board

extern "C" void app_main() {
    usb_serial_jtag_driver_config_t usb = {};
    usb.tx_buffer_size = 4096;
    usb.rx_buffer_size = 1024;
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();

    hal::init();
    wasm::installApps();
    sys::boot();
    board::registerDiagnostics();

    const BaseType_t ok = xTaskCreate(consoleTask, "console", 3072, nullptr, 5, nullptr);
    configASSERT(ok == pdPASS);
    ESP_LOGI("main", "%s %s", hal::sys::model(), hal::sys::version());
    // Above the workers (priority 1, either core): a TLS handshake or a photo
    // decode would otherwise share core 0 with the frame being drawn, tick by tick.
    vTaskPrioritySet(nullptr, kUiPriority);
    board::displayOn();
    sys::run();
}
