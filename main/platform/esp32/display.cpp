// ST7305 reflective LCD, 400x300, 1 bit per pixel, on SPI.
//
// The controller's memory is rotated relative to the screen. Its "rows" are
// pairs of screen columns (200 of them) and each holds 75 bytes; a byte covers
// a cell of 2 columns x 4 rows, bottom of the screen first:
//
//   index = (x / 2) * 75 + (299 - y) / 4
//   mask  = 0x80 >> (2 * ((299 - y) % 4) + (x % 2))        bit set = white
//
// So a partial update is always a full-height strip of column pairs. present()
// diffs the new frame against the last one, converts the changed byte columns
// and sends one strip. A strip past kPollingMaxBytes goes by DMA while the
// caller goes on (a whole frame is 3 ms at 40 MHz); everything that uses the
// bus or the native buffer next waits for it first.
#include <cstring>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "hal/hal.h"
#include "platform/esp32/board.h"

namespace {

const char* const kTag = "display";

constexpr spi_host_device_t kHost = SPI2_HOST;
// The datasheet's limit for writes is 33 MHz (30 ns period). The SPI clock
// divides 80 MHz, so the choices are 40 or 26.7 MHz; 40 MHz is what the
// vendor's own driver runs this panel at.
constexpr int kClockHz = 40'000'000;

constexpr int kWidth = hal::kScreenWidth;
constexpr int kHeight = hal::kScreenHeight;
constexpr int kStride = hal::kScreenStride;
constexpr int kFrameBytes = kStride * kHeight;  // 15000
constexpr int kPairs = kWidth / 2;              // controller rows
constexpr int kPairBytes = kHeight / 4;         // bytes per controller row
constexpr int kNativeBytes = kPairs * kPairBytes;
static_assert(kFrameBytes % 4 == 0 && kNativeBytes == 15000);

// Transfers up to this size are polled: at 40 MHz they finish sooner than an
// interrupt and a task switch would take. A longer strip is queued for the
// DMA, and present() returns while it goes (finishSending).
constexpr size_t kPollingMaxBytes = 2048;

constexpr uint8_t kCmdSleepOut = 0x11;
constexpr uint8_t kCmdDisplayOn = 0x29;
constexpr uint8_t kCmdColumnWindow = 0x2A;  // along the 75 bytes of a pair
constexpr uint8_t kCmdRowWindow = 0x2B;     // column pairs
constexpr uint8_t kCmdWriteMemory = 0x2C;
constexpr uint8_t kCmdHighPower = 0x38;
constexpr uint8_t kCmdLowPower = 0x39;

// Frame rates (datasheet 8.2.3 and 8.2.23). The oscillator setting D8h picks
// the range and B2h bit 4 (HFRA) doubles it: 0xA6 gives 16 or 32 Hz, 0x80
// gives 25.5 or 51 Hz. B2h bits 2..0 (LFRA) set the low power rate:
// 0.25 Hz << LFRA, up to 8 Hz.
//
// Active is 32 Hz: the panel maker's oscillator setting for this glass with
// HFRA on (their driver leaves it off and runs at 16 Hz). The panel also runs
// at 51 Hz (how it looks was not judged), but that leaves 19.6 ms for a frame,
// and some apps' zooms take longer: with a 20 ms beat, 92 of 170 frames came
// late opening and closing Calendar, 22 of 180 for Photos and 14 of 180 for
// Weather. With the 31 ms beat of 32 Hz none did.
// Idle is 1 Hz, measured on the board as one refresh every 1.02 s with the
// booster running 43% of the time; at 2 Hz it runs 87% and at 8 Hz always.
// A frame presented in Idle shows at the next refresh, up to a second later.
constexpr uint8_t kOscillator = 0xA6;
constexpr uint8_t kFrameRate = 0x10 | 0x02;

struct InitCommand {
    uint8_t command;
    uint8_t count;
    uint8_t params[10];
};

// The panel maker's sequence for this glass; only D8h and B2h differ (above).
constexpr InitCommand kInitBeforeSleepOut[] = {
    {0xD6, 2, {0x17, 0x02}},              // NVM load control
    {0xD1, 1, {0x01}},                    // booster on
    {0xC0, 2, {0x11, 0x04}},              // gate voltages
    {0xC1, 4, {0x41, 0x41, 0x41, 0x41}},  // VSHP
    {0xC2, 4, {0x19, 0x19, 0x19, 0x19}},  // VSLP
    {0xC4, 4, {0x41, 0x41, 0x41, 0x41}},  // VSHN
    {0xC5, 4, {0x19, 0x19, 0x19, 0x19}},  // VSLN
    {0xD8, 2, {kOscillator, 0xE9}},
    {0xB2, 1, {kFrameRate}},
    {0xB3, 10, {0xE5, 0xF6, 0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45}},  // gate EQ, high power
    {0xB4, 8, {0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45}},               // gate EQ, low power
    {0x62, 3, {0x32, 0x03, 0x1F}},        // gate timing
    {0xB7, 1, {0x13}},                    // source EQ
    {0xB0, 1, {0x64}},                    // 100 x 4 = 400 gate lines
};
constexpr InitCommand kInitAfterSleepOut[] = {
    {0xC9, 1, {0x00}},        // use the first set of source voltages
    {0x36, 1, {0x48}},        // memory access order
    {0x3A, 1, {0x11}},        // data format: 3 bytes per 24 bits
    {0xB9, 1, {0x20}},        // monochrome
    {0xB8, 1, {0x29}},        // panel layout
    {0x21, 0, {}},            // inversion on: a set bit is white
    {0x34, 0, {}},            // tearing effect output off (the pin is not wired)
    {0xD0, 1, {0xFF}},        // auto power down
    {kCmdHighPower, 0, {}},
};

spi_device_handle_t spi;
SemaphoreHandle_t mutex;
TickType_t sleepOutAt;
spi_transaction_t sending;  // the strip on its way, while `inFlight`
bool inFlight;
uint8_t* native;  // what the panel holds, in its layout (DMA-capable)
uint8_t* shadow;  // the same frame as it appears, row-major, 1 = black
uint32_t errors;
hal::display::Mode mode = hal::display::Mode::Active;

// spread[b]: the four pixel pairs of a row-major byte, each moved to the top
// two bits of its own byte (byte j = column pair j of the eight columns).
uint32_t spread[256];

struct Lock {
    Lock() { xSemaphoreTake(mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(mutex); }
};

// Waits for the strip present() left on its way. Under the lock, before any
// command: sendCommand drives DC low, which in the middle of the strip would
// turn its data into commands; and the strip is read from `native`.
void finishSending() {
    if (!inFlight) return;
    inFlight = false;
    spi_transaction_t* done = nullptr;
    const esp_err_t err = spi_device_get_trans_result(spi, &done, portMAX_DELAY);
    if (err == ESP_OK) return;
    ++errors;
    ESP_LOGE(kTag, "SPI transfer of a strip failed: %s", esp_err_to_name(err));
}

void transmit(spi_transaction_t& t, size_t bytes) {
    const esp_err_t err = spi_device_polling_transmit(spi, &t);
    if (err == ESP_OK) return;
    ++errors;
    ESP_LOGE(kTag, "SPI transfer of %u bytes failed: %s", unsigned(bytes), esp_err_to_name(err));
}

void sendCommand(uint8_t command) {
    gpio_set_level(gpio_num_t(board::kPinLcdDc), 0);
    spi_transaction_t t = {};
    t.flags = SPI_TRANS_USE_TXDATA;
    t.length = 8;
    t.tx_data[0] = command;
    transmit(t, 1);
}

void sendData(const uint8_t* data, size_t count) {
    if (count == 0) return;
    gpio_set_level(gpio_num_t(board::kPinLcdDc), 1);
    spi_transaction_t t = {};
    t.length = count * 8;
    if (count <= sizeof(t.tx_data)) {
        // Avoids the driver's bounce buffer when the caller's bytes are not in DMA-capable memory.
        t.flags = SPI_TRANS_USE_TXDATA;
        memcpy(t.tx_data, data, count);
    } else {
        t.tx_buffer = data;
    }
    transmit(t, count);
}

void sendCommand(uint8_t command, const uint8_t* params, size_t count) {
    sendCommand(command);
    sendData(params, count);
}

// Writes column pairs first..last from the native buffer to the panel. A
// strip past kPollingMaxBytes is left on its way (finishSending). The display
// is the bus's only device, so the bus is not acquired: a queued transfer
// would hold it across tasks.
void sendPairs(int first, int last) {
    // Bytes of a pair are addressed three to a controller column: 0x12..0x2A is 25 columns.
    const uint8_t columns[] = {0x12, 0x2A};
    const uint8_t rows[] = {uint8_t(first), uint8_t(last)};
    sendCommand(kCmdColumnWindow, columns, sizeof(columns));
    sendCommand(kCmdRowWindow, rows, sizeof(rows));
    sendCommand(kCmdWriteMemory);
    const size_t count = size_t(last - first + 1) * kPairBytes;
    if (count <= kPollingMaxBytes) return sendData(native + first * kPairBytes, count);
    gpio_set_level(gpio_num_t(board::kPinLcdDc), 1);
    sending = {};
    sending.length = count * 8;
    sending.tx_buffer = native + first * kPairBytes;
    const esp_err_t err = spi_device_queue_trans(spi, &sending, portMAX_DELAY);
    if (err == ESP_OK) {
        inFlight = true;
        return;
    }
    ++errors;
    ESP_LOGE(kTag, "SPI transfer of %u bytes failed: %s", unsigned(count), esp_err_to_name(err));
}

// Converts byte columns c0..c1 (8 screen columns each) of `pixels` into the
// native buffer and records them in the shadow. `invert` is 0xFF for the dark
// appearance. Works a 4-row cell at a time: four table lookups give the four
// native bytes (one per column pair) of that cell.
void convertColumns(const uint8_t* pixels, uint32_t invert, int c0, int c1) {
    // A set native bit is white, so ink is flipped unless the appearance is inverted.
    const uint32_t flip = invert ? 0 : 0xFFFFFFFF;
    for (int k = 0; k < kPairBytes; ++k) {
        // The cell's rows from its top one down; the bottom row fills the high bits.
        const uint8_t* src = pixels + (kHeight - 4 - 4 * k) * kStride;
        uint8_t* dst = native + c0 * 4 * kPairBytes + k;
        for (int c = c0; c <= c1; ++c, dst += 4 * kPairBytes) {
            const uint32_t cell = (spread[src[c + 3 * kStride]] | spread[src[c + 2 * kStride]] >> 2 |
                                   spread[src[c + kStride]] >> 4 | spread[src[c]] >> 6) ^ flip;
            dst[0] = uint8_t(cell);
            dst[kPairBytes] = uint8_t(cell >> 8);
            dst[2 * kPairBytes] = uint8_t(cell >> 16);
            dst[3 * kPairBytes] = uint8_t(cell >> 24);
        }
    }
    if (pixels == shadow) return;
    const size_t count = size_t(c1 - c0 + 1);
    if (!invert && count == size_t(kStride)) {
        memcpy(shadow, pixels, kFrameBytes);
        return;
    }
    for (int offset = c0; offset < kFrameBytes; offset += kStride) {
        if (!invert) {
            memcpy(shadow + offset, pixels + offset, count);
        } else {
            for (size_t i = 0; i < count; ++i) shadow[offset + i] = pixels[offset + i] ^ 0xFF;
        }
    }
}

// Finds the screen columns that differ between `pixels` (with `invert`
// applied) and the shadow. Returns false if the frames are equal.
bool changedColumns(const uint8_t* pixels, uint32_t invert, int& firstX, int& lastX) {
    // ORs the difference of all rows into one row. Two rows are 25 words, so
    // the frame is walked a word at a time when the caller's buffer allows it:
    // down one word column after another, which keeps the sum in a register.
    alignas(4) uint8_t changed[2 * kStride] = {};
    if ((uintptr_t(pixels) & 3) == 0) {
        using Word = uint32_t __attribute__((may_alias));
        constexpr int kWords = 2 * kStride / 4;
        constexpr int kWordRows = kHeight / 2;
        static_assert(kWordRows % 5 == 0);
        const Word* a = reinterpret_cast<const Word*>(pixels);
        const Word* b = reinterpret_cast<const Word*>(shadow);
        Word* out = reinterpret_cast<Word*>(changed);
        for (int w = 0; w < kWords; ++w, ++a, ++b) {
            uint32_t same = 0xFFFFFFFF;  // bits equal in every row
            uint32_t differ = 0;         // bits different in some row
            const Word* pa = a;
            const Word* pb = b;
            for (int row = 0; row < kWordRows; row += 5, pa += 5 * kWords, pb += 5 * kWords) {
                const uint32_t d0 = pa[0] ^ pb[0];
                const uint32_t d1 = pa[kWords] ^ pb[kWords];
                const uint32_t d2 = pa[2 * kWords] ^ pb[2 * kWords];
                const uint32_t d3 = pa[3 * kWords] ^ pb[3 * kWords];
                const uint32_t d4 = pa[4 * kWords] ^ pb[4 * kWords];
                differ |= d0 | d1 | d2 | d3 | d4;
                same &= d0 & d1 & d2 & d3 & d4;
            }
            // Inverted, a column is unchanged only where every row differs from the shadow.
            out[w] = invert ? ~same : differ;
        }
    } else {
        for (int i = 0; i < kFrameBytes; ++i) changed[i % (2 * kStride)] |= pixels[i] ^ shadow[i] ^ invert;
    }
    int c0 = -1;
    int c1 = -1;
    for (int c = 0; c < kStride; ++c) {
        changed[c] |= changed[c + kStride];
        if (changed[c] == 0) continue;
        if (c0 < 0) c0 = c;
        c1 = c;
    }
    if (c0 < 0) return false;
    firstX = c0 * 8 + (__builtin_clz(changed[c0]) - 24);
    lastX = c1 * 8 + 7 - __builtin_ctz(changed[c1]);
    return true;
}

void reset() {
    const gpio_num_t pin = gpio_num_t(board::kPinLcdReset);
    gpio_set_level(pin, 1);
    vTaskDelay(pdMS_TO_TICKS(50));
    gpio_set_level(pin, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(pin, 1);
    vTaskDelay(pdMS_TO_TICKS(50));
}

}  // namespace

namespace board {

void displayInit() {
    mutex = xSemaphoreCreateMutex();
    native = static_cast<uint8_t*>(heap_caps_malloc(kNativeBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    // Internal RAM as well: the shadow is read in full on every present().
    shadow = static_cast<uint8_t*>(heap_caps_aligned_alloc(4, kFrameBytes, MALLOC_CAP_INTERNAL));
    configASSERT(mutex && native && shadow);
    memset(native, 0xFF, kNativeBytes);
    memset(shadow, 0, kFrameBytes);
    for (int b = 0; b < 256; ++b) {
        uint32_t word = 0;
        for (int pair = 0; pair < 4; ++pair) word |= uint32_t((b >> (6 - 2 * pair)) & 3) << (8 * pair + 6);
        spread[b] = word;
    }

    gpio_config_t outputs = {};
    outputs.pin_bit_mask = 1ULL << kPinLcdDc | 1ULL << kPinLcdReset;
    outputs.mode = GPIO_MODE_OUTPUT;
    ESP_ERROR_CHECK(gpio_config(&outputs));
    gpio_set_level(gpio_num_t(kPinLcdReset), 1);

    spi_bus_config_t bus = {};
    bus.mosi_io_num = kPinLcdMosi;
    bus.miso_io_num = -1;
    bus.sclk_io_num = kPinLcdSclk;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = kNativeBytes;
    ESP_ERROR_CHECK(spi_bus_initialize(kHost, &bus, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t device = {};
    device.mode = 0;
    device.clock_speed_hz = kClockHz;
    device.spics_io_num = kPinLcdCs;
    device.flags = SPI_DEVICE_HALFDUPLEX;
    device.queue_size = 1;
    ESP_ERROR_CHECK(spi_bus_add_device(kHost, &device, &spi));

    // The panel keeps showing its memory while the CPU sleeps; its inputs must not float.
    for (int pin : {kPinLcdMosi, kPinLcdSclk, kPinLcdDc, kPinLcdCs, kPinLcdReset}) keepInSleep(pin);

    reset();
    spi_device_acquire_bus(spi, portMAX_DELAY);
    for (const InitCommand& c : kInitBeforeSleepOut) sendCommand(c.command, c.params, c.count);
    sendCommand(kCmdSleepOut);
    spi_device_release_bus(spi);
    sleepOutAt = xTaskGetTickCount();
}

void displayOn() {
    vTaskDelayUntil(&sleepOutAt, pdMS_TO_TICKS(200));  // returns at once when they have passed
    spi_device_acquire_bus(spi, portMAX_DELAY);
    for (const InitCommand& c : kInitAfterSleepOut) sendCommand(c.command, c.params, c.count);
    spi_device_release_bus(spi);
    // Blank the panel's memory before turning it on, so it never shows what a reset left there.
    sendPairs(0, kPairs - 1);
    finishSending();
    spi_device_acquire_bus(spi, portMAX_DELAY);
    sendCommand(kCmdDisplayOn);
    spi_device_release_bus(spi);
    ESP_LOGI(kTag, "ST7305 ready, %d Hz SPI", kClockHz);
}

uint32_t displayErrors() { return errors; }

bool displaySelfTest() {
    Lock lock;
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            const bool black = shadow[y * kStride + x / 8] & (0x80 >> (x % 8));
            const int flipped = kHeight - 1 - y;
            const bool white = native[(x / 2) * kPairBytes + flipped / 4] & (0x80 >> (2 * (flipped % 4) + x % 2));
            if (black == white) return false;
        }
    }
    return true;
}

}  // namespace board

namespace hal::display {

void setMode(Mode next) {
    Lock lock;
    if (next == mode) return;
    mode = next;
    finishSending();
    // The datasheet's switching sequence also rewrites the source voltages, with
    // delays around that step. Both modes use the same set here, so the mode
    // command alone is enough; the panel's memory is untouched by the switch.
    spi_device_acquire_bus(spi, portMAX_DELAY);
    sendCommand(next == Mode::Active ? kCmdHighPower : kCmdLowPower);
    spi_device_release_bus(spi);
}

void present(const uint8_t* pixels, bool inverted) {
    Lock lock;
    finishSending();
    const uint32_t invert = inverted ? 0xFF : 0;
    int firstX;
    int lastX;
    if (!changedColumns(pixels, invert, firstX, lastX)) return;
    convertColumns(pixels, invert, firstX / 8, lastX / 8);
    sendPairs(firstX / 2, lastX / 2);
}

void readBack(uint8_t* pixels) {
    Lock lock;
    memcpy(pixels, shadow, kFrameBytes);
}

}  // namespace hal::display
