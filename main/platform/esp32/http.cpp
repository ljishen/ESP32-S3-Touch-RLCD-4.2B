// HTTP and HTTPS requests on esp_http_client.
//
// Memory: mbedTLS allocates from PSRAM (sdkconfig), and so do the buffers
// here: this file asks for PSRAM outright, the client's own buffers and a
// collected body get there through malloc(), which sends anything of 2 KB or
// more to PSRAM. What a TLS session still takes from internal RAM is the
// socket, lwIP's segments and the hardware crypto drivers.
#include <strings.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "miniz.h"

#include "hal/device.h"
#include "hal/hal.h"
#include "hal/net.h"

namespace {

const char* const kTag = "http";

constexpr int kMaxRedirects = 5;
// Also the limit for the response headers and for the request line, and
// redirect targets with signed query strings run past 1 KB.
constexpr int kBufferBytes = 4096;

// How long a read waits before the request is asked again whether it was cancelled.
constexpr int kReadMs = 1000;

// One transfer at a time. Several TLS sessions at once multiply what each
// takes from internal RAM, and the callers are background refreshes that lose
// nothing by queueing.
std::mutex transferMutex;

struct HeapFree {
    void operator()(void* block) const { heap_caps_free(block); }
};
template <typename T>
std::unique_ptr<T, HeapFree> allocatePsram(size_t bytes = sizeof(T)) {
    return std::unique_ptr<T, HeapFree>(static_cast<T*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM)));
}

using Sink = std::function<bool(const uint8_t* data, size_t length)>;

// Streaming gzip decoder on the inflate routine in the chip's ROM. The check
// sum at the end is not verified: the transport already protects the data.
class Inflater {
public:
    bool begin() {
        state_ = allocatePsram<State>();
        if (state_) tinfl_init(&state_->decompressor);
        return state_ != nullptr;
    }

    // False if the data is not gzip or the sink refuses it.
    bool feed(const uint8_t* data, size_t length, const Sink& sink) {
        if (inBody_) return inflate(data, length, sink);
        header_.append(reinterpret_cast<const char*>(data), length);
        const int headerLength = parseHeader();
        if (headerLength <= 0) return headerLength == 0;
        inBody_ = true;
        const std::string rest = header_.substr(headerLength);
        header_ = {};
        return inflate(reinterpret_cast<const uint8_t*>(rest.data()), rest.size(), sink);
    }

private:
    struct State {
        tinfl_decompressor decompressor;
        uint8_t window[TINFL_LZ_DICT_SIZE];  // inflate copies from its own earlier output
    };

    // Length of the gzip header in header_, 0 if more bytes are needed, -1 if it is not one.
    int parseHeader() const {
        const auto byte = [&](size_t i) { return uint8_t(header_[i]); };
        if (header_.size() < 10) return 0;
        if (byte(0) != 0x1F || byte(1) != 0x8B || byte(2) != 8) return -1;
        const uint8_t flags = byte(3);
        size_t at = 10;
        if (flags & 0x04) {  // extra field, with its length
            if (header_.size() < at + 2) return 0;
            at += 2 + (byte(at) | byte(at + 1) << 8);
        }
        for (const uint8_t text : {0x08, 0x10}) {  // file name, comment: zero-terminated
            if (!(flags & text)) continue;
            const size_t end = header_.find('\0', at);
            if (end == std::string::npos) return 0;
            at = end + 1;
        }
        if (flags & 0x02) at += 2;  // header check sum
        return header_.size() >= at ? int(at) : 0;
    }

