// Platform start-up, time, the UI wake-up, the worker pool and the compute task.
#include <algorithm>
#include <deque>
#include <functional>
#include <mutex>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/usb_serial_jtag.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "hal/hal.h"
#include "platform/esp32/board.h"

namespace {

const char* const kTag = "platform";

constexpr int kWorkerCount = 2;
// Workers run network and file code. Their stacks must be in internal RAM:
// anything that touches the flash (settings, /data, an update) turns the
// cache off, PSRAM goes away with it, and IDF asserts on a stack there.
constexpr uint32_t kWorkerStackBytes = 12 * 1024;
constexpr int kWorkerQueueLength = 32;
// hal::compute's task: memory-only work, so its stack can be in PSRAM and costs
// no internal RAM beyond its control block. Created on first use.
constexpr uint32_t kComputeStackBytes = 8 * 1024;

SemaphoreHandle_t uiWake;
QueueHandle_t workQueue;
i2c_master_bus_handle_t i2c;
TaskHandle_t workers[kWorkerCount];

std::mutex computeMutex;
std::deque<std::function<void()>> computeJobs;  // guarded by computeMutex
TaskHandle_t computeHandle;                     // set once, under computeMutex

volatile uint32_t sleepCount;
volatile uint64_t sleepMicros;

// Runs in the idle task with interrupts off, right after a light sleep.
IRAM_ATTR esp_err_t onSleepExit(int64_t sleptMicros, void*) {
    sleepCount = sleepCount + 1;
    sleepMicros = sleepMicros + uint64_t(sleptMicros);
    return ESP_OK;
}

// IDF keeps the chip out of light sleep while a USB host is attached, but it
// decides that from a few milliseconds without start-of-frame packets. A short
// stall of the host is enough, and once the chip sleeps its USB port stops
// answering, the host gives up on it and the console is gone until a reset.
// This holds sleep off until the host has been absent for several seconds.
constexpr int64_t kUsbGraceMicros = 5'000'000;
esp_pm_lock_handle_t usbGraceLock;

void checkUsbHost(void*) {
    static int64_t lastSeen = 0;
    static bool held = true;
    const int64_t now = esp_timer_get_time();
    if (usb_serial_jtag_is_connected()) lastSeen = now;
    const bool hold = now - lastSeen < kUsbGraceMicros;
    if (hold == held) return;
    held = hold;
    if (hold) esp_pm_lock_acquire(usbGraceLock);
    else esp_pm_lock_release(usbGraceLock);
}

void workerTask(void*) {
    for (;;) {
        std::function<void()>* job = nullptr;
        xQueueReceive(workQueue, &job, portMAX_DELAY);
        (*job)();
        delete job;
    }
}

void computeTask(void*) {
    for (;;) {
        std::function<void()> job;
        {
            std::lock_guard lock(computeMutex);
            if (!computeJobs.empty()) {
                job = std::move(computeJobs.front());
                computeJobs.pop_front();
            }
        }
        if (job) job();
        else ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

}  // namespace

namespace board {

i2c_master_bus_handle_t i2cBus() { return i2c; }

void keepInSleep(int pin) { gpio_sleep_sel_dis(gpio_num_t(pin)); }

SleepStats sleepStats() { return {sleepCount, sleepMicros}; }

uint32_t workerStackHeadroom() {
    UBaseType_t least = UINT32_MAX;
    for (const TaskHandle_t task : workers) least = std::min(least, uxTaskGetStackHighWaterMark(task));
    return least;
}

}  // namespace board

namespace hal {

void init() {
    uiWake = xSemaphoreCreateBinary();
    workQueue = xQueueCreate(kWorkerQueueLength, sizeof(std::function<void()>*));
    configASSERT(uiWake && workQueue);

    // Full speed while any task runs, 40 MHz (the crystal) when all are
    // blocked, and light sleep from the idle task.
    esp_pm_config_t pm = {};
    pm.max_freq_mhz = 240;
    pm.min_freq_mhz = 40;
    pm.light_sleep_enable = true;
    ESP_ERROR_CHECK(esp_pm_configure(&pm));
    esp_pm_sleep_cbs_register_config_t callbacks = {};
    callbacks.exit_cb = onSleepExit;
    ESP_ERROR_CHECK(esp_pm_light_sleep_register_cbs(&callbacks));

    ESP_ERROR_CHECK(esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "usb_grace", &usbGraceLock));
    ESP_ERROR_CHECK(esp_pm_lock_acquire(usbGraceLock));
    esp_timer_create_args_t usbTimer = {};
    usbTimer.callback = checkUsbHost;
    usbTimer.name = "usb_grace";
    esp_timer_handle_t usbTimerHandle;
    ESP_ERROR_CHECK(esp_timer_create(&usbTimer, &usbTimerHandle));
    ESP_ERROR_CHECK(esp_timer_start_periodic(usbTimerHandle, 1'000'000));

    ESP_ERROR_CHECK(gpio_install_isr_service(0));

    // The display first: its panel takes 200 ms to wake, while the rest starts.
    board::displayInit();

    i2c_master_bus_config_t bus = {};
    bus.i2c_port = I2C_NUM_0;
    bus.sda_io_num = gpio_num_t(board::kPinI2cSda);
    bus.scl_io_num = gpio_num_t(board::kPinI2cScl);
    bus.clk_source = I2C_CLK_SRC_DEFAULT;
    bus.glitch_ignore_cnt = 7;
    bus.flags.enable_internal_pullup = true;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus, &i2c));
    board::keepInSleep(board::kPinI2cSda);
    board::keepInSleep(board::kPinI2cScl);

