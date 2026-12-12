// Wi-Fi, HTTP(S), WebSocket and SNTP.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace hal {

namespace wifi {
struct Network {
    std::string ssid;
    int rssi;      // dBm
    bool secured;
};
enum class State : uint8_t { Off, Disconnected, Connecting, Connected };
enum class Failure : uint8_t { None, NotFound, WrongPassword, Timeout, Other };
struct Status {
    State state = State::Off;
    Failure lastFailure = Failure::None;  // why the last join attempt ended, if it did
    std::string ssid;                     // network joined or being joined
    std::string ip;
    int rssi = 0;
};
// Radio on/off. Off drops any connection.
void setEnabled(bool enabled);
// Blocking scan (a few seconds), strongest first, duplicates merged. Call from a worker.
bool scan(std::vector<Network>& out);
// Starts joining; returns at once with status() already reporting Connecting.
// Progress is visible through status(); every
// state change calls hal::wakeUi(). Reconnects on its own after a drop.
void join(const std::string& ssid, const std::string& password);
void disconnect();
Status status();
}  // namespace wifi

namespace http {
using Headers = std::vector<std::pair<std::string, std::string>>;
struct Request {
    std::string method = "GET";
    std::string url;
    Headers headers;
    std::string body;
    uint32_t timeoutMs = 10000;
    size_t maxBodyBytes = 64 * 1024;  // larger responses fail unless onData is set
    // Streaming: receives body chunks instead of collecting them; return false to stop.
    std::function<bool(const uint8_t* data, size_t length)> onData;
    // Called with the final status (after redirects), before any onData; return false
    // to stop without reading the body.
    std::function<bool(int status)> onStatus;
    // Polled during the transfer; return true to abort.
    std::function<bool()> cancelled;
};
struct Response {
    int status = 0;       // HTTP status, 0 on transport failure
    std::string body;     // empty when onData was used
    std::string error;    // short reason when status is 0 or the body was cut
    bool ok() const { return status >= 200 && status < 300 && error.empty(); }
};
// Blocking, follows redirects, verifies TLS against the bundled roots, transparently
// inflates gzip. Call from a worker.
Response perform(const Request& request);
}  // namespace http

namespace ws {
struct Message {
    bool binary = false;
    std::string data;
};
class Socket {
public:
    virtual ~Socket() = default;
    virtual bool sendText(const std::string& text) = 0;
    virtual bool sendBinary(const void* data, size_t length) = 0;
    // Waits up to timeoutMs for one message. Returns 1 with a message, 0 on timeout,
    // -1 when the connection is closed or broken.
    virtual int receive(Message& out, uint32_t timeoutMs) = 0;
    virtual void close() = 0;
};
// Blocking connect and upgrade. Null on failure.
std::unique_ptr<Socket> connect(const std::string& url, const http::Headers& headers,
                                uint32_t timeoutMs);
}  // namespace ws

namespace sntp {
// Blocking query of public time servers. Call from a worker.
bool query(int64_t& utcOut, uint32_t timeoutMs);
}  // namespace sntp

}  // namespace hal
