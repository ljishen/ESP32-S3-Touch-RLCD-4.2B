// The simulator's fakes are what every other test stands on.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "hal/audio.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "hal/net.h"
#include "hal/storage.h"
#include "platform/host/host.h"
#include "test.h"

namespace {

void goOnline() {
    host::setNetworks({{"home", "secret", -50}, {"cafe", "", -70}, {"far", "x", -90}});
    hal::wifi::setEnabled(true);
    hal::wifi::join("home", "secret");
    host::advance(800);
}

void writeFile(const std::string& virtualPath, const std::string& content) {
    std::FILE* file = std::fopen(hal::fs::path(virtualPath).c_str(), "wb");
    CHECK(file != nullptr);
    if (file == nullptr) return;
    std::fwrite(content.data(), 1, content.size(), file);
    std::fclose(file);
}

}  // namespace

TEST(host_time_is_virtual) {
    host::reset();
    CHECK_EQ(hal::millis(), 0u);
    CHECK_EQ(hal::clock::now(), int64_t{0});
    host::advance(5000);
    CHECK_EQ(hal::millis(), 5000u);
    CHECK_EQ(hal::clock::now(), int64_t{0});  // unset stays unset
    host::setWallClock(1796688000);
    host::advance(2500);
    CHECK_EQ(hal::clock::now(), int64_t{1796688002});
    hal::clock::set(100);
    host::advance(1000);
    CHECK_EQ(hal::clock::now(), int64_t{101});

    int64_t rtc = 0;
    CHECK(!hal::rtc::read(rtc));
    host::setRtc(5000, true);
    host::advance(3000);
    CHECK(hal::rtc::read(rtc));
    CHECK_EQ(rtc, int64_t{5003});
    host::setRtc(5000, false);
    CHECK(!hal::rtc::read(rtc));
    CHECK(hal::rtc::write(7000));
    CHECK(hal::rtc::read(rtc));
    CHECK_EQ(rtc, int64_t{7000});

    bool ran = false;
    hal::worker([&] { ran = true; });
    CHECK(ran);
    hal::waitForUi(60000);  // returns at once, moves nothing
    CHECK_EQ(hal::millis(), 11500u);
    host::reset();
    CHECK_EQ(hal::millis(), 0u);
}

TEST(host_kv_store) {
    host::reset();
    int64_t number = 0;
    std::string text;
    CHECK(!hal::kv::getInt("ns", "a", number));
    CHECK(hal::kv::setInt("ns", "a", -5));
    CHECK(hal::kv::setString("ns", "b", std::string("bin\0ary", 7)));
    CHECK(hal::kv::getInt("ns", "a", number));
    CHECK_EQ(number, int64_t{-5});
    CHECK(hal::kv::getString("ns", "b", text));
    CHECK_EQ(text.size(), size_t{7});
    CHECK(!hal::kv::getString("ns", "a", text));  // typed, like NVS
    CHECK(!hal::kv::getInt("ns", "b", number));
    CHECK(!hal::kv::getInt("other", "a", number));

    // The device limits keys and namespaces to 15 characters.
    CHECK(hal::kv::setInt("ns", "fifteen_chars__", 1));
    CHECK(!hal::kv::setInt("ns", "sixteen_chars___", 1));
    CHECK(!hal::kv::setInt("a_namespace_too_long", "a", 1));
    CHECK(!hal::kv::setInt("ns", "", 1));

    CHECK(hal::kv::erase("ns", "a"));
    CHECK(!hal::kv::erase("ns", "a"));
    CHECK(!hal::kv::getInt("ns", "a", number));
    hal::kv::setInt("two", "x", 1);
    CHECK(hal::kv::eraseAll("ns"));
    CHECK(!hal::kv::getString("ns", "b", text));
    CHECK(hal::kv::getInt("two", "x", number));
    CHECK(hal::kv::wipe());
    CHECK(!hal::kv::getInt("two", "x", number));
}

