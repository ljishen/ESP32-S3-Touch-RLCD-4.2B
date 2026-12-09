// Network time.
#include <ctime>
#include <mutex>

#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#include "hal/net.h"

namespace {

const char* const kTag = "sntp";

// Servers reachable from mainland China first.
constexpr const char* kServers[] = {"ntp.aliyun.com", "ntp.tencent.com", "pool.ntp.org"};
constexpr int kServerCount = sizeof(kServers) / sizeof(kServers[0]);

std::mutex mutex;  // the SNTP client is a singleton

}  // namespace

namespace hal::sntp {

// One server at a time, each with an equal share of what is left of the
// timeout: lwIP's own fallback waits 15 s before it tries the next server.
// As a side effect the reply also sets the system clock.
bool query(int64_t& utcOut, uint32_t timeoutMs) {
    if (wifi::status().state != wifi::State::Connected) return false;
    const std::lock_guard lock(mutex);
    const int64_t deadline = esp_timer_get_time() / 1000 + timeoutMs;
    for (int i = 0; i < kServerCount; ++i) {
        const int64_t left = deadline - esp_timer_get_time() / 1000;
        if (left <= 0) break;
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(kServers[i]);
        if (esp_netif_sntp_init(&config) != ESP_OK) break;
        const bool synced = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(left / (kServerCount - i))) == ESP_OK;
        esp_netif_sntp_deinit();
        if (synced) {
            utcOut = time(nullptr);
            return true;
        }
    }
    ESP_LOGW(kTag, "no answer from any time server");
    return false;
}

}  // namespace hal::sntp
