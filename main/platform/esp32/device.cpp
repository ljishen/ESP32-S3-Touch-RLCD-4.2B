// Wall clock, RTC, climate sensor, battery voltage, system facilities and
// firmware update.
#include <sys/time.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "driver/usb_serial_jtag.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_ota_ops.h"
#include "esp_pm.h"
#include "esp_random.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "core/datetime.h"
#include "hal/device.h"
#include "platform/esp32/board.h"

namespace {

const char* const kTag = "device";

constexpr int kI2cTimeoutMs = 50;

// PCF85063 real-time clock.
constexpr uint8_t kRtcAddress = 0x51;
constexpr uint8_t kRtcSeconds = 0x04;       // seconds, minutes, hours, day, weekday, month, year
constexpr uint8_t kRtcOscillatorStop = 0x80;  // in the seconds register: the clock lost power

// SHTC3 temperature and humidity sensor. Commands are 16 bits, high byte first.
constexpr uint8_t kClimateAddress = 0x70;
constexpr uint16_t kClimateWake = 0x3517;
constexpr uint16_t kClimateSleep = 0xB098;
constexpr uint16_t kClimateMeasure = 0x7866;  // temperature first, normal power, no clock stretching
constexpr int kClimateWakeMs = 2;             // the datasheet asks for 240 us
constexpr int kClimateMeasureMs = 15;         // 12.1 ms at most

// The battery reaches the ADC through a divider by three.
constexpr adc_channel_t kBatteryChannel = ADC_CHANNEL_3;  // GPIO 4
constexpr adc_atten_t kBatteryAttenuation = ADC_ATTEN_DB_12;
constexpr int kBatteryDivider = 3;
// The median of this many: one reading's spread is then about +-3 mV on the cable,
// which svc::battery's 20 mV charge-end step needs. The median of five read
// 4119..4212 mV over a charge whose 2 s medians held at 4158..4173 (the board
// trace tests/fixtures/battery/plug_charge_unplug.csv, 16 of them every 2 s).
constexpr int kBatterySamples = 80;

// The system clock counts from 1970 at power-up; anything before this date
// means nobody has set it.
constexpr int64_t kEarliestValidTime = 1'577'836'800;  // 2020-01-01

i2c_master_dev_handle_t rtcDevice;
i2c_master_dev_handle_t climateDevice;
std::mutex climateMutex;
adc_oneshot_unit_handle_t adc;
adc_cali_handle_t adcCalibration;
esp_pm_lock_handle_t awakeLock;

const esp_partition_t* otaPartition;
esp_ota_handle_t otaHandle;
bool otaOpen;

i2c_master_dev_handle_t addDevice(uint8_t address, uint32_t hz) {
    i2c_device_config_t config = {};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = address;
    config.scl_speed_hz = hz;
    i2c_master_dev_handle_t device = nullptr;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(board::i2cBus(), &config, &device));
    return device;
}

bool climateCommand(uint16_t command) {
    const uint8_t bytes[] = {uint8_t(command >> 8), uint8_t(command)};
    return i2c_master_transmit(climateDevice, bytes, sizeof(bytes), kI2cTimeoutMs) == ESP_OK;
}

// CRC-8 of the sensor: polynomial 0x31, initial value 0xFF, over two bytes.
bool climateCrcOk(const uint8_t* word) {
    uint8_t crc = 0xFF;
    for (int i = 0; i < 2; ++i) {
        crc ^= word[i];
        for (int bit = 0; bit < 8; ++bit) crc = crc & 0x80 ? uint8_t(crc << 1) ^ 0x31 : uint8_t(crc << 1);
    }
    return crc == word[2];
}

bool fromBcd(uint8_t bcd, int low, int high, int& out) {
    out = (bcd >> 4) * 10 + (bcd & 0x0F);
    return (bcd & 0x0F) <= 9 && out >= low && out <= high;
}

uint8_t toBcd(int value) { return uint8_t(value / 10 << 4 | value % 10); }

bool otaCheck(esp_err_t err, const char* what) {
    if (err != ESP_OK) ESP_LOGW(kTag, "update: %s: %s", what, esp_err_to_name(err));
    return err == ESP_OK;
}

}  // namespace

