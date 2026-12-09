// WebSocket client on the transport layer of ESP-IDF (esp_transport_ws over
// TLS or plain TCP). The transport does the upgrade and the framing; this
// file assembles messages and answers control frames.
#include <algorithm>
#include <cstdlib>
#include <mutex>

#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_tcp.h"
#include "esp_transport_ws.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "hal/net.h"

namespace {

const char* const kTag = "ws";

constexpr int kReadBytes = 4096;
constexpr size_t kMaxMessageBytes = 256 * 1024;
constexpr int kSendTimeoutMs = 5000;
// Once a message has started, how long its next piece may take.
constexpr int kStallTimeoutMs = 10000;
// receive() gives the lock up this often, so a sender never waits longer.
constexpr int kPollSliceMs = 20;

bool isControl(ws_transport_opcodes_t opcode) { return opcode & 0x08; }

class Socket final : public hal::ws::Socket {
public:
    Socket(esp_transport_handle_t link, esp_transport_handle_t ws) : link_(link), ws_(ws), buffer_(kReadBytes, '\0') {}

    ~Socket() override {
        close();
        esp_transport_destroy(ws_);
        esp_transport_destroy(link_);
    }

    bool sendText(const std::string& text) override {
        const std::lock_guard lock(mutex_);
        return send(WS_TRANSPORT_OPCODES_TEXT, text.data(), text.size());
    }

    bool sendBinary(const void* data, size_t length) override {
        const std::lock_guard lock(mutex_);
        return send(WS_TRANSPORT_OPCODES_BINARY, data, length);
    }

    int receive(hal::ws::Message& out, uint32_t timeoutMs) override {
        // Until the first piece of a message; from then on, until its next piece.
        int64_t deadline = esp_timer_get_time() + int64_t(timeoutMs) * 1000;
        out.data.clear();
        bool started = false;
        for (;;) {
            {
                const std::lock_guard lock(mutex_);
                if (!open_) return -1;
                const int64_t leftMs = (deadline - esp_timer_get_time()) / 1000;
                const int ready = esp_transport_poll_read(ws_, int(std::clamp<int64_t>(leftMs, 0, kPollSliceMs)));
                if (ready < 0) return fail("connection lost");
                if (ready > 0) {
                    if (const int result = readFrame(out); result != 0) return result;
                    if (frameLeft_ > 0 || !out.data.empty()) {
                        started = true;
                        deadline = esp_timer_get_time() + int64_t(kStallTimeoutMs) * 1000;
                    }
                } else if (leftMs <= 0) {
                    return started ? fail("message stalled") : 0;
                }
            }
            // A FreeRTOS mutex is not handed over: without this the loop would
            // take it again before a waiting sender ran.
            taskYIELD();
        }
    }

    void close() override {
        const std::lock_guard lock(mutex_);
        if (!open_) return;
        const char normal[] = {0x03, char(0xE8)};  // status 1000
        send(WS_TRANSPORT_OPCODES_CLOSE, normal, sizeof(normal));
        shut();
    }

private:
    // Reads what has arrived of one frame. Returns 1 when it completed a
    // message, -1 when the connection ended, 0 otherwise. Caller holds the mutex.
    int readFrame(hal::ws::Message& out) {
        const int count = esp_transport_read(ws_, buffer_.data(), kReadBytes, kStallTimeoutMs);
        if (count < 0) return fail("connection lost");
        const ws_transport_opcodes_t opcode = esp_transport_ws_get_read_opcode(ws_);
        // A frame can take several reads; the transport reads a new header only after the last one's payload.
        if (frameLeft_ == 0) frameLeft_ = size_t(esp_transport_ws_get_read_payload_len(ws_));
        if (size_t(count) > frameLeft_) return fail("framing error");
        frameLeft_ -= size_t(count);
        std::string& target = isControl(opcode) ? control_ : out.data;
        if (target.size() + size_t(count) > kMaxMessageBytes) return fail("message too large");
        target.append(buffer_.data(), size_t(count));
        if (frameLeft_ > 0) return 0;

        switch (opcode) {
            case WS_TRANSPORT_OPCODES_PING:
                send(WS_TRANSPORT_OPCODES_PONG, control_.data(), control_.size());
                control_.clear();
                return open_ ? 0 : -1;
            case WS_TRANSPORT_OPCODES_PONG:
                control_.clear();
                return 0;
            case WS_TRANSPORT_OPCODES_CLOSE:
                // The peer is leaving: echo its status and go.
                send(WS_TRANSPORT_OPCODES_CLOSE, control_.data(), std::min<size_t>(control_.size(), 2));
                shut();
                return -1;
            case WS_TRANSPORT_OPCODES_TEXT:
            case WS_TRANSPORT_OPCODES_BINARY:
                out.binary = opcode == WS_TRANSPORT_OPCODES_BINARY;
                [[fallthrough]];
            default:  // a continuation keeps the type of the message's first frame
                return esp_transport_ws_get_fin_flag(ws_) ? 1 : 0;
        }
    }

