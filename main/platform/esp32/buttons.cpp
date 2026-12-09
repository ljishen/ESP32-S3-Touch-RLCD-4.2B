// BOOT (GPIO0) and KEY (GPIO18): active low with internal pull-ups.
//
// Each pin raises a low-level interrupt, which also wakes the chip from light
// sleep. The interrupt handler turns the interrupt off and hands over to a
// task, which samples the pins every few milliseconds until both are released
// and then turns the interrupts back on. Nothing runs while no button is held.
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "hal/hal.h"
#include "platform/esp32/board.h"

namespace {

using hal::buttons::Action;
using hal::buttons::Button;
using hal::buttons::Event;

constexpr uint32_t kDebounceMs = 20;
constexpr uint32_t kLongPressMs = 600;
constexpr TickType_t kSamplePeriod = pdMS_TO_TICKS(5);

struct Key {
    gpio_num_t pin;
    Button button;
    volatile bool armed = true;  // interrupt on; cleared by the handler
    bool pressed = false;   // debounced state
    bool changing = false;  // raw level differs from the debounced state
    bool longFired = false;
    uint32_t changeMs = 0;
    uint32_t pressMs = 0;
};

Key keys[] = {
    {gpio_num_t(board::kPinButtonBoot), Button::Home},
    {gpio_num_t(board::kPinButtonKey), Button::Side},
};

constexpr unsigned kQueueSize = 8;  // power of two
portMUX_TYPE queueLock = portMUX_INITIALIZER_UNLOCKED;
Event queue[kQueueSize];
unsigned queueHead;
unsigned queueCount;
TaskHandle_t task;

void push(const Event& event) {
    portENTER_CRITICAL(&queueLock);
    if (queueCount == kQueueSize) {
        ++queueHead;
        --queueCount;
    }
    queue[(queueHead + queueCount) % kQueueSize] = event;
    ++queueCount;
    portEXIT_CRITICAL(&queueLock);
    hal::wakeUi();
}

void onLow(void* arg) {
    // A level interrupt repeats for as long as the button is held; the task re-arms it.
    Key& key = *static_cast<Key*>(arg);
    gpio_intr_disable(key.pin);
    key.armed = false;
    BaseType_t higherPriorityWoken = pdFALSE;
    vTaskNotifyGiveFromISR(task, &higherPriorityWoken);
    portYIELD_FROM_ISR(higherPriorityWoken);
}

// Advances one key; returns true while it needs further sampling.
bool step(Key& key, uint32_t now) {
    const bool low = gpio_get_level(key.pin) == 0;
    if (low != key.pressed) {
        if (!key.changing) {
            key.changing = true;
            key.changeMs = now;
        } else if (now - key.changeMs >= kDebounceMs) {
            key.changing = false;
            key.pressed = low;
            if (low) {
                key.pressMs = key.changeMs;
                key.longFired = false;
            } else if (!key.longFired) {
                push({key.button, Action::Press});
            }
        }
    } else {
        key.changing = false;
    }
    if (key.pressed && !key.longFired && now - key.pressMs >= kLongPressMs) {
        key.longFired = true;
        push({key.button, Action::LongPress});
    }
    return key.pressed || key.changing;
}

void buttonTask(void*) {
    for (;;) {
        bool busy = false;
        const uint32_t now = hal::millis();
        for (Key& key : keys) {
            const bool active = step(key, now);
            if (!active && !key.armed) {
                key.armed = true;
                gpio_intr_enable(key.pin);
            }
            busy |= active;
        }
        ulTaskNotifyTake(pdTRUE, busy ? kSamplePeriod : portMAX_DELAY);
    }
}

}  // namespace

namespace board {

void buttonsInit() {
    for (Key& key : keys) {
        gpio_config_t config = {};
        config.pin_bit_mask = 1ULL << key.pin;
        config.mode = GPIO_MODE_INPUT;
        config.pull_up_en = GPIO_PULLUP_ENABLE;
        config.intr_type = GPIO_INTR_LOW_LEVEL;
        ESP_ERROR_CHECK(gpio_config(&config));
        keepInSleep(key.pin);
        ESP_ERROR_CHECK(gpio_wakeup_enable(key.pin, GPIO_INTR_LOW_LEVEL));
    }
    xTaskCreate(buttonTask, "buttons", 3072, nullptr, 10, &task);
    for (Key& key : keys) ESP_ERROR_CHECK(gpio_isr_handler_add(key.pin, onLow, &key));
    ESP_ERROR_CHECK(esp_sleep_enable_gpio_wakeup());
}

}  // namespace board

namespace hal::buttons {

bool poll(Event& out) {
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

void inject(const Event& event) { push(event); }

}  // namespace hal::buttons