namespace board {

void deviceInit() {
    rtcDevice = addDevice(kRtcAddress, 300'000);
    climateDevice = addDevice(kClimateAddress, 400'000);
    // The sensor idles awake after power-up; it only needs to be awake to measure.
    climateCommand(kClimateWake);
    vTaskDelay(pdMS_TO_TICKS(kClimateWakeMs));
    if (!climateCommand(kClimateSleep)) ESP_LOGW(kTag, "the climate sensor does not answer");

    adc_oneshot_unit_init_cfg_t unit = {};
    unit.unit_id = ADC_UNIT_1;
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit, &adc));
    adc_oneshot_chan_cfg_t channel = {};
    channel.atten = kBatteryAttenuation;
    channel.bitwidth = ADC_BITWIDTH_DEFAULT;
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, kBatteryChannel, &channel));
    adc_cali_curve_fitting_config_t calibration = {};
    calibration.unit_id = ADC_UNIT_1;
    calibration.chan = kBatteryChannel;
    calibration.atten = kBatteryAttenuation;
    calibration.bitwidth = ADC_BITWIDTH_DEFAULT;
    const esp_err_t err = adc_cali_create_scheme_curve_fitting(&calibration, &adcCalibration);
    if (err != ESP_OK) ESP_LOGW(kTag, "no ADC calibration, battery voltage is unavailable: %s", esp_err_to_name(err));

    ESP_ERROR_CHECK(esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "hold_awake", &awakeLock));
}

}  // namespace board

namespace hal {

namespace clock {

int64_t now() { return nowMs() / 1000; }

int64_t nowMs() {
    timeval tv = {};
    gettimeofday(&tv, nullptr);
    return tv.tv_sec < kEarliestValidTime ? 0 : int64_t(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

void set(int64_t utc) {
    // SNTP sets the clock itself, to the millisecond, and reports whole seconds:
    // taking those over would put every minute up to a second late.
    if (std::llabs(utc - now()) <= 1) return;
    const timeval tv = {.tv_sec = time_t(utc), .tv_usec = 0};
    settimeofday(&tv, nullptr);
}

}  // namespace clock

namespace rtc {

bool read(int64_t& utc) {
    uint8_t raw[7];
    const esp_err_t err = i2c_master_transmit_receive(rtcDevice, &kRtcSeconds, 1, raw, sizeof(raw), kI2cTimeoutMs);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "RTC read: %s", esp_err_to_name(err));
        return false;
    }
    if (raw[0] & kRtcOscillatorStop) return false;
    core::DateTime t;
    int year = 0;
    // The unused high bits of each register read back undefined.
    if (!fromBcd(raw[0] & 0x7F, 0, 59, t.second) || !fromBcd(raw[1] & 0x7F, 0, 59, t.minute) ||
        !fromBcd(raw[2] & 0x3F, 0, 23, t.hour) || !fromBcd(raw[3] & 0x3F, 1, 31, t.day) ||
        !fromBcd(raw[5] & 0x1F, 1, 12, t.month) || !fromBcd(raw[6], 0, 99, year)) {
        return false;
    }
    t.year = 2000 + year;
    utc = core::fromCivil(t);
    return true;
}

bool write(int64_t utc) {
    const core::DateTime t = core::toCivil(utc);
    if (t.year < 2000 || t.year > 2099) return false;  // the chip counts two digits of the year
    // Writing the seconds also clears the oscillator-stop flag.
    const uint8_t bytes[] = {kRtcSeconds,     toBcd(t.second), toBcd(t.minute),      toBcd(t.hour),
                             toBcd(t.day),    uint8_t(t.weekday), toBcd(t.month), toBcd(t.year - 2000)};
    const esp_err_t err = i2c_master_transmit(rtcDevice, bytes, sizeof(bytes), kI2cTimeoutMs);
    if (err != ESP_OK) ESP_LOGW(kTag, "RTC write: %s", esp_err_to_name(err));
    return err == ESP_OK;
}

}  // namespace rtc

namespace climate {

bool read(Reading& out) {
    const std::lock_guard lock(climateMutex);
    uint8_t raw[6];  // temperature, CRC, humidity, CRC
    bool ok = climateCommand(kClimateWake);
    vTaskDelay(pdMS_TO_TICKS(kClimateWakeMs));
    ok = ok && climateCommand(kClimateMeasure);
    vTaskDelay(pdMS_TO_TICKS(kClimateMeasureMs));
    ok = ok && i2c_master_receive(climateDevice, raw, sizeof(raw), kI2cTimeoutMs) == ESP_OK;
    climateCommand(kClimateSleep);
    if (!ok || !climateCrcOk(raw) || !climateCrcOk(raw + 3)) {
        ESP_LOGW(kTag, "climate read failed (%s)", ok ? "checksum" : "bus");
        return false;
    }
    out.temperatureC = 175.0f * float(raw[0] << 8 | raw[1]) / 65536.0f - 45.0f;
    out.humidityPercent = 100.0f * float(raw[3] << 8 | raw[4]) / 65536.0f;
    return true;
}

}  // namespace climate

namespace battery {

bool readMillivolts(int& out) {
    if (!adcCalibration) return false;
    int samples[kBatterySamples];
    for (int& sample : samples) {
        const esp_err_t err = adc_oneshot_get_calibrated_result(adc, adcCalibration, kBatteryChannel, &sample);
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "battery read: %s", esp_err_to_name(err));
            return false;
        }
    }
    std::nth_element(samples, samples + kBatterySamples / 2, samples + kBatterySamples);
    out = samples[kBatterySamples / 2] * kBatteryDivider;
    return true;
}