    bool inflate(const uint8_t* data, size_t length, const Sink& sink) {
        while (!done_) {
            size_t consumed = length;
            size_t produced = TINFL_LZ_DICT_SIZE - windowFill_;
            const tinfl_status status =
                tinfl_decompress(&state_->decompressor, data, &consumed, state_->window, state_->window + windowFill_,
                                 &produced, TINFL_FLAG_HAS_MORE_INPUT);
            data += consumed;
            length -= consumed;
            if (produced > 0 && !sink(state_->window + windowFill_, produced)) return false;
            windowFill_ = (windowFill_ + produced) % TINFL_LZ_DICT_SIZE;
            if (status < TINFL_STATUS_DONE) return false;
            done_ = status == TINFL_STATUS_DONE;
            if (status == TINFL_STATUS_NEEDS_MORE_INPUT && length == 0) break;
        }
        return true;
    }

    std::unique_ptr<State, HeapFree> state_;
    std::string header_;  // the stream's first bytes, until the header is whole
    size_t windowFill_ = 0;
    bool inBody_ = false;
    bool done_ = false;
};

// "https://host:port" of a URL: what a request may be logged as (paths and
// queries can carry keys) and what decides whether a redirect leaves the site.
std::string origin(const std::string& url) {
    const size_t scheme = url.find("://");
    return url.substr(0, url.find_first_of("/?#", scheme == std::string::npos ? 0 : scheme + 3));
}

esp_http_client_method_t methodOf(const std::string& name) {
    static constexpr struct {
        const char* name;
        esp_http_client_method_t method;
    } kMethods[] = {{"POST", HTTP_METHOD_POST},   {"PUT", HTTP_METHOD_PUT},       {"PATCH", HTTP_METHOD_PATCH},
                    {"HEAD", HTTP_METHOD_HEAD},   {"DELETE", HTTP_METHOD_DELETE}};
    for (const auto& entry : kMethods)
        if (name == entry.name) return entry.method;
    return HTTP_METHOD_GET;
}

struct Exchange {
    bool gzip = false;  // the response of the current hop is compressed
};

esp_err_t onEvent(esp_http_client_event_t* event) {
    if (event->event_id == HTTP_EVENT_ON_HEADER && strcasecmp(event->header_key, "Content-Encoding") == 0) {
        static_cast<Exchange*>(event->user_data)->gzip = strcasecmp(event->header_value, "gzip") == 0;
    }
    return ESP_OK;
}

// Sends the request and follows redirects until a final response has its
// headers in. Returns an error text, empty on success.
const char* sendRequest(esp_http_client_handle_t client, const hal::http::Request& request, Exchange& exchange,
                    int& status) {
    esp_http_client_method_t method = methodOf(request.method);
    std::string body = request.body;
    std::string from = origin(request.url);
    for (int hop = 0;; ++hop) {
        if (request.cancelled && request.cancelled()) return "cancelled";  // each connect can take seconds
        exchange.gzip = false;
        esp_http_client_set_method(client, method);
        if (esp_http_client_open(client, int(body.size())) != ESP_OK) return "connect failed";
        if (!body.empty() && esp_http_client_write(client, body.data(), int(body.size())) != int(body.size())) {
            return "send failed";
        }
        const int64_t length = esp_http_client_fetch_headers(client);
        if (length < 0) return length == -ESP_ERR_HTTP_EAGAIN ? "timeout" : "no response";
        status = esp_http_client_get_status_code(client);
        if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) return "";
        if (hop == kMaxRedirects) return "too many redirects";
        if (esp_http_client_set_redirection(client) != ESP_OK) return "bad redirect";
        // As browsers do: these turn a POST into a GET of the new place.
        if (status == 303 || (method == HTTP_METHOD_POST && status != 307 && status != 308)) {
            method = HTTP_METHOD_GET;
            body.clear();
        }
        const auto url = allocatePsram<char>(kBufferBytes);
        if (!url || esp_http_client_get_url(client, url.get(), kBufferBytes) != ESP_OK) return "bad redirect";
        // Credentials are for the site they were given to.
        if (const std::string to = origin(url.get()); to != from) {
            esp_http_client_delete_header(client, "Authorization");
            from = to;
        }
        esp_http_client_close(client);
    }
}

