// Controls for the simulator platform, used by tests and the sim runner.
// Time is virtual: nothing advances unless advance() is called.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "hal/net.h"

namespace host {

// Restores every fake to its power-on state (empty kv, time zero, no networks...)
// and drops everything scheduled through sys/runtime.h.
void reset();

// Virtual clocks.
void advance(uint32_t ms);      // moves hal::millis() and hal::clock::now() together
void setWallClock(int64_t utc); // hal::clock
void setRtc(int64_t utc, bool valid);

// Background work: hal::worker runs a job inline, unless held: then jobs queue up
// as they do behind a busy worker thread, and runHeldWorker() runs the next.
void holdWorkers(bool hold);
size_t heldWorkers();
void runHeldWorker();

// Directory on the real file system that backs "/data" and "/sd" (default: a fresh
// temp directory). setSdPresent(false) makes mountSd() fail.
void setStorageRoot(const std::string& dir);
void setSdPresent(bool present);

// Sensors.
void setClimate(float temperatureC, float humidityPercent, bool ok = true);
void setBatteryMillivolts(int millivolts);
void setUsbHost(bool connected);  // hal::battery::usbHost

// Wi-Fi: the visible networks and their passwords ("" = open). Joining succeeds
// after `joinDelayMs` of virtual time if the password matches.
struct FakeNetwork {
    std::string ssid;
    std::string password;
    int rssi;
};
void setNetworks(std::vector<FakeNetwork> networks, uint32_t joinDelayMs = 800);

// HTTP: every hal::http::perform goes to this handler (default: status 0, "offline").
// It fails with "offline" regardless while Wi-Fi is not connected.
void setHttpHandler(std::function<hal::http::Response(const hal::http::Request&)> handler);
// SNTP result (default: fails).
void setSntpTime(int64_t utc, bool ok);

// WebSocket: a scripted peer. `onConnect` may refuse; text/binary sent by the client
// arrive in `onSend`; pushIncoming() queues a message for the client to receive.
struct WsPeer {
    std::function<bool(const std::string& url, const hal::http::Headers& headers)> onConnect;
    std::function<void(const hal::ws::Message&)> onSend;
};
void setWsPeer(WsPeer peer);
void pushIncoming(const hal::ws::Message& message);
void closeWsFromPeer();

// Audio and voice observation.
int volume();
int activePcmVoices();
std::string mediaSource();                 // what hal::media was asked to play, "" if stopped
size_t mediaPlays();                       // hal::media::play calls so far; resume() is not one
void setMediaDuration(uint32_t durationMs);  // fake file length; position follows virtual time
void setMediaLoadDelay(uint32_t ms);       // how long a source stays Loading after play() (default 0)
void failMedia(const std::string& error);
void triggerWakeWord();
void pushMicFrame(const std::string& opus);
size_t playedFrames();                     // Opus frames handed to voice::playFrame so far

// OTA observation.
size_t otaBytesWritten();
bool otaFinished();
bool otaActivated();
bool otaConfirmed();                      // hal::ota::confirmRunning() was called
void setOtaImageVersion(const std::string& version);  // what finish() reports
bool rebootRequested();                    // hal::sys::reboot() records instead of exiting
// hal::sys::reboot() may not return, so a test that expects one runs the code inside
// catchReboot(): the reboot unwinds to here (returns true) without running the
// destructors of the frames in between. Outside catchReboot() a reboot ends the
// process with kRebootExitCode.
bool catchReboot(const std::function<void()>& body);
inline constexpr int kRebootExitCode = 75;

}  // namespace host