bool usbHost() { return usb_serial_jtag_is_connected(); }

}  // namespace battery

namespace sys {

Heap heap() {
    return {heap_caps_get_free_size(MALLOC_CAP_INTERNAL)};
}

void* allocDma(size_t bytes) { return heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL); }

void* allocLarge(size_t bytes) {
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
}

void reboot() { esp_restart(); }

const char* version() { return esp_app_get_description()->version; }

const char* buildDate() {
    // The image records the compiler's __DATE__, "Dec  9 2026".
    static constexpr char kMonths[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    static char text[40];  // 10 characters; the compiler wants room for any three integers
    if (text[0] == '\0') {
        char month[4] = "Jan";
        int day = 1, year = 1970;
        sscanf(esp_app_get_description()->date, "%3s %d %d", month, &day, &year);
        const char* const found = strstr(kMonths, month);
        snprintf(text, sizeof(text), "%04d-%02d-%02d", year, found ? int(found - kMonths) / 3 + 1 : 1, day);
    }
    return text;
}

const char* model() { return "ESP32-S3-Touch-RLCD-4.2B"; }

std::string deviceId() {
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char text[18];
    snprintf(text, sizeof(text), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return text;
}

void random(void* buffer, size_t length) { esp_fill_random(buffer, length); }

// The lock counts its holders, so nested holds from audio and network work.
void holdAwake(bool hold) {
    if (hold) esp_pm_lock_acquire(awakeLock);
    else esp_pm_lock_release(awakeLock);
}

}  // namespace sys

namespace ota {

bool begin(size_t imageSize) {
    abort();
    otaPartition = esp_ota_get_next_update_partition(nullptr);
    if (!otaPartition || imageSize > otaPartition->size) {
        ESP_LOGW(kTag, "update: no slot for an image of %u bytes", unsigned(imageSize));
        return false;
    }
    // Erases block by block as the image arrives. Erasing the whole slot up
    // front would stall the caller for most of a minute.
    otaOpen = otaCheck(esp_ota_begin(otaPartition, OTA_WITH_SEQUENTIAL_WRITES, &otaHandle), "begin");
    return otaOpen;
}

bool write(const void* data, size_t length) {
    return otaOpen && otaCheck(esp_ota_write(otaHandle, data, length), "write");
}

bool finish(std::string& versionOut) {
    if (!otaOpen) return false;
    otaOpen = false;  // esp_ota_end releases the handle whatever it returns
    esp_app_desc_t description;
    if (!otaCheck(esp_ota_end(otaHandle), "validate") ||
        !otaCheck(esp_ota_get_partition_description(otaPartition, &description), "read version")) {
        return false;
    }
    versionOut = description.version;
    return true;
}

bool activate() { return otaPartition && otaCheck(esp_ota_set_boot_partition(otaPartition), "activate"); }

void abort() {
    if (otaOpen) esp_ota_abort(otaHandle);
    otaOpen = false;
}

void confirmRunning() { esp_ota_mark_app_valid_cancel_rollback(); }

}  // namespace ota

}  // namespace hal