TEST(host_file_systems) {
    host::reset();
    std::vector<hal::fs::Entry> entries;
    CHECK(hal::fs::list("/data", entries));
    CHECK(entries.empty());
    writeFile("/data/a.bin", "12345");
    CHECK(hal::fs::list("/data", entries));
    CHECK_EQ(entries.size(), size_t{1});
    CHECK_EQ(entries[0].name, std::string("a.bin"));
    CHECK(!entries[0].directory);
    CHECK_EQ(entries[0].size, 5u);
    CHECK(!hal::fs::list("/data/missing", entries));

    hal::fs::Space space{};
    CHECK(hal::fs::space("/data", space));
    CHECK_EQ(space.totalBytes, uint64_t{2 * 1024 * 1024});
    CHECK_EQ(space.freeBytes, space.totalBytes - 5);
    CHECK(!hal::fs::space("/nowhere", space));

    // The card must be mounted before it lists, and may be absent.
    CHECK(!hal::fs::list("/sd", entries));
    CHECK(!hal::fs::space("/sd", space));
    CHECK(hal::fs::mountSd());
    writeFile("/sd/song.mp3", "x");
    CHECK(hal::fs::list("/sd", entries));
    CHECK_EQ(entries.size(), size_t{1});
    CHECK(hal::fs::space("/sd", space));
    hal::fs::unmountSd();
    CHECK(!hal::fs::list("/sd", entries));
    host::setSdPresent(false);
    CHECK(!hal::fs::mountSd());
    host::setSdPresent(true);
    CHECK(hal::fs::mountSd());

    // reset() starts from an empty disk.
    const std::string old = hal::fs::path("/data/a.bin");
    host::reset();
    CHECK(std::fopen(old.c_str(), "rb") == nullptr);
    CHECK(hal::fs::list("/data", entries));
    CHECK(entries.empty());
}

TEST(host_sensors) {
    host::reset();
    hal::climate::Reading reading{};
    CHECK(hal::climate::read(reading));
    host::setClimate(18.5f, 62.0f);
    CHECK(hal::climate::read(reading));
    CHECK_EQ(reading.temperatureC, 18.5f);
    CHECK_EQ(reading.humidityPercent, 62.0f);
    host::setClimate(0, 0, false);
    CHECK(!hal::climate::read(reading));

    int millivolts = 0;
    CHECK(hal::battery::readMillivolts(millivolts));
    host::setBatteryMillivolts(3712);
    CHECK(hal::battery::readMillivolts(millivolts));
    CHECK_EQ(millivolts, 3712);
    host::setBatteryMillivolts(0);
    CHECK(!hal::battery::readMillivolts(millivolts));
}

TEST(host_wifi_join) {
    host::reset();
    using hal::wifi::Failure;
    using hal::wifi::State;
    CHECK(hal::wifi::status().state == State::Off);
    std::vector<hal::wifi::Network> found;
    CHECK(!hal::wifi::scan(found));
    host::setNetworks({{"cafe", "", -70}, {"home", "secret", -50}}, 800);
    hal::wifi::setEnabled(true);
    CHECK(hal::wifi::status().state == State::Disconnected);
    CHECK(hal::wifi::scan(found));
    CHECK_EQ(found.size(), size_t{2});
    CHECK_EQ(found[0].ssid, std::string("home"));  // strongest first
    CHECK(found[0].secured);
    CHECK(!found[1].secured);

    hal::wifi::join("home", "secret");
    CHECK(hal::wifi::status().state == State::Connecting);
    CHECK_EQ(hal::wifi::status().ssid, std::string("home"));
    host::advance(799);
    CHECK(hal::wifi::status().state == State::Connecting);
    host::advance(1);
    hal::wifi::Status status = hal::wifi::status();
    CHECK(status.state == State::Connected);
    CHECK(status.lastFailure == Failure::None);
    CHECK(!status.ip.empty());
    CHECK_EQ(status.rssi, -50);

    hal::wifi::join("home", "wrong");
    host::advance(800);
    status = hal::wifi::status();
    CHECK(status.state == State::Disconnected);
    CHECK(status.lastFailure == Failure::WrongPassword);
    hal::wifi::join("nobody", "");
    host::advance(800);
    CHECK(hal::wifi::status().lastFailure == Failure::NotFound);
    hal::wifi::join("cafe", "");
    host::advance(800);
    CHECK(hal::wifi::status().state == State::Connected);

    // The network disappears: the platform keeps trying and comes back on its own.
    host::setNetworks({});
    CHECK(hal::wifi::status().state == State::Connecting);
    host::advance(5000);
    CHECK(hal::wifi::status().state == State::Connecting);
    host::setNetworks({{"cafe", "", -60}});
    host::advance(800);
    CHECK(hal::wifi::status().state == State::Connected);

    hal::wifi::disconnect();
    CHECK(hal::wifi::status().state == State::Disconnected);
    hal::wifi::join("cafe", "");
    hal::wifi::setEnabled(false);
    host::advance(800);
    CHECK(hal::wifi::status().state == State::Off);
}

