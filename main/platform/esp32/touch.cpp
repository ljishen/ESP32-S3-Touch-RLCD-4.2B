// CST836U capacitive touch on I2C, first contact only.
//
// The controller's interrupt and reset lines are not connected to the ESP32 on
// this board (Waveshare's own board support declares both as not connected and
// polls), so a task polls it: slowly while nothing touches the glass, at
// 100 Hz while a finger is down.
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "hal/hal.h"
#include "platform/esp32/board.h"

namespace {

using hal::touch::Sample;

const char* const kTag = "touch";

constexpr uint16_t kAddress = 0x15;
constexpr int kI2cTimeoutMs = 8;
constexpr TickType_t kActivePeriod = pdMS_TO_TICKS(10);
// Bounds how late a touch-down is noticed; each poll wakes the CPU for well under a millisecond.
constexpr TickType_t kIdlePeriod = pdMS_TO_TICKS(30);
// After a lift the fast rate continues for a while, so the taps of a double tap are not delayed.
constexpr uint32_t kLingerMs = 300;
// A failed read in the middle of a drag must not look like a lift.
constexpr int kErrorsBeforeLift = 3;

constexpr unsigned kQueueSize = 32;  // power of two

i2c_master_dev_handle_t device;
portMUX_TYPE queueLock = portMUX_INITIALIZER_UNLOCKED;
Sample queue[kQueueSize];
unsigned queueHead;  // next to read
unsigned queueCount;
bool queuedDown;     // state of the newest queued sample
board::TouchStats stats;

void push(const Sample& sample) {
    portENTER_CRITICAL(&queueLock);
    const bool edge = sample.down != queuedDown;
    queuedDown = sample.down;
    if (queueCount == kQueueSize) {
        if (!edge) {
            // The reader is behind: a newer position replaces the newest queued one.
            --queueCount;
        } else {
            ++queueHead;
            --queueCount;
        }
    }
    queue[(queueHead + queueCount) % kQueueSize] = sample;
    ++queueCount;
    portEXIT_CRITICAL(&queueLock);
    if (edge) hal::wakeUi();
}

enum class Read { Down, Up, Error };

// The controller wants a STOP between the register address and the data, so
// each block is a write followed by a separate read. Two blocks of 5 bytes
// cover the first contact: count at 2, x at 3..4, y at 5..6.
Read readPanel(int& x, int& y) {
    uint8_t report[10] = {};
    for (uint8_t offset = 0; offset < sizeof(report); offset += 5) {
        if (i2c_master_transmit(device, &offset, 1, kI2cTimeoutMs) != ESP_OK ||
            i2c_master_receive(device, report + offset, 5, kI2cTimeoutMs) != ESP_OK) {
            return Read::Error;
        }
        if (offset == 0 && (report[2] & 0x0F) == 0) return Read::Up;
    }
    if (report[3] & 0x40) return Read::Up;  // lift event of the first contact
    x = (report[3] & 0x0F) << 8 | report[4];
    y = (report[5] & 0x0F) << 8 | report[6];
    // The glass reads short near its lower-left corner (Waveshare's correction).
    if (x < 140 && y > 200) y += (140 - x) * (y - 200) * 60 / (140 * 95);
    if (x > hal::kScreenWidth - 1) x = hal::kScreenWidth - 1;
    if (y > hal::kScreenHeight - 1) y = hal::kScreenHeight - 1;
    return Read::Down;
}

void touchTask(void*) {
    bool down = false;
    int16_t lastX = 0;
    int16_t lastY = 0;
    int errors = 0;
    uint32_t lastContactMs = 0;
    bool lingering = false;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        int x = 0;
        int y = 0;
        const int64_t start = esp_timer_get_time();
        Read result = readPanel(x, y);
        const uint32_t took = uint32_t(esp_timer_get_time() - start);
        const uint32_t now = hal::millis();
        ++stats.polls;
        stats.lastReadMicros = took;
        if (took > stats.maxReadMicros) stats.maxReadMicros = took;
        if (result == Read::Error) {
            ++stats.errors;
            if (down && ++errors < kErrorsBeforeLift) {
                result = Read::Down;
                x = lastX;
                y = lastY;
            }
        } else {
            errors = 0;
        }

        if (result == Read::Down) {
            if (!down || x != lastX || y != lastY) push({true, int16_t(x), int16_t(y), now});
            down = true;
            lastX = int16_t(x);
            lastY = int16_t(y);
            lastContactMs = now;
            lingering = true;
        } else if (down) {
            push({false, lastX, lastY, now});
            down = false;
        }
        if (lingering && !down && now - lastContactMs >= kLingerMs) lingering = false;
        vTaskDelayUntil(&wake, lingering ? kActivePeriod : kIdlePeriod);
    }
}

}  // namespace

namespace board {

void touchInit() {
    i2c_device_config_t config = {};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = kAddress;
    config.scl_speed_hz = 400000;
    if (i2c_master_probe(i2cBus(), kAddress, 30) != ESP_OK ||
        i2c_master_bus_add_device(i2cBus(), &config, &device) != ESP_OK) {
        ESP_LOGE(kTag, "CST836U does not answer at 0x%02X; touch is off", kAddress);
        return;
    }
    stats.present = true;
    xTaskCreate(touchTask, "touch", 3072, nullptr, 10, nullptr);
    ESP_LOGI(kTag, "CST836U ready");
}

TouchStats touchStats() { return stats; }

}  // namespace board

namespace hal::touch {

bool read(Sample& out) {
    portENTER_CRITICAL(&queueLock);
    const bool any = queueCount > 0;
    if (any) {
        out = queue[queueHead % kQueueSize];
        ++queueHead;
        --queueCount;
    }
    portEXIT_CRITICAL(&queueLock);
    return any;
}

void inject(const Sample& sample) { push(sample); }

}  // namespace hal::touch