// Reads the body into `response` or the request's sink. Returns an error text, empty on success.
const char* readBody(esp_http_client_handle_t client, const hal::http::Request& request, bool gzip,
                    hal::http::Response& response) {
    const char* error = "";
    const Sink deliver = [&](const uint8_t* data, size_t length) {
        if (request.onData) {
            if (request.onData(data, length)) return true;
            error = "stopped";
        } else if (response.body.size() + length > request.maxBodyBytes) {
            error = "body too large";
        } else {
            response.body.append(reinterpret_cast<const char*>(data), length);
            return true;
        }
        return false;
    };
    Inflater inflater;
    const auto buffer = allocatePsram<uint8_t>(kBufferBytes);
    if (!buffer || (gzip && !inflater.begin())) return "out of memory";
    // One allocation of the final size instead of the string growing through several.
    const int64_t announced = esp_http_client_get_content_length(client);
    if (!request.onData && !gzip && announced > 0) {
        response.body.reserve(size_t(std::min<int64_t>(announced, int64_t(request.maxBodyBytes))));
    }
    esp_http_client_set_timeout_ms(client, std::min(kReadMs, int(request.timeoutMs)));
    for (uint32_t lastData = hal::millis();;) {
        if (request.cancelled && request.cancelled()) return "cancelled";
        const int count = esp_http_client_read(client, reinterpret_cast<char*>(buffer.get()), kBufferBytes);
        if (count == -ESP_ERR_HTTP_EAGAIN) {
            if (hal::millis() - lastData >= request.timeoutMs) return "timeout";
            continue;
        }
        lastData = hal::millis();
        if (count < 0) return "connection lost";
        if (count == 0) return esp_http_client_is_complete_data_received(client) ? "" : "incomplete";
        const bool ok = gzip ? inflater.feed(buffer.get(), size_t(count), deliver) : deliver(buffer.get(), size_t(count));
        if (!ok) return error[0] ? error : "bad gzip data";
    }
}

}  // namespace

namespace hal::http {

Response perform(const Request& request) {
    Response response;
    if (wifi::status().state != wifi::State::Connected) {
        response.error = "offline";
        return response;
    }
    const std::lock_guard lock(transferMutex);
    // Light sleep between packets would stretch a transfer several times over.
    sys::holdAwake(true);

    Exchange exchange;
    const std::string agent = std::string(sys::model()) + "/" + sys::version();
    esp_http_client_config_t config = {};
    config.url = request.url.c_str();
    config.user_agent = agent.c_str();
    config.timeout_ms = int(request.timeoutMs);
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.disable_auto_redirect = true;  // followed here, to count hops and keep credentials on their site
    config.buffer_size = kBufferBytes;
    config.buffer_size_tx = kBufferBytes;
    config.event_handler = onEvent;
    config.user_data = &exchange;
    const esp_http_client_handle_t client = esp_http_client_init(&config);
    const char* error = "bad URL";
    if (client) {
        bool encodingChosen = false;
        for (const auto& [name, value] : request.headers) {
            esp_http_client_set_header(client, name.c_str(), value.c_str());
            encodingChosen = encodingChosen || strcasecmp(name.c_str(), "Accept-Encoding") == 0;
        }
        // JSON shrinks to a fifth or less, which is that much less radio time.
        if (!encodingChosen) esp_http_client_set_header(client, "Accept-Encoding", "gzip");

        int status = 0;
        error = sendRequest(client, request, exchange, status);
        if (!error[0]) {
            response.status = status;
            if (request.onStatus && !request.onStatus(status)) {
                error = "stopped";
            } else if (request.method != "HEAD") {
                error = readBody(client, request, exchange.gzip, response);
            }
        }
        // Always torn down: a failed transfer leaves a half-read response in the client.
        esp_http_client_cleanup(client);
    }
    sys::holdAwake(false);
    if (error[0]) {
        response.error = error;
        ESP_LOGW(kTag, "%s: %s", origin(request.url).c_str(), error);
    }
    return response;
}

}  // namespace hal::http