TEST(host_http) {
    host::reset();
    hal::http::Request request;
    request.url = "https://example.com/data";
    CHECK_EQ(hal::http::perform(request).error, std::string("offline"));
    int calls = 0;
    host::setHttpHandler([&](const hal::http::Request& r) {
        ++calls;
        hal::http::Response response;
        response.status = r.url == "https://example.com/data" ? 200 : 404;
        response.body = std::string(10000, 'x');
        return response;
    });
    CHECK_EQ(hal::http::perform(request).error, std::string("offline"));  // Wi-Fi is down
    CHECK_EQ(calls, 0);

    goOnline();
    hal::http::Response response = hal::http::perform(request);
    CHECK(response.ok());
    CHECK_EQ(response.body.size(), size_t{10000});
    request.url = "https://example.com/other";
    CHECK_EQ(hal::http::perform(request).status, 404);
    CHECK(!hal::http::perform(request).ok());

    request.url = "https://example.com/data";
    request.maxBodyBytes = 9999;
    response = hal::http::perform(request);
    CHECK(!response.ok());
    CHECK(!response.error.empty());

    // Streaming lifts the limit and delivers the body in chunks.
    size_t received = 0;
    int chunks = 0;
    request.onData = [&](const uint8_t*, size_t length) {
        received += length;
        ++chunks;
        return true;
    };
    response = hal::http::perform(request);
    CHECK(response.ok());
    CHECK(response.body.empty());
    CHECK_EQ(received, size_t{10000});
    CHECK(chunks > 1);
    request.onData = [&](const uint8_t*, size_t) { return false; };
    CHECK(!hal::http::perform(request).ok());
    request.cancelled = [] { return true; };
    CHECK_EQ(hal::http::perform(request).error, std::string("cancelled"));
}

TEST(host_sntp) {
    host::reset();
    int64_t utc = 0;
    host::setSntpTime(1796688000, true);
    CHECK(!hal::sntp::query(utc, 1000));  // offline
    goOnline();
    host::setSntpTime(1796688000, true);
    host::advance(4000);
    CHECK(hal::sntp::query(utc, 1000));
    CHECK_EQ(utc, int64_t{1796688004});
    host::setSntpTime(0, false);
    CHECK(!hal::sntp::query(utc, 1000));
}

TEST(host_websocket_script) {
    host::reset();
    goOnline();
    CHECK(hal::ws::connect("wss://example.com/ws", {}, 1000) == nullptr);  // no peer

    std::string seenUrl, seenHeader;
    std::vector<hal::ws::Message> sent;
    host::setWsPeer({[&](const std::string& url, const hal::http::Headers& headers) {
                         seenUrl = url;
                         if (!headers.empty()) seenHeader = headers[0].second;
                         return url != "wss://refused";
                     },
                     [&](const hal::ws::Message& message) {
                         sent.push_back(message);
                         if (!message.binary) host::pushIncoming({false, "re:" + message.data});
                     }});
    CHECK(hal::ws::connect("wss://refused", {}, 1000) == nullptr);
    auto socket = hal::ws::connect("wss://example.com/ws", {{"Authorization", "Bearer t"}}, 1000);
    CHECK(socket != nullptr);
    if (socket == nullptr) return;
    CHECK_EQ(seenUrl, std::string("wss://example.com/ws"));
    CHECK_EQ(seenHeader, std::string("Bearer t"));

    hal::ws::Message message;
    CHECK_EQ(socket->receive(message, 100), 0);
    CHECK(socket->sendText("hello"));
    CHECK(socket->sendBinary("\x01\x02", 2));
    CHECK_EQ(sent.size(), size_t{2});
    CHECK(sent[1].binary);
    CHECK_EQ(sent[1].data.size(), size_t{2});
    host::pushIncoming({true, "opus"});
    CHECK_EQ(socket->receive(message, 100), 1);
    CHECK_EQ(message.data, std::string("re:hello"));
    CHECK(!message.binary);

    // What the peer sent before closing still arrives; then the socket is dead.
    host::closeWsFromPeer();
    CHECK_EQ(socket->receive(message, 100), 1);
    CHECK(message.binary);
    CHECK_EQ(socket->receive(message, 100), -1);
    CHECK(!socket->sendText("late"));

    socket = hal::ws::connect("wss://example.com/ws", {}, 1000);
    CHECK(socket != nullptr);
    if (socket == nullptr) return;
    socket->close();
    CHECK(!socket->sendText("closed"));
    CHECK_EQ(socket->receive(message, 100), -1);
}