    board::touchInit();
    board::buttonsInit();
    board::storageInit();
    board::deviceInit();
    board::audioInit();
    board::mediaInit();
    board::voiceInit();

    for (int i = 0; i < kWorkerCount; ++i) {
        const BaseType_t ok =
            xTaskCreate(workerTask, "worker", kWorkerStackBytes, nullptr, tskIDLE_PRIORITY + 1, &workers[i]);
        configASSERT(ok == pdPASS);
    }
    ESP_LOGI(kTag, "ready");
}

uint32_t millis() { return uint32_t(esp_timer_get_time() / 1000); }

void waitForUi(uint32_t timeoutMs) {
    const TickType_t ticks = timeoutMs == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(timeoutMs);
    xSemaphoreTake(uiWake, ticks);
}

void wakeUi() {
    if (!uiWake) return;
    if (xPortInIsrContext()) {
        BaseType_t higherPriorityWoken = pdFALSE;
        xSemaphoreGiveFromISR(uiWake, &higherPriorityWoken);
        portYIELD_FROM_ISR(higherPriorityWoken);
    } else {
        xSemaphoreGive(uiWake);
    }
}

void sleep(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

void worker(std::function<void()> fn, bool first) {
    auto* job = new std::function<void()>(std::move(fn));
    if (first) xQueueSendToFront(workQueue, &job, portMAX_DELAY);
    else xQueueSend(workQueue, &job, portMAX_DELAY);
}

void compute(std::function<void()> fn) {
    {
        std::lock_guard lock(computeMutex);
        if (computeHandle == nullptr &&
            xTaskCreatePinnedToCoreWithCaps(computeTask, "compute", kComputeStackBytes, nullptr,
                                            tskIDLE_PRIORITY + 1, &computeHandle, tskNO_AFFINITY,
                                            MALLOC_CAP_SPIRAM) != pdPASS) {
            computeHandle = nullptr;
        }
        if (computeHandle != nullptr) {
            computeJobs.push_back(std::move(fn));
            xTaskNotifyGive(computeHandle);
            return;
        }
    }
    ESP_LOGW(kTag, "no memory for the compute task: on a worker");
    worker(std::move(fn));
}

}  // namespace hal
