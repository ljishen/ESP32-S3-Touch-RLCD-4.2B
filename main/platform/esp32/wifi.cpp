// Wi-Fi station. Credentials come from the caller on every join and are never
// stored by the driver (the settings service owns the list of known networks).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <utility>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"

#include "hal/device.h"
#include "hal/hal.h"
#include "hal/net.h"
#include "platform/esp32/board.h"

namespace {

using hal::wifi::Failure;
using hal::wifi::State;

const char* const kTag = "wifi";

// A join that has not produced an address by then has failed.
constexpr uint64_t kJoinTimeoutMicros = 20'000'000;
// A new network gets this many tries: an access point that was just switched
// on, or one busy with another client, can miss the first.
constexpr int kJoinAttempts = 3;
// A rejected password does not get better by trying again, but one retry
// covers a handshake lost to interference.
constexpr int kPasswordAttempts = 2;
constexpr uint64_t kRetryMicros = 500'000;
// After a drop: 1, 2, 4 ... seconds between attempts, at most this.
constexpr uint64_t kMaxBackoffMicros = 30'000'000;

std::mutex mutex;  // guards everything below
hal::wifi::Status current;
bool initialised;
bool enabled;
bool wanted;            // a network was joined and is to be kept
bool everConnected;     // since the last join()
bool leaving;           // join() dropped the previous network; its farewell event is still to come
int attempts;           // failed attempts since the last join() or the last drop
Failure pendingFailure; // what the failed attempts of this join looked like
esp_timer_handle_t retryTimer;
esp_timer_handle_t joinTimer;

Failure classify(uint8_t reason) {
    switch (reason) {
        case WIFI_REASON_NO_AP_FOUND:
        case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
        case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
            return Failure::NotFound;
        // With a wrong key the access point drops the second handshake
        // message, so the usual sign is a timeout, not a refusal.
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_MIC_FAILURE:
            return Failure::WrongPassword;
        default:
            return Failure::Other;
    }
}

void connectNow() {
    const esp_err_t err = esp_wifi_connect();
    if (err == ESP_OK) return;
    // Typically a scan in progress; the retry finds the radio free.
    ESP_LOGW(kTag, "connect: %s", esp_err_to_name(err));
    esp_timer_start_once(retryTimer, kRetryMicros);
}

// Ends a join attempt for good. Caller holds the mutex.
void giveUp(Failure failure) {
    wanted = false;
    esp_timer_stop(retryTimer);
    esp_timer_stop(joinTimer);
    current.state = State::Disconnected;
    current.lastFailure = failure;
    current.ip.clear();
}

void onRetry(void*) {
    const std::lock_guard lock(mutex);
    if (wanted && current.state == State::Connecting) connectNow();
}

void onJoinTimeout(void*) {
    {
        const std::lock_guard lock(mutex);
        if (!wanted || everConnected) return;
        giveUp(pendingFailure == Failure::None ? Failure::Timeout : pendingFailure);
        esp_wifi_disconnect();
    }
    hal::wakeUi();
}

void onDisconnected(uint8_t reason) {
    const std::lock_guard lock(mutex);
    current.ip.clear();
    if (!wanted) {
        current.state = enabled ? State::Disconnected : State::Off;
        return;
    }
    // The end of the previous network, not of the join that is under way.
    if (std::exchange(leaving, false) && reason == WIFI_REASON_ASSOC_LEAVE) return;
    current.state = State::Connecting;
    ++attempts;
    ESP_LOGW(kTag, "disconnected (reason %d), attempt %d", reason, attempts);
    if (everConnected) {
        esp_timer_stop(retryTimer);
        esp_timer_start_once(retryTimer, std::min(kMaxBackoffMicros, uint64_t(1'000'000) << std::min(attempts - 1, 5)));
        return;
    }
    pendingFailure = classify(reason);
    if (attempts >= (pendingFailure == Failure::WrongPassword ? kPasswordAttempts : kJoinAttempts)) {
        giveUp(pendingFailure);
    } else {
        esp_timer_stop(retryTimer);
        esp_timer_start_once(retryTimer, kRetryMicros);
    }
}

void onGotIp(const ip_event_got_ip_t& event) {
    const std::lock_guard lock(mutex);
    if (!wanted) return;
    esp_timer_stop(joinTimer);
    char text[16];
    snprintf(text, sizeof(text), IPSTR, IP2STR(&event.ip_info.ip));
    current.state = State::Connected;
    current.lastFailure = Failure::None;
    current.ip = text;
    everConnected = true;
    attempts = 0;
}

// Runs on the system event task.
void onEvent(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        onDisconnected(static_cast<wifi_event_sta_disconnected_t*>(data)->reason);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        onGotIp(*static_cast<ip_event_got_ip_t*>(data));
    } else {
        return;
    }
    hal::wakeUi();
}