TEST(host_pcm_voices) {
    host::reset();
    hal::audio::setVolume(140);
    CHECK_EQ(host::volume(), 100);
    hal::audio::setVolume(35);
    CHECK_EQ(host::volume(), 35);

    static const int16_t samples[hal::audio::kSampleRate / 2] = {};  // half a second
    CHECK_EQ(hal::audio::playPcm(nullptr, 10, false), 0);
    const int once = hal::audio::playPcm(samples, std::size(samples), false);
    const int loop = hal::audio::playPcm(samples, std::size(samples), true);
    CHECK(once != 0 && loop != 0 && once != loop);
    CHECK_EQ(host::activePcmVoices(), 2);
    host::advance(499);
    CHECK(hal::audio::pcmPlaying(once));
    host::advance(1);
    CHECK(!hal::audio::pcmPlaying(once));
    host::advance(60000);
    CHECK(hal::audio::pcmPlaying(loop));
    CHECK_EQ(host::activePcmVoices(), 1);
    hal::audio::stopPcm(loop);
    CHECK(!hal::audio::pcmPlaying(loop));
    CHECK_EQ(host::activePcmVoices(), 0);
}

TEST(host_media_follows_virtual_time) {
    host::reset();
    using hal::media::State;
    CHECK(hal::media::status().state == State::Stopped);
    CHECK_EQ(host::mediaSource(), std::string());
    host::setMediaDuration(10000);
    hal::media::play("/sd/music/a.mp3");
    CHECK_EQ(host::mediaSource(), std::string("/sd/music/a.mp3"));
    CHECK(hal::media::status().state == State::Playing);
    CHECK_EQ(hal::media::status().durationMs, 10000u);
    host::advance(3000);
    CHECK_EQ(hal::media::status().positionMs, 3000u);
    hal::media::pause();
    host::advance(5000);
    CHECK(hal::media::status().state == State::Paused);
    CHECK_EQ(hal::media::status().positionMs, 3000u);
    hal::media::resume();
    hal::media::seek(8000);
    host::advance(1999);
    CHECK_EQ(hal::media::status().positionMs, 9999u);
    host::advance(1);
    CHECK(hal::media::status().state == State::Ended);
    CHECK_EQ(hal::media::status().positionMs, 10000u);

    // A stream has no length and never ends by itself.
    hal::media::play("https://radio.example/stream");
    host::advance(3600000);
    CHECK(hal::media::status().state == State::Playing);
    CHECK_EQ(hal::media::status().durationMs, 0u);
    host::failMedia("connection lost");
    CHECK(hal::media::status().state == State::Failed);
    CHECK_EQ(hal::media::status().error, std::string("connection lost"));
    hal::media::stop();
    CHECK(hal::media::status().state == State::Stopped);
    CHECK_EQ(host::mediaSource(), std::string());
}

TEST(host_voice) {
    host::reset();
    host::triggerWakeWord();
    CHECK(!hal::voice::takeWakeEvent());  // detection is off
    hal::voice::setWakeWordEnabled(true);
    host::triggerWakeWord();
    CHECK(hal::voice::takeWakeEvent());
    CHECK(!hal::voice::takeWakeEvent());

    std::string frame;
    host::pushMicFrame("f1");
    CHECK(!hal::voice::playFrame("x", 1));  // no session
    CHECK(hal::voice::startSession(24000));
    CHECK(!hal::voice::readFrame(frame));   // not capturing yet
    hal::voice::setCapturing(true);
    CHECK(hal::voice::level() > 0);
    CHECK(hal::voice::readFrame(frame));
    CHECK_EQ(frame, std::string("f1"));
    CHECK(!hal::voice::readFrame(frame));
    hal::voice::setCapturing(false);
    CHECK_EQ(hal::voice::level(), 0.0f);

    // Each queued frame is 60 ms of speech.
    CHECK(hal::voice::playFrame("a", 1));
    CHECK(hal::voice::playFrame("b", 1));
    CHECK_EQ(host::playedFrames(), size_t{2});
    CHECK(hal::voice::speaking());
    host::advance(119);
    CHECK(hal::voice::speaking());
    host::advance(1);
    CHECK(!hal::voice::speaking());
    hal::voice::playFrame("c", 1);
    hal::voice::flushPlayback();
    CHECK(!hal::voice::speaking());
    hal::voice::stopSession();
    CHECK(!hal::voice::playFrame("d", 1));
}

