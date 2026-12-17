#include "svc/update.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <memory>
#include <mutex>
#include <string>

#include "core/json.h"
#include "core/l10n.h"
#include "core/sha256.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "hal/net.h"
#include "svc/battery.h"
#include "svc/network.h"
#include "sys/runtime.h"

namespace svc::update {

namespace {

constexpr const char* kManifestUrl =
    "https://github.com/ljishen/ESP32-S3-Touch-RLCD-4.2B/releases/latest/download/latest.json";
constexpr uint32_t kHourMs = 3'600'000;
constexpr uint32_t kCheckEveryMs = 24 * kHourMs;
// A crash in the first seconds after an update makes the bootloader fall back to
// the previous image; surviving this long counts as a good boot.
constexpr uint32_t kConfirmAfterMs = 10'000;

struct Outcome {
    State state = State::Failed;
    Failure failure = Failure::None;
};

std::mutex mutex;
std::atomic<uint32_t> versionCounter{0};
std::atomic<bool> cancelRequested{false};
// Guarded by mutex.
Snapshot data;
Manifest manifest;  // the release `data` describes
// UI thread only.
bool checked = false;  // a check has succeeded since boot
uint32_t checkedAtMs = 0;
sys::TimerId dailyTimer = 0;
sys::TimerId confirmTimer = 0;

void changed() {
    ++versionCounter;
    hal::wakeUi();
}

void set(State state, Failure failure = Failure::None) {
    {
        std::lock_guard lock(mutex);
        data.state = state;
        data.failure = failure;
        data.cancelling = false;
    }
    changed();
}

bool batteryTooLow() {
    battery::Snapshot power = battery::snapshot();
    return power.valid && power.low && !power.charging;
}

struct Version {
    long part[3] = {0, 0, 0};
    std::string_view rest;  // pre-release tag, without the dash
    bool valid = false;
};

Version parseVersion(std::string_view text) {
    Version v;
    if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) text.remove_prefix(1);
    v.valid = !text.empty() && std::isdigit(static_cast<unsigned char>(text[0]));
    for (int i = 0; i < 3; ++i) {
        int digits = 0;
        while (!text.empty() && std::isdigit(static_cast<unsigned char>(text[0]))) {
            // Nine digits fit a 32-bit long; a longer part is not a version.
            if (++digits > 9) v.valid = false;
            else v.part[i] = v.part[i] * 10 + (text[0] - '0');
            text.remove_prefix(1);
        }
        if (i == 2 || text.empty() || text[0] != '.') break;
        text.remove_prefix(1);
    }
    if (!text.empty() && text[0] == '-') text.remove_prefix(1);
    v.rest = text;
    return v;
}

// A connection that brings no data for kStallMs is dropped, and the download
// resumes at once where it stopped, with a Range request. Attempts that bring no
// new byte (no network, no connection, a server error) are spaced by pauses that
// double up to kMaxPauseMs; after kGiveUpMs without a new byte the download fails.
// A slow link that keeps trickling therefore gets there, and a Wi-Fi rejoin or a
// run of failed connections does not end it.
constexpr uint32_t kStallMs = 15'000;
constexpr uint32_t kMaxPauseMs = 15'000;
constexpr uint32_t kGiveUpMs = 180'000;

// Waits before the next attempt. False if the download was cancelled meanwhile.
bool pause(uint32_t ms) {
    for (uint32_t waited = 0; waited < ms && !cancelRequested; waited += 100) hal::sleep(100);
    return !cancelRequested;
}

Outcome transfer(const Manifest& target) {
    if (!hal::ota::begin(target.size)) return {State::Failed, Failure::DownloadFailed};
    core::Sha256 sha;
    size_t received = 0;  // bytes of the image written, from its start
    size_t skip = 0;      // bytes of this response that were written already
    size_t rateBytes = 0;
    uint32_t rateMs = hal::millis();
    bool fatal = false;  // the slot refused a write, or the server sent too much

    hal::http::Request request;
    request.url = target.url;
    request.timeoutMs = kStallMs;
    request.cancelled = [] { return cancelRequested.load(); };
    request.onStatus = [&](int status) {
        // 206 continues at the requested offset; a server that ignores the Range
        // answers 200 with the whole image, whose start is skipped.
        if (status == 206 && received > 0) skip = 0;
        else if (status == 200) skip = received;
        else return false;
        return true;
    };
    request.onData = [&](const uint8_t* bytes, size_t length) {
        if (skip > 0) {
            size_t drop = std::min(skip, length);
            skip -= drop;
            bytes += drop;
            length -= drop;
            if (length == 0) return true;
        }
        if ((target.size != 0 && received + length > target.size) || !hal::ota::write(bytes, length)) {
            fatal = true;
            return false;
        }
        sha.update(bytes, length);
        received += length;
        uint32_t now = hal::millis();
        bool notify = false;
        {
            std::lock_guard lock(mutex);
            float progress = target.size ? static_cast<float>(received) / static_cast<float>(target.size) : 0;
            // The UI redraws on every version bump, so only whole percents count.
            notify = static_cast<int>(progress * 100) != static_cast<int>(data.progress * 100);
            data.progress = progress;
            if (now - rateMs >= 1000) {
                data.bytesPerSecond = static_cast<uint32_t>((received - rateBytes) * 1000ull / (now - rateMs));
                rateBytes = received;
                rateMs = now;
                notify = true;
            }
        }
        if (notify) changed();
        return true;
    };

    uint32_t pauseMs = 0;
    uint32_t progressMs = hal::millis();  // when the last new byte arrived
    for (;;) {
        // Offsets count bytes as stored, so the transfer must not be compressed.
        request.headers = {{"Accept-Encoding", "identity"}};
        if (received > 0) request.headers.emplace_back("Range", "bytes=" + std::to_string(received) + "-");
        size_t before = received;
        hal::http::Response response = hal::http::perform(request);
        if (cancelRequested) return {State::Available, Failure::None};
        if (fatal || (response.status >= 400 && response.status < 500)) return {State::Failed, Failure::DownloadFailed};
        // All the promised bytes are in even if the connection broke after them.
        if (target.size != 0 ? received == target.size : response.ok()) break;
        if (received > before) {
            progressMs = hal::millis();
            pauseMs = 0;
            continue;
        }
        if (hal::millis() - progressMs >= kGiveUpMs) return {State::Failed, Failure::DownloadFailed};
        pauseMs = std::min(pauseMs ? pauseMs * 2 : 1'000, kMaxPauseMs);
        if (!pause(pauseMs)) return {State::Available, Failure::None};
    }
    set(State::Verifying);
    std::string hex = sha.finishHex();
    bool match = hex.size() == target.sha256.size();
    for (size_t i = 0; match && i < hex.size(); ++i) {
        match = hex[i] == std::tolower(static_cast<unsigned char>(target.sha256[i]));
    }
    if (!match) return {State::Failed, Failure::Corrupt};
    std::string installed;
    if (!hal::ota::finish(installed)) return {State::Failed, Failure::Corrupt};
    // The server sent the bytes it promised, but they are not the release named in
    // the manifest: booting them would be a surprise, so the slot is given up.
    if (compareVersions(installed, target.version) != 0) return {State::Failed, Failure::WrongImage};
    if (!hal::ota::activate()) return {State::Failed, Failure::Corrupt};
    return {State::ReadyToRestart, Failure::None};
}

Outcome download(const Manifest& target) {
    hal::sys::holdAwake(true);
    Outcome outcome = transfer(target);
    if (outcome.state != State::ReadyToRestart) hal::ota::abort();
    hal::sys::holdAwake(false);
    return outcome;
}

void startCheck(bool automatic) {
    {
        std::lock_guard lock(mutex);
        if (data.state == State::Checking || data.state == State::Downloading ||
            data.state == State::Verifying || data.state == State::ReadyToRestart) {
            return;
        }
    }
    if (!network::connected()) {
        if (!automatic) set(State::Failed, Failure::Offline);
        return;
    }
    set(State::Checking);
    auto found = std::make_shared<Manifest>();
    auto ok = std::make_shared<bool>(false);
    sys::transfer(
        [=] {
            hal::http::Request request;
            request.url = kManifestUrl;
            hal::http::Response response = hal::http::perform(request);
            *ok = response.ok() && parseManifest(response.body, *found);
        },
        [=] {
            {
                std::lock_guard lock(mutex);
                data.failure = Failure::None;
                if (!*ok) {
                    // An automatic check leaves no trace of its failure.
                    data.state = !automatic ? State::Failed
                                 : manifest.version.empty() ? State::Idle : State::Available;
                    if (!automatic) data.failure = Failure::CheckFailed;
                } else {
                    bool newer = compareVersions(found->version, hal::sys::version()) > 0;
                    manifest = newer ? *found : Manifest{};
                    data.version = manifest.version;
                    data.size = manifest.size;
                    data.notes = manifest.notes;
                    data.state = newer ? State::Available : State::UpToDate;
                }
            }
            if (*ok) {
                checked = true;
                checkedAtMs = hal::millis();
            }
            changed();
        });
}

// Runs on connect and hourly, so a failed daily check is retried within the hour.
void checkIfDue() {
    if (!checked || hal::millis() - checkedAtMs >= kCheckEveryMs) startCheck(true);
}

}  // namespace

void begin() {
    sys::cancel(dailyTimer);
    sys::cancel(confirmTimer);
    checked = false;
    {
        std::lock_guard lock(mutex);
        data = {};
        manifest = {};
    }
    network::onConnected(checkIfDue);
    dailyTimer = sys::every(kHourMs, checkIfDue);
    confirmTimer = sys::after(kConfirmAfterMs, [] { hal::ota::confirmRunning(); });
}

Snapshot snapshot() {
    std::lock_guard lock(mutex);
    return data;
}

uint32_t version() { return versionCounter; }

void check() { startCheck(false); }

void install() {
    Manifest target;
    {
        std::lock_guard lock(mutex);
        if (manifest.version.empty() || (data.state != State::Available && data.state != State::Failed)) {
            return;
        }
        target = manifest;
        data.progress = 0;
        data.bytesPerSecond = 0;
    }
    if (!network::connected()) return set(State::Failed, Failure::Offline);
    if (batteryTooLow()) return set(State::Failed, Failure::LowBattery);
    cancelRequested = false;
    set(State::Downloading);
    auto outcome = std::make_shared<Outcome>();
    sys::transfer([=] { *outcome = download(target); },
                  [=] { set(outcome->state, outcome->failure); });
}

void cancel() {
    {
        std::lock_guard lock(mutex);
        if (data.state != State::Downloading) return;
        cancelRequested = data.cancelling = true;
    }
    changed();
}

void restart() {
    {
        std::lock_guard lock(mutex);
        if (data.state != State::ReadyToRestart) return;
    }
    hal::sys::reboot();
}

bool parseManifest(std::string_view body, Manifest& out) {
    bool valid = false;
    core::Json root = core::Json::parse(body, &valid);
    Manifest m;
    m.version = root["version"].asString();
    m.url = root["url"].asString();
    m.sha256 = root["sha256"].asString();
    m.notes = root["notes"].asString();
    int64_t size = root["size"].asInt();
    bool hex = m.sha256.size() == 64;
    for (unsigned char c : m.sha256) hex = hex && std::isxdigit(c);
    if (!valid || !hex || !parseVersion(m.version).valid || !m.url.starts_with("https://") ||
        size < 0 || size > UINT32_MAX) {
        return false;
    }
    m.size = static_cast<uint32_t>(size);
    out = m;
    return true;
}

int compareVersions(std::string_view a, std::string_view b) {
    Version va = parseVersion(a);
    Version vb = parseVersion(b);
    for (int i = 0; i < 3; ++i) {
        if (va.part[i] != vb.part[i]) return va.part[i] < vb.part[i] ? -1 : 1;
    }
    if (va.rest.empty() != vb.rest.empty()) return va.rest.empty() ? 1 : -1;
    return va.rest.compare(vb.rest);
}

const char* failureText(Failure failure) {
    switch (failure) {
        case Failure::None: return "";
        case Failure::Offline: return L("未连接无线局域网", "Not connected to Wi-Fi");
        case Failure::LowBattery: return L("电量不足，请先充电", "Battery too low. Charge first.");
        case Failure::CheckFailed: return L("无法检查更新", "Unable to check for update");
        case Failure::DownloadFailed: return L("下载失败", "Download failed");
        case Failure::Corrupt: return L("更新文件校验失败", "The update could not be verified");
        case Failure::WrongImage: break;
    }
    return L("更新文件与所示版本不符", "The update does not match its version");
}

}  // namespace svc::update