// Brings the driver up on first use, so a device with Wi-Fi off never pays
// for it. Caller holds the mutex.
void initialise() {
    if (initialised) return;
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    const wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&config));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, onEvent, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent, nullptr));
    esp_timer_create_args_t retry = {};
    retry.callback = onRetry;
    retry.name = "wifi_retry";
    ESP_ERROR_CHECK(esp_timer_create(&retry, &retryTimer));
    esp_timer_create_args_t join = {};
    join.callback = onJoinTimeout;
    join.name = "wifi_join";
    ESP_ERROR_CHECK(esp_timer_create(&join, &joinTimer));
    initialised = true;
}

// Caller holds the mutex.
void start() {
    if (enabled) return;
    initialise();
    ESP_ERROR_CHECK(esp_wifi_start());
    // The radio sleeps between beacons; it is what lets the chip light-sleep while connected.
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    enabled = true;
    current = {};
    current.state = State::Disconnected;
}

}  // namespace

namespace board {

void wifiPowerSave(bool on) {
    const std::lock_guard lock(mutex);
    if (enabled) esp_wifi_set_ps(on ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
}

}  // namespace board

namespace hal::wifi {

void setEnabled(bool enable) {
    {
        const std::lock_guard lock(mutex);
        if (enable) {
            start();
        } else if (enabled) {
            wanted = false;
            enabled = false;
            esp_timer_stop(retryTimer);
            esp_timer_stop(joinTimer);
            // The driver's shutdown must not be interrupted by light sleep.
            sys::holdAwake(true);
            esp_wifi_stop();
            sys::holdAwake(false);
            current = {};
        }
    }
    wakeUi();
}

bool scan(std::vector<Network>& out) {
    out.clear();
    {
        const std::lock_guard lock(mutex);
        if (!enabled) return false;
    }
    // Not under the mutex: the scan takes seconds and events keep arriving.
    esp_err_t err = esp_wifi_scan_start(nullptr, true);
    uint16_t count = 0;
    if (err == ESP_OK) err = esp_wifi_scan_get_ap_num(&count);
    std::vector<wifi_ap_record_t> records(count);
    if (err == ESP_OK) err = esp_wifi_scan_get_ap_records(&count, records.data());
    if (err != ESP_OK) {
        // Refused while a connection attempt is in progress.
        ESP_LOGW(kTag, "scan: %s", esp_err_to_name(err));
        esp_wifi_clear_ap_list();
        return false;
    }
    records.resize(count);
    std::sort(records.begin(), records.end(), [](const auto& a, const auto& b) { return a.rssi > b.rssi; });
    for (const wifi_ap_record_t& record : records) {
        const char* const ssid = reinterpret_cast<const char*>(record.ssid);
        // Hidden networks have no name to show, and the access points of one
        // network appear once, by the strongest.
        if (ssid[0] == '\0' || std::any_of(out.begin(), out.end(), [&](const Network& n) { return n.ssid == ssid; })) {
            continue;
        }
        out.push_back({ssid, record.rssi, record.authmode != WIFI_AUTH_OPEN});
    }
    return true;
}

void join(const std::string& ssid, const std::string& password) {
    {
        const std::lock_guard lock(mutex);
        start();
        wifi_config_t config = {};
        // Both fields may be full, without a terminator: a 32-character name, a 64-digit key.
        memcpy(config.sta.ssid, ssid.data(), std::min(ssid.size(), sizeof(config.sta.ssid)));
        memcpy(config.sta.password, password.data(), std::min(password.size(), sizeof(config.sta.password)));
        // A network with several access points: take the strongest, not the first heard.
        config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
        config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
        esp_timer_stop(retryTimer);
        esp_timer_stop(joinTimer);
        wanted = true;
        everConnected = false;
        attempts = 0;
        pendingFailure = Failure::None;
        leaving = current.state == State::Connected;
        current = {};
        current.state = State::Connecting;
        current.ssid = ssid;
        esp_wifi_disconnect();
        const esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &config);
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "join: %s", esp_err_to_name(err));
            giveUp(Failure::Other);
        } else {
            esp_timer_start_once(joinTimer, kJoinTimeoutMicros);
            connectNow();
        }
    }
    wakeUi();
}

void disconnect() {
    {
        const std::lock_guard lock(mutex);
        if (!enabled) return;
        wanted = false;
        esp_timer_stop(retryTimer);
        esp_timer_stop(joinTimer);
        current = {};
        current.state = State::Disconnected;
        esp_wifi_disconnect();
    }
    wakeUi();
}

Status status() {
    const std::lock_guard lock(mutex);
    Status copy = current;
    if (copy.state == State::Connected) esp_wifi_sta_get_rssi(&copy.rssi);
    return copy;
}

}  // namespace hal::wifi