TEST(host_ota_recorder) {
    host::reset();
    std::string version;
    CHECK(!hal::ota::write("x", 1));
    CHECK(!hal::ota::finish(version));
    CHECK(!hal::ota::activate());
    CHECK(!host::otaConfirmed());
    hal::ota::confirmRunning();
    CHECK(host::otaConfirmed());

    host::setOtaImageVersion("v1.1.0");
    CHECK(hal::ota::begin(6));
    CHECK(hal::ota::write("abc", 3));
    CHECK(hal::ota::write("def", 3));
    CHECK_EQ(host::otaBytesWritten(), size_t{6});
    CHECK(!host::otaFinished());
    CHECK(hal::ota::finish(version));
    CHECK_EQ(version, std::string("v1.1.0"));
    CHECK(host::otaFinished());
    CHECK(!host::otaActivated());  // finishing does not change what boots
    CHECK(hal::ota::activate());
    CHECK(host::otaActivated());

    // A short image does not validate; an aborted one cannot be finished.
    CHECK(hal::ota::begin(10));
    hal::ota::write("abc", 3);
    CHECK(!hal::ota::finish(version));
    CHECK(!host::otaFinished());
    CHECK(!hal::ota::activate());
    CHECK(hal::ota::begin(0));
    hal::ota::write("abc", 3);
    hal::ota::abort();
    CHECK(!hal::ota::finish(version));
}

TEST(host_display_keeps_the_last_frame) {
    host::reset();
    constexpr size_t kBytes = hal::kScreenStride * hal::kScreenHeight;
    std::vector<uint8_t> frame(kBytes, 0), back(kBytes, 0xAA);
    hal::display::readBack(back.data());
    CHECK(back == frame);  // paper before anything is shown
    frame[0] = 0x80;
    frame[kBytes - 1] = 0x01;
    hal::display::present(frame.data(), false);
    hal::display::readBack(back.data());
    CHECK(back == frame);
    hal::display::present(frame.data(), true);  // dark appearance: as it appears
    hal::display::readBack(back.data());
    CHECK_EQ(int{back[0]}, 0x7F);
    CHECK_EQ(int{back[1]}, 0xFF);
    CHECK_EQ(int{back[kBytes - 1]}, 0xFE);
}

TEST(host_input_queues) {
    host::reset();
    hal::touch::Sample sample{};
    CHECK(!hal::touch::read(sample));
    hal::touch::inject({true, 10, 20, 100});
    hal::touch::inject({false, 12, 22, 130});
    CHECK(hal::touch::read(sample));
    CHECK(sample.down && sample.x == 10 && sample.y == 20 && sample.timeMs == 100);
    CHECK(hal::touch::read(sample));
    CHECK(!sample.down && sample.x == 12);
    CHECK(!hal::touch::read(sample));

    hal::buttons::Event event{};
    CHECK(!hal::buttons::poll(event));
    hal::buttons::inject({hal::buttons::Button::Side, hal::buttons::Action::LongPress});
    hal::buttons::inject({hal::buttons::Button::Home, hal::buttons::Action::Press});
    CHECK(hal::buttons::poll(event));
    CHECK(event.button == hal::buttons::Button::Side && event.action == hal::buttons::Action::LongPress);
    CHECK(hal::buttons::poll(event));
    CHECK(event.button == hal::buttons::Button::Home);
    CHECK(!hal::buttons::poll(event));
}

TEST(host_system) {
    host::reset();
    CHECK(std::strlen(hal::sys::version()) > 1 && hal::sys::version()[0] == 'v');
    CHECK_EQ(std::strlen(hal::sys::buildDate()), size_t{10});
    CHECK_EQ(std::string(hal::sys::model()), std::string("ESP32-S3-Touch-RLCD-4.2B"));
    CHECK_EQ(hal::sys::deviceId().size(), size_t{17});
    CHECK(hal::sys::heap().internalFree > 0);

    // Random bytes repeat after reset(), so tests that use them are deterministic.
    uint8_t first[16], second[16], again[16];
    hal::sys::random(first, sizeof(first));
    hal::sys::random(second, sizeof(second));
    CHECK(std::memcmp(first, second, sizeof(first)) != 0);
    host::reset();
    hal::sys::random(again, sizeof(again));
    CHECK(std::memcmp(first, again, sizeof(first)) == 0);

    CHECK(!host::rebootRequested());
    CHECK(!host::catchReboot([] {}));
    CHECK(!host::rebootRequested());
    CHECK(host::catchReboot([] { hal::sys::reboot(); }));
    CHECK(host::rebootRequested());
    host::reset();
    CHECK(!host::rebootRequested());
}
