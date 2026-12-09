// Wi-Fi: known networks, automatic joining, scanning and connection state.
// snapshot(), version() and connected() are thread-safe; everything else is called
// on the UI thread.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "hal/net.h"

namespace svc::network {

using State = hal::wifi::State;
using Failure = hal::wifi::Failure;

struct Row {
    std::string ssid;
    int bars;      // 1..3 for a visible network
    bool secured;
    bool known;    // joins without asking for a password
};

struct Snapshot {
    bool enabled = false;
    State state = State::Off;
    std::string ssid;  // network joined or being joined
    std::string ip;
    int rssi = 0;
    int bars = 0;      // 0..3, 0 unless connected
    bool scanning = false;
    std::vector<Row> results;  // current network first, then strongest first
    std::vector<std::string> known;  // remembered ssids, most recently joined first
    Failure lastFailure = Failure::None;  // why the last join ended; cleared by the next one
};

// Loads the known networks and starts joining if Wi-Fi is enabled. Calling it again
// restarts the service from storage and drops the observers.
void begin();
Snapshot snapshot();
uint32_t version();
bool connected();

void setEnabled(bool enabled);
// Refreshes Snapshot::results in the background.
void scan();
// Joins a network; it is remembered once it connects. A rejected password shows up
// as Snapshot::lastFailure == Failure::WrongPassword.
void join(const std::string& ssid, const std::string& password);
void joinKnown(const std::string& ssid);
// Removes a known network, disconnecting from it if it is the current one.
void forget(const std::string& ssid);

// Runs fn on the UI thread every time a connection comes up.
void onConnected(std::function<void()> fn);

int signalBars(int rssi);
const char* failureText(Failure failure);  // localized, "" for None

}  // namespace svc::network
