// Simulator platform: fake Wi-Fi, HTTP handler, scripted WebSocket peer, SNTP.
#include <algorithm>
#include <deque>

#include "hal/net.h"
#include "platform/host/host.h"
#include "platform/host/internal.h"

namespace {

using host::internal::uptimeMs;

struct Connection {
    bool open = true;
};

struct State {
    std::vector<host::FakeNetwork> networks;
    uint32_t joinDelayMs = 800;
    bool enabled = false;
    hal::wifi::Status status;
    std::string password;
    uint64_t joinStartedMs = 0;
    bool rejoining = false;  // reconnecting after a drop: keeps trying instead of failing

    std::function<hal::http::Response(const hal::http::Request&)> httpHandler;

    int64_t sntpUtc = 0;
    uint64_t sntpSetAtMs = 0;
    bool sntpOk = false;

    host::WsPeer peer;
    bool peerSet = false;
    std::deque<hal::ws::Message> incoming;
    std::shared_ptr<Connection> connection;
};

State g;

const host::FakeNetwork* findNetwork(const std::string& ssid) {
    for (const auto& network : g.networks) {
        if (network.ssid == ssid) return &network;
    }
    return nullptr;
}

// Wi-Fi progress is evaluated lazily: virtual time only moves between calls.
void settleWifi() {
    auto& status = g.status;
    if (status.state == hal::wifi::State::Connected && findNetwork(status.ssid) == nullptr) {
        status.state = hal::wifi::State::Connecting;
        status.ip.clear();
        g.rejoining = true;
        g.joinStartedMs = uptimeMs();
    }
    if (status.state != hal::wifi::State::Connecting) return;
    if (uptimeMs() - g.joinStartedMs < g.joinDelayMs) return;

    const host::FakeNetwork* network = findNetwork(status.ssid);
    if (network != nullptr && network->password == g.password) {
        status.state = hal::wifi::State::Connected;
        status.lastFailure = hal::wifi::Failure::None;
        status.ip = "192.168.1.100";
        status.rssi = network->rssi;
        g.rejoining = false;
    } else if (!g.rejoining) {
        status.state = hal::wifi::State::Disconnected;
        status.lastFailure = network == nullptr ? hal::wifi::Failure::NotFound
                                                : hal::wifi::Failure::WrongPassword;
    }
}

class FakeSocket final : public hal::ws::Socket {
public:
    explicit FakeSocket(std::shared_ptr<Connection> connection)
        : connection_(std::move(connection)) {}
    ~FakeSocket() override { close(); }

    bool sendText(const std::string& text) override { return send({false, text}); }

    bool sendBinary(const void* data, size_t length) override {
        return send({true, std::string(static_cast<const char*>(data), length)});
    }

    // Never waits: virtual time does not move inside a call. What the peer queued
    // before closing is still delivered first.
    int receive(hal::ws::Message& out, uint32_t) override {
        if (current() && !g.incoming.empty()) {
            out = std::move(g.incoming.front());
            g.incoming.pop_front();
            return 1;
        }
        return connection_->open && host::internal::wifiConnected() ? 0 : -1;
    }

    void close() override { connection_->open = false; }

private:
    bool current() const { return g.connection == connection_; }

    bool send(const hal::ws::Message& message) {
        if (!current() || !connection_->open || !host::internal::wifiConnected()) return false;
        if (g.peer.onSend) g.peer.onSend(message);
        return true;
    }

    std::shared_ptr<Connection> connection_;
};

}  // namespace

namespace host {

bool internal::wifiConnected() {
    settleWifi();
    return g.status.state == hal::wifi::State::Connected;
}

void internal::resetNet() {
    if (g.connection) g.connection->open = false;
    g = State{};
}

void setNetworks(std::vector<FakeNetwork> networks, uint32_t joinDelayMs) {
    g.networks = std::move(networks);
    g.joinDelayMs = joinDelayMs;
}

void setHttpHandler(std::function<hal::http::Response(const hal::http::Request&)> handler) {
    g.httpHandler = std::move(handler);
}

void setSntpTime(int64_t utc, bool ok) {
    g.sntpUtc = utc;
    g.sntpSetAtMs = uptimeMs();
    g.sntpOk = ok;
}

void setWsPeer(WsPeer peer) {
    g.peer = std::move(peer);
    g.peerSet = true;
}

void pushIncoming(const hal::ws::Message& message) {
    g.incoming.push_back(message);
}

void closeWsFromPeer() {
    if (g.connection) g.connection->open = false;
}

}  // namespace host

namespace hal {

namespace wifi {

void setEnabled(bool enabled) {
    if (enabled == g.enabled) return;
    g.enabled = enabled;
    g.status = Status{};
    g.status.state = enabled ? State::Disconnected : State::Off;
    g.rejoining = false;
}

bool scan(std::vector<Network>& out) {
    out.clear();
    if (!g.enabled) return false;
    for (const auto& network : g.networks) {
        out.push_back({network.ssid, network.rssi, !network.password.empty()});
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const Network& a, const Network& b) { return a.rssi > b.rssi; });
    return true;
}

void join(const std::string& ssid, const std::string& password) {
    if (!g.enabled) return;
    g.status = Status{};
    g.status.state = State::Connecting;
    g.status.ssid = ssid;
    g.password = password;
    g.joinStartedMs = uptimeMs();
    g.rejoining = false;
}

void disconnect() {
    if (!g.enabled) return;
    g.status = Status{};
    g.status.state = State::Disconnected;
    g.rejoining = false;
}

Status status() {
    settleWifi();
    return g.status;
}

}  // namespace wifi

namespace http {

Response perform(const Request& request) {
    Response response;
    if (!host::internal::wifiConnected() || !g.httpHandler) {
        response.error = "offline";
        return response;
    }
    response = g.httpHandler(request);
    if (request.cancelled && request.cancelled()) {
        response.body.clear();
        response.error = "cancelled";
    } else if (response.status != 0 && request.onStatus && !request.onStatus(response.status)) {
        response.body.clear();
        response.error = "stopped";
    } else if (request.onData) {
        constexpr size_t kChunk = 4096;
        for (size_t offset = 0; offset < response.body.size(); offset += kChunk) {
            const size_t length = std::min(kChunk, response.body.size() - offset);
            const auto* data = reinterpret_cast<const uint8_t*>(response.body.data()) + offset;
            if (!request.onData(data, length)) {
                response.error = "stopped";
                break;
            }
        }
        response.body.clear();
    } else if (response.body.size() > request.maxBodyBytes) {
        response.body.resize(request.maxBodyBytes);
        response.error = "too large";
    }
    return response;
}

}  // namespace http

namespace ws {

std::unique_ptr<Socket> connect(const std::string& url, const http::Headers& headers, uint32_t) {
    if (!host::internal::wifiConnected() || !g.peerSet) return nullptr;
    if (g.peer.onConnect && !g.peer.onConnect(url, headers)) return nullptr;
    if (g.connection) g.connection->open = false;
    g.connection = std::make_shared<Connection>();
    return std::make_unique<FakeSocket>(g.connection);
}

}  // namespace ws

namespace sntp {

bool query(int64_t& utcOut, uint32_t) {
    if (!host::internal::wifiConnected() || !g.sntpOk) return false;
    utcOut = g.sntpUtc + static_cast<int64_t>((uptimeMs() - g.sntpSetAtMs) / 1000);
    return true;
}

}  // namespace sntp

}  // namespace hal
