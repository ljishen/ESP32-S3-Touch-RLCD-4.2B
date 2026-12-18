#include <algorithm>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/sha256.h"
#include "hal/hal.h"
#include "platform/host/host.h"
#include "svc/battery.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "svc/update.h"
#include "sys/runtime.h"
#include "sim_run.h"
#include "test.h"

namespace {

namespace update = svc::update;
using update::Failure;
using update::State;

constexpr uint32_t kHour = 3'600'000;
constexpr const char* kImageUrl = "https://example.com/firmware_v1.0.1.bin";

void run(uint32_t ms) {
    sys::runPending();
    while (ms > 0) {
        uint32_t step = std::max<uint32_t>(1, std::min(ms, sys::nextTimerDelayMs()));
        host::advance(step);
        ms -= step;
        sys::runPending();
    }
}

std::string sha256(const std::string& data) {
    core::Sha256 sha;
    sha.update(data.data(), data.size());
    return sha.finishHex();
}

// A transfer that stalls after `keep` bytes of the response.
void stallAfter(hal::http::Response& response, size_t keep) {
    response.body.resize(std::min(keep, response.body.size()));
    response.error = "timeout";
}

// The release server: a manifest and the image it points to.
struct Server {
    std::string image = std::string(10'000, 'F') + "firmware image tail";
    std::string manifest;
    int manifestRequests = 0;
    int imageRequests = 0;
    bool honorRange = true;            // answer "Range: bytes=N-" with 206 and the rest
    std::vector<std::string> ranges;   // the Range header of each image request, "" if none
    std::vector<std::string> encodings;  // its Accept-Encoding header
    // Called with the image request, to misbehave mid-transfer.
    std::function<void(hal::http::Response&)> tamper;

    Server() { publish("v1.0.1"); }

    void publish(const std::string& version) {
        manifest = core::Json::object()
                       .set("version", version)
                       .set("url", kImageUrl)
                       .set("size", static_cast<int64_t>(image.size()))
                       .set("sha256", sha256(image))
                       .set("notes", "Bug fixes.")
                       .dump();
    }
    void install() {
        host::setHttpHandler([this](const hal::http::Request& request) {
            hal::http::Response response;
            response.status = 200;
            if (request.url.find("/releases/latest/download/latest.json") != std::string::npos) {
                ++manifestRequests;
                response.body = manifest;
            } else if (request.url == kImageUrl) {
                ++imageRequests;
                ranges.push_back(header(request.headers, "Range"));
                encodings.push_back(header(request.headers, "Accept-Encoding"));
                response.body = image;
                const std::string& range = ranges.back();
                if (honorRange && range.starts_with("bytes=") && range.ends_with("-")) {
                    size_t from = std::stoul(range.substr(6));
                    response.status = 206;
                    response.body = image.substr(std::min(from, image.size()));
                }
                if (tamper) tamper(response);
            } else {
                response.status = 404;
            }
            return response;
        });
    }
};

// Boots online; the automatic check has run by the time this returns.
void boot(Server& server) {
    host::reset();
    host::setNetworks({{"Home", "", -55}});
    host::setOtaImageVersion("v1.0.1");
    server.install();
    svc::settings::begin();
    svc::network::begin();
    update::begin();
    svc::network::join("Home", "");
    run(2000);
}

}  // namespace

TEST(sha256_standard_vectors) {
    CHECK_EQ(sha256(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK_EQ(sha256("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK_EQ(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
             std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    CHECK_EQ(sha256("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqr"
                    "lmnopqrsmnopqrstnopqrstu"),
             std::string("cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1"));
    const std::string million(1'000'000, 'a');
    const std::string expected = "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0";
    CHECK_EQ(sha256(million), expected);
    // The digest does not depend on how the input is cut into updates.
    for (size_t chunk : {1u, 55u, 56u, 63u, 64u, 65u, 4096u}) {
        core::Sha256 sha;
        for (size_t at = 0; at < 100'000; at += chunk) {
            sha.update(million.data() + at, std::min(chunk, 100'000 - at));
        }
        CHECK_EQ(sha.finishHex(), sha256(million.substr(0, 100'000)));
    }
}

TEST(update_version_comparison) {
    struct Row {
        const char* a;
        const char* b;
        int expected;
    };
    const Row table[] = {
        {"v1.0.0", "v1.0.0", 0},     {"1.0.0", "v1.0.0", 0},      {"V1.0.0", "1.0.0", 0},
        {"v1.0.1", "v1.0.0", 1},     {"v1.0.0", "v1.0.1", -1},    {"v1.1.0", "v1.0.9", 1},
        {"v1.0.10", "v1.0.9", 1},    {"v2.0.0", "v1.9.9", 1},     {"v10.0.0", "v9.0.0", 1},
        {"v0.9.0", "v1.0.0", -1},    {"v1.1", "v1.1.0", 0},       {"v1", "v1.0.1", -1},
        {"v1.1.0-rc1", "v1.1.0", -1}, {"v1.1.0", "v1.1.0-rc1", 1}, {"v1.1.0-rc1", "v1.1.0-rc2", -1},
        {"v1.1.0-rc1", "v1.0.9", 1},  {"v1.999999999.0", "v1.999999998.0", 1},
    };
    for (const Row& row : table) {
        int result = update::compareVersions(row.a, row.b);
        CHECK_EQ((result > 0) - (result < 0), row.expected);
    }
}

TEST(update_manifest_validation) {
    const std::string hash(64, 'a');
    auto manifest = [&](const char* version, const char* url, const std::string& sha) {
        return core::Json::object().set("version", version).set("url", url).set("sha256", sha);
    };
    update::Manifest m;
    CHECK(update::parseManifest(
        "{\"version\":\"v1.0.1\",\"url\":\"https://example.com/a.bin\",\"size\":5263456,"
        "\"sha256\":\"3B810E505B5D9D5B05B043336455A23A96F1D1FE5ADB1CD61A012CE3819EAFD3\",\"notes\":\"Hello\"}",
        m));
    CHECK_EQ(m.version, std::string("v1.0.1"));
    CHECK_EQ(m.url, std::string("https://example.com/a.bin"));
    CHECK_EQ(m.size, uint32_t{5263456});
    CHECK_EQ(m.notes, std::string("Hello"));
    // Size and notes are optional.
    CHECK(update::parseManifest(manifest("1.0.1", "https://example.com/a.bin", hash).dump(), m));
    CHECK_EQ(m.size, uint32_t{0});
    CHECK(m.notes.empty());

    const std::string good = manifest("v1.0.1", "https://example.com/a.bin", hash).dump();
    const std::string bad[] = {
        "",
        "<html>Not Found</html>",
        good.substr(0, good.size() - 1),
        manifest("", "https://example.com/a.bin", hash).dump(),
        manifest("latest", "https://example.com/a.bin", hash).dump(),
        manifest("v1.1234567890.0", "https://example.com/a.bin", hash).dump(),  // a part of ten digits
        manifest("v1.0.1", "", hash).dump(),
        manifest("v1.0.1", "http://example.com/a.bin", hash).dump(),
        manifest("v1.0.1", "https://example.com/a.bin", "").dump(),
        manifest("v1.0.1", "https://example.com/a.bin", hash.substr(1)).dump(),
        manifest("v1.0.1", "https://example.com/a.bin", std::string(63, 'a') + "g").dump(),
        manifest("v1.0.1", "https://example.com/a.bin", hash).set("size", -5).dump(),
    };
    for (const std::string& text : bad) {
        CHECK(!update::parseManifest(text, m));
        CHECK_EQ(m.version, std::string("1.0.1"));  // untouched
    }
}

TEST(update_check) {
    Server server;
    boot(server);
    // The automatic check on connect found the release; nothing else happened.
    update::Snapshot snap = update::snapshot();
    CHECK(snap.state == State::Available);
    CHECK(snap.available());
    CHECK_EQ(snap.version, std::string("v1.0.1"));
    CHECK_EQ(snap.size, static_cast<uint32_t>(server.image.size()));
    CHECK_EQ(snap.notes, std::string("Bug fixes."));
    CHECK_EQ(server.manifestRequests, 1);
    CHECK_EQ(server.imageRequests, 0);

    server.publish("v1.0.0");  // what the host platform runs
    uint32_t before = update::version();
    update::check();
    snap = update::snapshot();
    CHECK(snap.state == State::UpToDate);
    CHECK(!snap.available());
    CHECK(snap.version.empty());
    CHECK(update::version() != before);
    update::install();  // nothing to install
    CHECK(update::snapshot().state == State::UpToDate);

    server.publish("v0.9.9");
    update::check();
    CHECK(update::snapshot().state == State::UpToDate);

    server.manifest = "<html>Not Found</html>";
    update::check();
    snap = update::snapshot();
    CHECK(snap.state == State::Failed);
    CHECK(snap.failure == Failure::CheckFailed);
    CHECK_EQ(std::string(snap.reason()), std::string("无法检查更新"));

    svc::network::setEnabled(false);
    update::check();
    CHECK(update::snapshot().failure == Failure::Offline);
}

TEST(update_checks_daily_and_silently) {
    Server server;
    server.manifest = "garbage";
    boot(server);
    // A failed automatic check leaves no trace and is retried within the hour.
    CHECK(update::snapshot().state == State::Idle);
    CHECK_EQ(server.manifestRequests, 1);
    server.publish("v1.0.0");
    run(kHour);
    CHECK_EQ(server.manifestRequests, 2);
    CHECK(update::snapshot().state == State::UpToDate);

    run(23 * kHour);  // hourly ticks; the next one a full day after the check is at 25 h
    CHECK_EQ(server.manifestRequests, 2);
    server.publish("v1.0.1");
    run(kHour);
    CHECK_EQ(server.manifestRequests, 3);
    CHECK(update::snapshot().state == State::Available);

    // A later failed automatic check keeps what is known.
    server.manifest = "garbage";
    run(24 * kHour);
    CHECK(server.manifestRequests > 3);
    CHECK(update::snapshot().state == State::Available);
    CHECK_EQ(update::snapshot().version, std::string("v1.0.1"));
}

TEST(update_installs) {
    Server server;
    boot(server);
    float lastProgress = 0;
    bool sawDownloading = false;
    server.tamper = [&](hal::http::Response&) {
        sawDownloading = update::snapshot().state == State::Downloading;
        lastProgress = update::snapshot().progress;
    };
    update::install();

    update::Snapshot snap = update::snapshot();
    CHECK(sawDownloading);
    CHECK_EQ(lastProgress, 0.0f);
    CHECK(snap.state == State::ReadyToRestart);
    CHECK_EQ(snap.progress, 1.0f);
    CHECK(!snap.available());  // installed: the badge goes away
    CHECK_EQ(host::otaBytesWritten(), server.image.size());
    CHECK(host::otaFinished());
    CHECK(host::otaActivated());
    CHECK_EQ(server.imageRequests, 1);

    // Installed and waiting: neither a check nor another install disturbs it.
    update::check();
    update::install();
    CHECK(update::snapshot().state == State::ReadyToRestart);
    CHECK_EQ(server.imageRequests, 1);

    CHECK(!host::rebootRequested());
    CHECK(host::catchReboot([] { update::restart(); }));
}

TEST(update_restart_needs_an_installed_update) {
    Server server;
    boot(server);
    CHECK(!host::catchReboot([] { update::restart(); }));
}

TEST(update_rejects_a_wrong_hash) {
    Server server;
    boot(server);
    server.tamper = [](hal::http::Response& response) { response.body[1234] ^= 1; };
    update::install();
    update::Snapshot snap = update::snapshot();
    CHECK(snap.state == State::Failed);
    CHECK(snap.failure == Failure::Corrupt);
    CHECK(!host::otaFinished());
    CHECK(!host::otaActivated());
    // The release is still on offer, and a clean retry succeeds.
    CHECK(snap.available());
    server.tamper = nullptr;
    update::install();
    CHECK(update::snapshot().state == State::ReadyToRestart);
}

TEST(update_rejects_a_wrong_image_version) {
    Server server;
    boot(server);
    host::setOtaImageVersion("v1.0.2");
    update::install();
    CHECK(update::snapshot().state == State::Failed);
    CHECK(update::snapshot().failure == Failure::WrongImage);
    CHECK(!host::otaActivated());
    CHECK(!host::catchReboot([] { update::restart(); }));
}

TEST(update_fails_on_a_client_error) {
    Server server;
    boot(server);
    server.tamper = [](hal::http::Response& response) {
        response.status = 404;
        response.body = "Not Found";
    };
    update::install();
    CHECK(update::snapshot().state == State::Failed);
    CHECK(update::snapshot().failure == Failure::DownloadFailed);
    CHECK_EQ(server.imageRequests, 1);  // not retried
    CHECK_EQ(host::otaBytesWritten(), size_t(0));  // the error page is not written
    CHECK(!host::otaFinished());

    server.tamper = nullptr;
    update::install();
    CHECK(update::snapshot().state == State::ReadyToRestart);
}

TEST(update_resumes_a_stalled_transfer) {
    Server server;
    boot(server);
    server.tamper = [&](hal::http::Response& response) {
        if (server.imageRequests == 1) stallAfter(response, 6000);
    };
    update::install();
    CHECK(update::snapshot().state == State::ReadyToRestart);
    CHECK_EQ(server.imageRequests, 2);
    CHECK_EQ(server.ranges[0], std::string());
    CHECK_EQ(server.ranges[1], std::string("bytes=6000-"));
    for (const std::string& encoding : server.encodings) CHECK_EQ(encoding, std::string("identity"));
    CHECK_EQ(host::otaBytesWritten(), server.image.size());
    CHECK(host::otaActivated());
}

TEST(update_keeps_resuming_while_bytes_trickle_in) {
    Server server;
    boot(server);
    // Every connection stalls after 700 bytes: many attempts, but each one moves
    // the download on, so none of them waits. The last one brings the image's
    // final bytes and then breaks: that is the end, not a retry.
    server.tamper = [](hal::http::Response& response) { stallAfter(response, 700); };
    uint32_t startMs = hal::millis();
    update::install();
    CHECK(update::snapshot().state == State::ReadyToRestart);
    CHECK_EQ(hal::millis() - startMs, uint32_t(0));
    CHECK_EQ(server.imageRequests, int((server.image.size() + 699) / 700));
    CHECK_EQ(server.ranges.back(), "bytes=" + std::to_string(server.image.size() / 700 * 700) + "-");
    CHECK_EQ(update::snapshot().progress, 1.0f);
}

TEST(update_resumes_from_a_server_that_ignores_ranges) {
    Server server;
    boot(server);
    server.honorRange = false;  // every answer is 200 with the whole image
    server.tamper = [&](hal::http::Response& response) {
        if (server.imageRequests <= 2) stallAfter(response, 4000 * server.imageRequests);
    };
    update::install();
    CHECK(update::snapshot().state == State::ReadyToRestart);
    CHECK_EQ(server.imageRequests, 3);
    CHECK_EQ(server.ranges[2], std::string("bytes=8000-"));
    CHECK_EQ(host::otaBytesWritten(), server.image.size());
}

TEST(update_resumes_a_short_body_and_a_server_error) {
    Server server;
    boot(server);
    // A body the transport did not flag as cut, then a 503 that brings nothing.
    server.tamper = [&](hal::http::Response& response) {
        if (server.imageRequests == 1) response.body.resize(6000);
        if (server.imageRequests == 2) {
            response.status = 503;
            response.body = "Service Unavailable";
        }
    };
    update::install();
    CHECK(update::snapshot().state == State::ReadyToRestart);
    CHECK_EQ(server.imageRequests, 3);
    CHECK_EQ(server.ranges[2], std::string("bytes=6000-"));
}

TEST(update_waits_out_a_long_outage) {
    Server server;
    boot(server);
    // The connection breaks after 6000 bytes, then nothing gets through for two
    // minutes (Wi-Fi rejoining, connections refused), then the server answers.
    uint32_t backMs = 0;
    server.tamper = [&](hal::http::Response& response) {
        if (server.imageRequests == 1) {
            stallAfter(response, 6000);
            backMs = hal::millis() + 120'000;
        } else if (hal::millis() < backMs) {
            response = {};
            response.error = "connect failed";
        }
    };
    update::install();
    CHECK(update::snapshot().state == State::ReadyToRestart);
    CHECK_EQ(server.ranges.back(), std::string("bytes=6000-"));
    CHECK_EQ(host::otaBytesWritten(), server.image.size());
}

TEST(update_gives_up_when_no_bytes_arrive) {
    Server server;
    boot(server);
    server.tamper = [&](hal::http::Response& response) {
        if (server.imageRequests == 1) {
            stallAfter(response, 6000);
        } else {
            response = {};
            response.error = "connect failed";
        }
    };
    uint32_t startMs = hal::millis();
    update::install();
    CHECK(update::snapshot().state == State::Failed);
    CHECK(update::snapshot().failure == Failure::DownloadFailed);
    CHECK(!host::otaFinished());
    // The stall, then attempts without progress spaced by 1, 2, 4, 8 and then
    // 15 s, until three minutes have passed without a new byte.
    CHECK_EQ(server.imageRequests, 17);
    CHECK_EQ(hal::millis() - startMs, uint32_t(180'000));
    // A failed download starts over.
    server.tamper = nullptr;
    update::install();
    CHECK(update::snapshot().state == State::ReadyToRestart);
    CHECK_EQ(server.ranges.back(), std::string());
}

TEST(update_rejects_a_corrupt_resumed_part) {
    Server server;
    boot(server);
    // The hash covers the image across attempts: a bad byte after the resume is caught.
    server.tamper = [&](hal::http::Response& response) {
        if (server.imageRequests == 1) stallAfter(response, 6000);
        if (server.imageRequests == 2) response.body[100] ^= 1;
    };
    update::install();
    CHECK(update::snapshot().state == State::Failed);
    CHECK(update::snapshot().failure == Failure::Corrupt);
    CHECK(!host::otaActivated());
}

TEST(update_rejects_more_bytes_than_the_manifest_says) {
    Server server;
    boot(server);
    server.tamper = [](hal::http::Response& response) { response.body += "extra"; };
    update::install();
    CHECK(update::snapshot().state == State::Failed);
    CHECK(update::snapshot().failure == Failure::DownloadFailed);
    CHECK_EQ(server.imageRequests, 1);
    CHECK(!host::otaFinished());
}

TEST(update_cancel_while_resuming) {
    Server server;
    boot(server);
    server.tamper = [&](hal::http::Response& response) {
        stallAfter(response, 3000);
        if (server.imageRequests == 2) update::cancel();
    };
    update::install();
    CHECK(update::snapshot().state == State::Available);
    CHECK_EQ(server.imageRequests, 2);
    CHECK(!host::otaFinished());
}

TEST(update_cancel) {
    Server server;
    boot(server);
    server.tamper = [](hal::http::Response&) { update::cancel(); };
    update::install();
    update::Snapshot snap = update::snapshot();
    CHECK(snap.state == State::Available);
    CHECK(snap.failure == Failure::None);
    CHECK(!host::otaFinished());

    server.tamper = nullptr;
    update::install();
    CHECK(update::snapshot().state == State::ReadyToRestart);
}

// The connection the worker is making ends first, which takes seconds; the page shows it at once.
TEST(update_cancel_shows_before_the_connection_ends) {
    Server server;
    boot(server);
    update::cancel();  // nothing to stop
    CHECK(!update::snapshot().cancelling);
    host::holdWorkers(true);
    update::install();
    CHECK(!update::snapshot().cancelling);
    update::cancel();
    CHECK(update::snapshot().state == State::Downloading && update::snapshot().cancelling);
    host::runHeldWorker();
    host::holdWorkers(false);
    sys::runPending();
    CHECK(update::snapshot().state == State::Available && !update::snapshot().cancelling);
}

TEST(update_refuses_offline) {
    Server server;
    boot(server);
    svc::network::setEnabled(false);
    update::install();
    update::Snapshot snap = update::snapshot();
    CHECK(snap.state == State::Failed);
    CHECK(snap.failure == Failure::Offline);
    CHECK(snap.available());
    CHECK_EQ(server.imageRequests, 0);
}

TEST(update_refuses_on_low_battery) {
    Server server;
    boot(server);
    host::setBatteryMillivolts(3300);
    svc::battery::begin();
    CHECK(svc::battery::snapshot().low);
    update::install();
    update::Snapshot snap = update::snapshot();
    CHECK(snap.state == State::Failed);
    CHECK(snap.failure == Failure::LowBattery);
    CHECK(snap.available());
    CHECK_EQ(server.imageRequests, 0);
}

TEST(update_installs_on_low_battery_while_charging) {
    Server server;
    boot(server);
    host::setBatteryMillivolts(3400);
    host::setUsbHost(true);
    svc::battery::begin();
    CHECK(svc::battery::snapshot().low);
    CHECK(svc::battery::snapshot().charging);
    update::install();
    CHECK(update::snapshot().failure != Failure::LowBattery);
}

TEST(update_confirms_the_running_image_after_ten_seconds) {
    host::reset();
    svc::settings::begin();
    svc::network::begin();
    update::begin();
    run(9'999);
    CHECK(!host::otaConfirmed());
    run(1);
    CHECK(host::otaConfirmed());
}