    // Caller holds the mutex.
    bool send(ws_transport_opcodes_t opcode, const void* data, size_t length) {
        if (!open_) return false;
        // The transport masks the payload in place, and the caller's bytes may be constant.
        scratch_.assign(static_cast<const char*>(data), length);
        const int sent = esp_transport_ws_send_raw(ws_, ws_transport_opcodes_t(opcode | WS_TRANSPORT_OPCODES_FIN),
                                                   scratch_.data(), int(length), kSendTimeoutMs);
        if (sent == int(length)) return true;
        fail("send failed");
        return false;
    }

    int fail(const char* reason) {
        ESP_LOGW(kTag, "%s", reason);
        shut();
        return -1;
    }

    void shut() {
        esp_transport_close(ws_);
        open_ = false;
    }

    std::mutex mutex_;  // one TLS session underneath: reads and writes take turns
    esp_transport_handle_t link_;
    esp_transport_handle_t ws_;
    bool open_ = true;
    size_t frameLeft_ = 0;  // payload bytes of the current frame still to come
    std::string buffer_;
    std::string control_;   // payload of a control frame, which may arrive inside a fragmented message
    std::string scratch_;
};

}  // namespace

namespace hal::ws {

std::unique_ptr<Socket> connect(const std::string& url, const http::Headers& headers, uint32_t timeoutMs) {
    const bool secure = url.starts_with("wss://");
    if (!secure && !url.starts_with("ws://")) return nullptr;
    if (wifi::status().state != wifi::State::Connected) return nullptr;
    const size_t hostStart = url.find("://") + 3;
    const size_t pathStart = std::min(url.find_first_of("/?", hostStart), url.size());
    std::string host = url.substr(hostStart, pathStart - hostStart);
    std::string path = url.substr(pathStart);
    if (path.empty() || path[0] != '/') path.insert(0, "/");
    int port = secure ? 443 : 80;
    if (const size_t colon = host.rfind(':'); colon != std::string::npos) {
        port = atoi(host.c_str() + colon + 1);
        host.resize(colon);
    }
    std::string headerLines;
    for (const auto& [name, value] : headers) headerLines += name + ": " + value + "\r\n";

    const esp_transport_handle_t link = secure ? esp_transport_ssl_init() : esp_transport_tcp_init();
    const esp_transport_handle_t ws = link ? esp_transport_ws_init(link) : nullptr;
    if (!ws) {
        if (link) esp_transport_destroy(link);
        return nullptr;
    }
    if (secure) esp_transport_ssl_crt_bundle_attach(link, esp_crt_bundle_attach);
    esp_transport_ws_config_t config = {};
    config.ws_path = path.c_str();
    config.headers = headerLines.empty() ? nullptr : headerLines.c_str();
    config.propagate_control_frames = true;  // answered in Socket::readFrame, where a close is noticed at once
    esp_transport_ws_set_config(ws, &config);

    auto socket = std::make_unique<::Socket>(link, ws);
    if (esp_transport_connect(ws, host.c_str(), port, int(timeoutMs)) < 0) {
        ESP_LOGW(kTag, "%s: connect failed", host.c_str());
        return nullptr;
    }
    return socket;
}

}  // namespace hal::ws
