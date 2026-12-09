#include "svc/network.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>

#include "core/json.h"
#include "core/l10n.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "svc/battery.h"
#include "svc/clock.h"
#include "svc/settings.h"
#include "sys/runtime.h"

namespace svc::network {

namespace {

constexpr const char* kNamespace = "wifi";
constexpr const char* kKnownKey = "known";
constexpr size_t kMaxKnown = 8;
constexpr uint32_t kRetryMs[] = {5'000, 15'000, 60'000, 300'000};
constexpr uint32_t kLowPowerRetryFactor = 4;
// The platform reports joins only through status(), so it is polled: quickly while
// a join is in flight, slowly otherwise to keep the device asleep.
constexpr uint32_t kPollJoiningMs = 200;
constexpr uint32_t kPollIdleMs = 2'000;

struct Known {
    std::string ssid;
    std::string password;
};

std::mutex mutex;
std::atomic<uint32_t> versionCounter{0};
// Guarded by mutex.
Snapshot state;
std::vector<Known> known;  // most recently joined first
std::vector<hal::wifi::Network> scanned;
Known pending;             // join in flight; ssid empty when none
// UI thread only.
std::vector<std::function<void()>> observers;
size_t attempt = 0;        // index of the next automatic retry delay
bool joinAfterScan = false;
sys::TimerId retryTimer = 0;
sys::TimerId pollTimer = 0;

void poll();

void changed() {
    ++versionCounter;
    hal::wakeUi();
}

void pollNow() {
    sys::cancel(pollTimer);
    poll();
}

void saveKnown() {
    core::Json list = core::Json::array();
    for (const Known& k : known) {
        list.push(core::Json::object().set("ssid", k.ssid).set("password", k.password));
    }
    hal::kv::setString(kNamespace, kKnownKey, list.dump());
}

void remember(const Known& network) {
    std::erase_if(known, [&](const Known& k) { return k.ssid == network.ssid; });
    known.insert(known.begin(), network);
    if (known.size() > kMaxKnown) known.resize(kMaxKnown);
    saveKnown();
}

const Known* findKnown(const std::string& ssid) {
    auto it = std::find_if(known.begin(), known.end(), [&](const Known& k) { return k.ssid == ssid; });
    return it == known.end() ? nullptr : &*it;
}

// The earlier LVGL firmware (v2, v3) kept two credential slots and every device setting as
// separate keys in this namespace. Carries the credentials over so an upgraded device stays
// online and drops the rest. Runs once: afterwards "known" exists. Delete when no
// device is expected to upgrade directly from it.
void importLegacyCredentials() {
    auto slot = [](const char* ssidKey, const char* passwordKey) {
        Known k;
        if (hal::kv::getString(kNamespace, ssidKey, k.ssid) &&
            hal::kv::getString(kNamespace, passwordKey, k.password) && !k.ssid.empty()) {
            known.push_back(k);
        }
    };
    int64_t preferred = 0;
    hal::kv::getInt(kNamespace, "wifi_pri_v1", preferred);
    if (preferred == 1) slot("ssid_b", "pass_b");
    slot("ssid", "pass");
    if (preferred != 1) slot("ssid_b", "pass_b");
    saveKnown();

    static constexpr const char* kLegacyKeys[] = {
        "ssid", "pass", "ssid_b", "pass_b", "wifi_pri_v1", "api_key", "api_host",
        "weather_src_v1", "weather_city_v1", "asset_city_skip", "offline_v1",
        "hourly_chime_v2", "hour_all_v1", "chime_vol_v1", "chime_snd_v1",
        "page_mask_v1", "page_mask_v2", "page_mask_v3", "page_mask_v4", "page_mask_v5",
        "page_mask_v6", "page_order_v1", "page_order_v2", "page_order_v3", "page_order_v4",
        "page_order_v5", "page_order_v6", "xz_auto_ret_v1", "gallery_rot_v1", "alert_flash_v1",
    };
    for (const char* key : kLegacyKeys) hal::kv::erase(kNamespace, key);
    hal::kv::eraseAll("sensor");
}

void loadKnown() {
    known.clear();
    std::string text;
    if (!hal::kv::getString(kNamespace, kKnownKey, text)) {
        importLegacyCredentials();
        return;
    }
    core::Json list = core::Json::parse(text);
    for (const core::Json& item : list.items()) {
        if (!item["ssid"].asString().empty() && known.size() < kMaxKnown) {
            known.push_back({item["ssid"].asString(), item["password"].asString()});
        }
    }
}

void startJoin(const Known& network) {
    sys::cancel(retryTimer);
    retryTimer = 0;
    {
        std::lock_guard lock(mutex);
        pending = network;
        state.lastFailure = Failure::None;
    }
    hal::wifi::join(network.ssid, network.password);
    pollNow();
}

void autoJoin();

void scheduleRetry() {
    uint32_t delay = kRetryMs[std::min(attempt, std::size(kRetryMs) - 1)];
    if (battery::lowPowerMode()) delay *= kLowPowerRetryFactor;
    ++attempt;
    retryTimer = sys::after(delay, autoJoin);
}

void scanFinished(std::vector<hal::wifi::Network> found) {
    Known best;
    {
        std::lock_guard lock(mutex);
        scanned = std::move(found);
        state.scanning = false;
        if (joinAfterScan && state.enabled && state.state != State::Connected && pending.ssid.empty()) {
            int bestRssi = 0;
            for (const hal::wifi::Network& n : scanned) {
                const Known* k = findKnown(n.ssid);
                if (k && (best.ssid.empty() || n.rssi > bestRssi)) {
                    best = *k;
                    bestRssi = n.rssi;
                }
            }
        }
    }
    bool wanted = joinAfterScan;
    joinAfterScan = false;
    changed();
    if (!best.ssid.empty()) {
        startJoin(best);
    } else if (wanted && retryTimer == 0) {
        scheduleRetry();
    }
}

void startScan() {
    {
        std::lock_guard lock(mutex);
        if (!state.enabled || state.scanning) return;
        state.scanning = true;
    }
    changed();
    auto found = std::make_shared<std::vector<hal::wifi::Network>>();
    sys::async([found] { hal::wifi::scan(*found); }, [found] { scanFinished(std::move(*found)); });
}

// One automatic attempt: scan, then join the strongest known network in range.
void autoJoin() {
    sys::cancel(retryTimer);
    retryTimer = 0;
    {
        std::lock_guard lock(mutex);
        if (!state.enabled || known.empty() || !pending.ssid.empty() ||
            state.state == State::Connected) {
            return;
        }
    }
    joinAfterScan = true;
    startScan();
    // A scan already running for the UI finishes this attempt too.
}

void poll() {
    hal::wifi::Status now = hal::wifi::status();
    bool cameUp = false;
    bool idle = false;
    bool joining = false;
    {
        std::lock_guard lock(mutex);
        if (!state.enabled) now = {};
        bool isUp = now.state == State::Connected;
        cameUp = isUp && (state.state != State::Connected || state.ssid != now.ssid);
        if (!pending.ssid.empty()) {
            if (isUp && now.ssid == pending.ssid) {
                remember(pending);
                pending = {};
            } else if (now.state == State::Disconnected) {
                state.lastFailure = now.lastFailure != Failure::None ? now.lastFailure : Failure::Other;
                pending = {};
            }
        }
        int bars = isUp ? std::max(1, signalBars(now.rssi)) : 0;
        if (state.state != now.state || state.ssid != now.ssid || state.ip != now.ip ||
            state.bars != bars) {
            changed();
        }
        state.state = now.state;
        state.ssid = now.ssid;
        state.ip = now.ip;
        state.rssi = now.rssi;
        state.bars = bars;
        joining = !pending.ssid.empty();
        // Also while the platform is reconnecting on its own after a drop: the lost
        // network may be gone for good while another known one is in range.
        idle = state.enabled && !isUp && !joining && !known.empty();
    }
    if (cameUp) {
        sys::cancel(retryTimer);
        retryTimer = 0;
        attempt = 0;
        clock::onNetworkUp();
        for (const auto& fn : observers) fn();
    }
    if (idle && retryTimer == 0 && !joinAfterScan) scheduleRetry();
    pollTimer = sys::after(joining ? kPollJoiningMs : kPollIdleMs, poll);
}

}  // namespace

void begin() {
    sys::cancel(retryTimer);
    sys::cancel(pollTimer);
    retryTimer = pollTimer = 0;
    observers.clear();
    joinAfterScan = false;
    bool enabled = settings::getBool(settings::key::kWifiEnabled);
    {
        std::lock_guard lock(mutex);
        state = {};
        state.enabled = enabled;
        scanned.clear();
        pending = {};
        loadKnown();
    }
    hal::wifi::setEnabled(enabled);
    poll();
    attempt = 0;
    autoJoin();
}

Snapshot snapshot() {
    std::lock_guard lock(mutex);
    Snapshot copy = state;
    for (const Known& k : known) copy.known.push_back(k.ssid);
    std::vector<hal::wifi::Network> networks = scanned;
    // The current network leads; equal names are one network seen through several
    // access points, shown once at its strongest.
    auto current = [&](const hal::wifi::Network& n) { return !copy.ssid.empty() && n.ssid == copy.ssid; };
    std::stable_sort(networks.begin(), networks.end(), [&](const auto& a, const auto& b) {
        return current(a) != current(b) ? current(a) : a.rssi > b.rssi;
    });
    for (const hal::wifi::Network& n : networks) {
        bool seen = std::any_of(copy.results.begin(), copy.results.end(),
                                [&](const Row& row) { return row.ssid == n.ssid; });
        if (n.ssid.empty() || seen) continue;
        copy.results.push_back({n.ssid, std::max(1, signalBars(n.rssi)), n.secured, findKnown(n.ssid) != nullptr});
    }
    return copy;
}

uint32_t version() { return versionCounter; }

bool connected() {
    std::lock_guard lock(mutex);
    return state.state == State::Connected;
}

void setEnabled(bool enabled) {
    settings::setBool(settings::key::kWifiEnabled, enabled);
    {
        std::lock_guard lock(mutex);
        state.enabled = enabled;
        pending = {};
        if (!enabled) scanned.clear();
    }
    hal::wifi::setEnabled(enabled);
    changed();
    pollNow();
    attempt = 0;
    autoJoin();
}

void scan() { startScan(); }

void join(const std::string& ssid, const std::string& password) {
    {
        std::lock_guard lock(mutex);
        if (!state.enabled || ssid.empty()) return;
    }
    startJoin({ssid, password});
}

void joinKnown(const std::string& ssid) {
    Known network;
    {
        std::lock_guard lock(mutex);
        const Known* k = findKnown(ssid);
        if (!state.enabled || !k) return;
        network = *k;
    }
    startJoin(network);
}

void forget(const std::string& ssid) {
    bool current = false;
    {
        std::lock_guard lock(mutex);
        if (std::erase_if(known, [&](const Known& k) { return k.ssid == ssid; }) == 0) return;
        saveKnown();
        current = pending.ssid == ssid || (state.state != State::Disconnected && state.ssid == ssid);
        if (current) pending = {};
    }
    if (current) {
        attempt = 0;
        hal::wifi::disconnect();
    }
    changed();
    pollNow();
}

void onConnected(std::function<void()> fn) { observers.push_back(std::move(fn)); }

int signalBars(int rssi) {
    return rssi >= -60 ? 3 : rssi >= -72 ? 2 : rssi >= -85 ? 1 : 0;
}

const char* failureText(Failure failure) {
    switch (failure) {
        case Failure::None: return "";
        case Failure::NotFound: return L("找不到该网络", "Network not found");
        case Failure::WrongPassword: return L("密码不正确", "Incorrect password");
        case Failure::Timeout: return L("连接超时", "Connection timed out");
        case Failure::Other: break;
    }
    return L("无法加入网络", "Unable to join the network");
}

}  // namespace svc::network
