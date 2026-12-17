// Software update: check the release manifest, download the image into the spare
// slot while hashing it, verify, and restart into it. snapshot() and version() are
// thread-safe; everything else is called on the UI thread.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace svc::update {

enum class State : uint8_t {
    Idle, Checking, UpToDate, Available, Downloading, Verifying, ReadyToRestart, Failed,
};
enum class Failure : uint8_t {
    None, Offline, LowBattery, CheckFailed, DownloadFailed, Corrupt, WrongImage,
};
const char* failureText(Failure failure);  // localized, "" for None

struct Snapshot {
    State state = State::Idle;
    // The newer release found by the last check; empty version when there is none.
    // Kept through Downloading, Verifying, ReadyToRestart and Failed.
    std::string version;
    uint32_t size = 0;  // bytes, 0 if the manifest does not say
    std::string notes;
    float progress = 0;           // 0..1 while Downloading
    uint32_t bytesPerSecond = 0;
    bool cancelling = false;  // while Downloading: cancel() was asked; a connection being made ends first
    Failure failure = Failure::None;  // why state is Failed
    // What Settings badges: a newer release is known and not installed yet.
    bool available() const { return !version.empty() && state != State::ReadyToRestart; }
    const char* reason() const { return failureText(failure); }
};

// Requires svc::network::begin() to have run. Also confirms the running image to the
// bootloader once the system has stayed up for 10 seconds.
void begin();
Snapshot snapshot();
uint32_t version();

// Asks the release server. Ends in UpToDate, Available or Failed. Also runs by itself
// once a day while connected, silently: an automatic check never ends in Failed.
void check();
// Downloads and verifies the available release. Ends in ReadyToRestart or Failed;
// from Failed it can be called again.
void install();
// Stops a download; the state returns to Available, after Snapshot::cancelling while
// a connection is being made (seconds).
void cancel();
// Boots the installed release. Does nothing unless the state is ReadyToRestart.
void restart();

struct Manifest {
    std::string version;
    std::string url;
    std::string sha256;  // 64 hex digits
    std::string notes;
    uint32_t size = 0;
};
// False unless version, url (https) and sha256 are present and well formed.
bool parseManifest(std::string_view body, Manifest& out);
// Semantic versions, leading "v" optional: <0, 0, >0 like strcmp. A pre-release
// ("1.1.0-rc1") sorts before its release.
int compareVersions(std::string_view a, std::string_view b);

}  // namespace svc::update
