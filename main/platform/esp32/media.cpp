// The media player: MP3 files from the card, and radio over HTTP(S): MP3 or
// AAC streams, and HLS (a playlist of MPEG-TS segments with AAC in them, how
// most stations in China broadcast).
//
// One task reads, decodes, brings the sound to 48 kHz mono and queues it for
// the mixer. The queue is the only buffer: when it is full the task waits, so
// a file is read at playing speed and a live stream is paced by its server.
// Streams have their own connections instead of hal::http, whose single
// transfer slot a radio station would hold for hours.
#include <strings.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include "esp_aac_dec.h"
#include "esp_ae_rate_cvt.h"
#include "esp_audio_simple_dec.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mp3_dec.h"
#include "impl/esp_ts_dec.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

#include "core/hls.h"
#include "core/utf8.h"
#include "hal/audio.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "hal/net.h"
#include "hal/storage.h"
#include "platform/esp32/audio_io.h"
#include "platform/esp32/board.h"

namespace {

using hal::media::State;
using hal::media::Status;

const char* const kTag = "media";

constexpr size_t kInputBytes = 4096;
// A station is read in pieces of about a tenth of a second, so the queue is
// topped up steadily instead of in bursts longer than it can hold.
constexpr size_t kStreamReadBytes = 1024;
// A station starts, and restarts after running dry, with this much queued:
// over a path that loses packets the sound arrives in bursts with gaps of a
// second or two, and the queue (audioio::media, 8 s) has to bridge them.
constexpr size_t kPrebufferSamples = audioio::kOutputRate * 3;
constexpr size_t kPcmSamples = 1152 * 2;  // one MPEG frame, stereo; grown for HE-AAC
constexpr int kConnectTimeoutMs = 8000;
constexpr int kReadTimeoutMs = 1000;
// A live stream that delivers nothing for this long is taken as dead.
constexpr int kStallMs = 8000;
constexpr int kMaxRedirects = 3;
constexpr int kStreamAttempts = 3;
// Wi-Fi drops for a few seconds now and then (the access point roams or kicks
// the station): wait this long for it before an attempt counts.
constexpr uint32_t kOfflineWaitMs = 20000;
constexpr size_t kMaxTagBytes = 256 * 1024;  // tags with cover art; larger ones are skipped unread
constexpr size_t kMaxPlaylistBytes = 64 * 1024;
// An HLS station starts this many segments before the newest: the newest may
// have only just begun, and the next has to exist by the time it has played.
constexpr int kHlsLeadSegments = 3;
// An HLS station whose playlist gains no segment for this many target
// durations (a CDN serving a stale copy, a playlist that ended) is taken as dead.
constexpr uint32_t kHlsStallTargets = 3;

struct Shared {
    std::mutex mutex;
    std::string source;
    uint32_t generation = 0;  // changes with every play() and stop()
    bool paused = false;
    bool started = false;     // sound of this source has reached the mixer
    int64_t seekMs = -1;
    Status status;
};
Shared shared;
TaskHandle_t task;
// Position = base + what the mixer has taken of what was queued since.
std::atomic<uint32_t> positionBaseMs{0};
std::atomic<uint64_t> queuedSamples{0};
std::atomic<bool> buffering{false};

// The mixer plays the queue unless the user paused or a station is filling it.
void applyGate(bool userPaused) { audioio::setMediaPaused(userPaused || buffering); }

bool isStream(const std::string& source) {
    return source.rfind("http://", 0) == 0 || source.rfind("https://", 0) == 0;
}

bool current(uint32_t generation) {
    const std::lock_guard lock(shared.mutex);
    return shared.generation == generation;
}

bool paused() {
    const std::lock_guard lock(shared.mutex);
    return shared.paused;
}

bool seekPending() {
    const std::lock_guard lock(shared.mutex);
    return shared.seekMs >= 0;
}

// Changes the status of the source `generation` plays, if it is still the one.
template <typename Change>
void update(uint32_t generation, Change change) {
    {
        const std::lock_guard lock(shared.mutex);
        if (shared.generation != generation) return;
        change(shared);
    }
    hal::wakeUi();
}

void fail(uint32_t generation, const char* reason) {
    ESP_LOGW(kTag, "%s", reason);
    update(generation, [](Shared& s) { s.status.state = State::Failed; });
}

// ---- Tags and duration of a file -------------------------------------------

uint32_t bigEndian(const uint8_t* bytes, int count, int bitsPerByte = 8) {
    uint32_t value = 0;
    for (int i = 0; i < count; ++i) value = value << bitsPerByte | bytes[i];
    return value;
}

void appendUtf8(std::string& out, uint32_t codePoint) {
    if (codePoint < 0x80) {
        out += char(codePoint);
    } else if (codePoint < 0x800) {
        out += char(0xC0 | codePoint >> 6);
        out += char(0x80 | (codePoint & 0x3F));
    } else if (codePoint < 0x10000) {
        out += char(0xE0 | codePoint >> 12);
        out += char(0x80 | ((codePoint >> 6) & 0x3F));
        out += char(0x80 | (codePoint & 0x3F));
    } else {
        out += char(0xF0 | codePoint >> 18);
        out += char(0x80 | ((codePoint >> 12) & 0x3F));
        out += char(0x80 | ((codePoint >> 6) & 0x3F));
        out += char(0x80 | (codePoint & 0x3F));
    }
}

bool validUtf8(const std::string& text) {
    for (size_t i = 0; i < text.size();) {
        const uint8_t lead = uint8_t(text[i]);
        const int extra = lead < 0x80 ? 0 : (lead >> 5) == 6 ? 1 : (lead >> 4) == 14 ? 2 : (lead >> 3) == 30 ? 3 : -1;
        if (extra < 0 || i + size_t(extra) >= text.size() + (extra == 0)) return false;
        for (int k = 1; k <= extra; ++k)
            if ((uint8_t(text[i + size_t(k)]) & 0xC0) != 0x80) return false;
        i += size_t(extra) + 1;
    }
    return true;
}

// The text of an ID3v2 text frame as UTF-8. Empty when it cannot be trusted.
std::string tagText(const uint8_t* data, size_t size) {
    if (size < 2) return {};
    const uint8_t encoding = data[0];
    ++data;
    --size;
    std::string text;
    if (encoding == 1 || encoding == 2) {  // UTF-16 with a byte order mark, UTF-16 big-endian
        bool big = encoding == 2;
        if (encoding == 1 && size >= 2) {
            big = data[0] == 0xFE;
            data += 2;
            size -= 2;
        }
        for (size_t i = 0; i + 1 < size; i += 2) {
            uint32_t unit = big ? uint32_t(data[i] << 8 | data[i + 1]) : uint32_t(data[i + 1] << 8 | data[i]);
            if (unit == 0) break;
            if (unit >= 0xD800 && unit < 0xE000) {
                // A high surrogate and its low one, or the text is not UTF-16.
                if (unit >= 0xDC00 || i + 3 >= size) return {};
                const uint32_t low = big ? uint32_t(data[i + 2] << 8 | data[i + 3]) : uint32_t(data[i + 3] << 8 | data[i + 2]);
                if (low < 0xDC00 || low >= 0xE000) return {};
                unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
                i += 2;
            }
            appendUtf8(text, unit);
        }
        return text;
    }
    text.assign(reinterpret_cast<const char*>(data), strnlen(reinterpret_cast<const char*>(data), size));
    // "Latin-1" frames of Chinese songs usually hold GBK, which cannot be told
    // apart from Latin-1; then the file name is the better title.
    return validUtf8(text) ? text : std::string();
}

struct FileInfo {
    long audioStart = 0;  // after the ID3v2 tag
    long audioBytes = 0;
    uint32_t durationMs = 0;  // from a Xing header; otherwise set once the bit rate is known
    std::string title;
    std::string artist;
};

void readTags(FILE* file, FileInfo& info) {
    uint8_t header[10];
    if (fread(header, 1, sizeof(header), file) != sizeof(header) || memcmp(header, "ID3", 3) != 0) return;
    const int version = header[3];
    const size_t tagBytes = bigEndian(header + 6, 4, 7);
    info.audioStart = long(sizeof(header) + tagBytes);
    if (version < 2 || version > 4 || tagBytes > kMaxTagBytes || (header[5] & 0x40)) return;
    uint8_t* const tag = static_cast<uint8_t*>(heap_caps_malloc(tagBytes, MALLOC_CAP_SPIRAM));
    if (!tag) return;
    if (fread(tag, 1, tagBytes, file) == tagBytes) {
        const size_t headerBytes = version == 2 ? 6 : 10;
        for (size_t at = 0; at + headerBytes <= tagBytes && tag[at] != 0;) {
            const size_t size = version == 2   ? bigEndian(tag + at + 3, 3)
                                : version == 3 ? bigEndian(tag + at + 4, 4)
                                               : bigEndian(tag + at + 4, 4, 7);
            const uint8_t* const body = tag + at + headerBytes;
            if (size > tagBytes - at - headerBytes) break;
            const auto is = [&](const char* v2, const char* v34) {
                return memcmp(tag + at, version == 2 ? v2 : v34, version == 2 ? 3 : 4) == 0;
            };
            if (is("TT2", "TIT2")) info.title = tagText(body, size);
            else if (is("TP1", "TPE1")) info.artist = tagText(body, size);
            at += headerBytes + size;
        }
    }
    heap_caps_free(tag);
}

// Reads the first frame's Xing or Info header, which variable bit rate files
// carry: the frame count gives the exact duration.
void readXing(FILE* file, FileInfo& info) {
    uint8_t frame[200];
    if (fseek(file, info.audioStart, SEEK_SET) != 0 || fread(frame, 1, sizeof(frame), file) != sizeof(frame)) return;
    if (frame[0] != 0xFF || (frame[1] & 0xE0) != 0xE0) return;
    const int version = (frame[1] >> 3) & 3;  // 3: MPEG-1, 2: MPEG-2, 0: MPEG-2.5
    const bool mono = (frame[3] >> 6) == 3;
    static constexpr uint32_t kRates[4][3] = {{11025, 12000, 8000}, {0, 0, 0}, {22050, 24000, 16000}, {44100, 48000, 32000}};
    const int rateIndex = (frame[2] >> 2) & 3;
    if (version == 1 || rateIndex == 3) return;
    const size_t at = 4 + (version == 3 ? (mono ? 17 : 32) : (mono ? 9 : 17));
    if (memcmp(frame + at, "Xing", 4) != 0 && memcmp(frame + at, "Info", 4) != 0) return;
    if (!(frame[at + 7] & 1)) return;  // no frame count
    const uint64_t frames = bigEndian(frame + at + 8, 4);
    const uint32_t samplesPerFrame = version == 3 ? 1152 : 576;
    info.durationMs = uint32_t(frames * samplesPerFrame * 1000 / kRates[version][rateIndex]);
}

// ---- Input ------------------------------------------------------------------

constexpr int kAgain = -2;  // nothing yet; ask again
constexpr int kFailed = -1;
constexpr int kEnd = -3;    // the whole body has been read

enum class Format : uint8_t { Mp3, Aac, Ts };

// What a response holds, by its Content-Type; `otherwise` when it does not say.
Format formatOf(const std::string& contentType, Format otherwise) {
    const auto is = [&](const char* type) { return strncasecmp(contentType.c_str(), type, strlen(type)) == 0; };
    if (is("audio/mpeg") || is("audio/mp3")) return Format::Mp3;
    if (is("audio/aac") || is("audio/aacp") || is("audio/x-aac")) return Format::Aac;
    if (is("video/mp2t")) return Format::Ts;
    return otherwise;
}

// An HTTP response, with a station's "now playing" texts taken out of it.
class Stream {
public:
    ~Stream() {
        if (client_) esp_http_client_cleanup(client_);
    }

    // Returns null on success, otherwise what went wrong.
    const char* open(const std::string& url, uint32_t generation) {
        generation_ = generation;
        url_ = url;
        const std::string agent = std::string(hal::sys::model()) + "/" + hal::sys::version();
        esp_http_client_config_t config = {};
        config.url = url.c_str();
        config.user_agent = agent.c_str();
        config.timeout_ms = kConnectTimeoutMs;
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.buffer_size = int(kInputBytes);
        config.buffer_size_tx = 2048;
        config.event_handler = onEvent;
        config.user_data = this;
        client_ = esp_http_client_init(&config);
        if (!client_) return "no memory for the connection";
        esp_http_client_set_header(client_, "Icy-MetaData", "1");
        for (int hop = 0;; ++hop) {
            metadataEvery_ = 0;
            contentType_.clear();
            location_.clear();
            if (esp_http_client_open(client_, 0) != ESP_OK) return "cannot connect";
            const int64_t length = esp_http_client_fetch_headers(client_);
            const int status = esp_http_client_get_status_code(client_);
            if (length >= 0 && status == 200) break;
            if (hop == kMaxRedirects || status < 300 || status >= 400 || !current(generation) ||
                esp_http_client_set_redirection(client_) != ESP_OK) {
                return "the station did not answer with audio";
            }
            // esp_http_client_get_url() would drop the query string.
            url_ = core::hls::resolve(url_, location_);
            esp_http_client_close(client_);
        }
        esp_http_client_set_timeout_ms(client_, kReadTimeoutMs);
        untilMetadata_ = metadataEvery_;
        return nullptr;
    }

    // After open(): the Content-Type, and the URL after redirects.
    const std::string& contentType() const { return contentType_; }
    const std::string& url() const { return url_; }

    int read(uint8_t* buffer, size_t capacity) {
        const int count = esp_http_client_read(client_, reinterpret_cast<char*>(buffer), int(capacity));
        if (count == -ESP_ERR_HTTP_EAGAIN) return kAgain;
        if (count == 0 && esp_http_client_is_complete_data_received(client_)) return kEnd;
        if (count <= 0) return kFailed;
        if (metadataEvery_ == 0) return count;
        // Every metadataEvery_ bytes of sound: a length byte (in units of 16) and that much text.
        size_t kept = 0;
        for (size_t i = 0; i < size_t(count);) {
            if (metadataLeft_ > 0) {
                const size_t take = std::min(metadataLeft_, size_t(count) - i);
                metadata_.append(reinterpret_cast<const char*>(buffer + i), take);
                metadataLeft_ -= take;
                i += take;
                if (metadataLeft_ == 0) publishTitle();
            } else if (untilMetadata_ == 0) {
                metadataLeft_ = size_t(buffer[i++]) * 16;
                metadata_.clear();
                untilMetadata_ = metadataEvery_;
            } else {
                const size_t take = std::min(untilMetadata_, size_t(count) - i);
                memmove(buffer + kept, buffer + i, take);
                kept += take;
                i += take;
                untilMetadata_ -= take;
            }
        }
        return kept > 0 ? int(kept) : kAgain;
    }

private:
    static esp_err_t onEvent(esp_http_client_event_t* event) {
        if (event->event_id != HTTP_EVENT_ON_HEADER) return ESP_OK;
        Stream* const self = static_cast<Stream*>(event->user_data);
        if (strcasecmp(event->header_key, "icy-metaint") == 0) {
            self->metadataEvery_ = size_t(strtoul(event->header_value, nullptr, 10));
        } else if (strcasecmp(event->header_key, "content-type") == 0) {
            self->contentType_ = event->header_value;
        } else if (strcasecmp(event->header_key, "location") == 0) {
            self->location_ = event->header_value;
        }
        return ESP_OK;
    }

    // "StreamTitle='Artist - Title';StreamUrl='...';"
    void publishTitle() {
        static constexpr char kKey[] = "StreamTitle='";
        const size_t start = metadata_.find(kKey);
        if (start == std::string::npos) return;
        const size_t from = start + sizeof(kKey) - 1;
        const size_t end = metadata_.find("';", from);
        std::string title = metadata_.substr(from, end == std::string::npos ? end : end - from);
        // Some stations (AsiaFM) send UTF-8 encoded twice.
        title = validUtf8(title) ? core::utf8::repairDoubleEncoding(title) : std::string();
        update(generation_, [&](Shared& s) { s.status.title = title; });
    }

    esp_http_client_handle_t client_ = nullptr;
    uint32_t generation_ = 0;
    size_t metadataEvery_ = 0;
    size_t untilMetadata_ = 0;
    size_t metadataLeft_ = 0;
    std::string metadata_;
    std::string contentType_;
    std::string location_;
    std::string url_;
};

// ---- Decoding ---------------------------------------------------------------

enum class Outcome : uint8_t { Continue, Interrupted, Failed };

// MP3, AAC or MPEG-TS in, 48 kHz mono out into the mixer's queue.
class Decoder {
public:
    Decoder() : carry_(static_cast<uint8_t*>(heap_caps_malloc(kCarryBytes, MALLOC_CAP_SPIRAM))) { grow(kPcmSamples); }
    ~Decoder() {
        close();
        heap_caps_free(pcm_);
        heap_caps_free(converted_);
        heap_caps_free(carry_);
    }

    bool open(Format format = Format::Mp3) {
        close();
        esp_audio_simple_dec_cfg_t config = {};
        // HE-AAC (AAC+), which many stations send, needs its decoder asked for.
        esp_aac_dec_cfg_t aac = {};
        aac.aac_plus_enable = true;
        esp_ts_dec_cfg_t ts = {};
        ts.aac_plus_enable = true;
        switch (format) {
        case Format::Mp3: config.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3; break;
        case Format::Aac:
            config.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_AAC;
            config.dec_cfg = &aac;
            config.cfg_size = sizeof(aac);
            break;
        case Format::Ts:
            config.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_TS;
            config.dec_cfg = &ts;
            config.cfg_size = sizeof(ts);
            break;
        }
        format_ = format;
        return pcm_ && carry_ && esp_audio_simple_dec_open(&config, &decoder_) == ESP_AUDIO_ERR_OK;
    }

    bool isOpen(Format format) const { return decoder_ && format_ == format; }

    uint32_t bitrate() const { return bitrate_; }

    // Decodes `length` bytes (at most kInputBytes) and queues the sound.
    // `interrupted` is asked while the queue is full.
    template <typename Interrupted>
    Outcome feed(uint8_t* data, size_t length, bool last, uint32_t generation, Interrupted interrupted) {
        if (!decoder_ || length > kInputBytes) return Outcome::Failed;
        if (carried_ > 0) {
            memcpy(carry_ + carried_, data, length);
            data = carry_;
            length += carried_;
            carried_ = 0;
        }
        esp_audio_simple_dec_raw_t raw = {};
        raw.buffer = data;
        raw.len = uint32_t(length);
        raw.eos = last;
        while (raw.len > 0) {
            esp_audio_simple_dec_out_t out = {};
            out.buffer = reinterpret_cast<uint8_t*>(pcm_);
            out.len = uint32_t(pcmCapacity_ * sizeof(int16_t));
            const esp_audio_err_t result = esp_audio_simple_dec_process(decoder_, &raw, &out);
            if (result == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH && out.needed_size > out.len) {
                // Nothing was taken; the frame is decoded again into the larger buffer.
                if (!grow((out.needed_size + 1) / sizeof(int16_t))) return Outcome::Failed;
                continue;
            }
            if (result == ESP_AUDIO_ERR_OK && raw.consumed == 0 && out.decoded_size == 0) {
                // The TS parser takes whole packets only: the rest waits for
                // the next bytes. More than a read's worth means it is stuck.
                if (last) break;
                if (raw.len > kInputBytes) return Outcome::Failed;
                memmove(carry_, raw.buffer, raw.len);
                carried_ = raw.len;
                break;
            }
            if (result != ESP_AUDIO_ERR_OK || raw.consumed > raw.len) return Outcome::Failed;
            raw.buffer += raw.consumed;
            raw.len -= raw.consumed;
            if (out.decoded_size == 0) continue;
            esp_audio_simple_dec_info_t info = {};
            if (esp_audio_simple_dec_get_info(decoder_, &info) != ESP_AUDIO_ERR_OK || info.bits_per_sample != 16 ||
                info.channel < 1 || info.channel > 2 || !setRate(info.sample_rate)) {
                return Outcome::Failed;
            }
            // The MP3 decoder reports kilobits, though its header promises bits per second.
            bitrate_ = info.bitrate < 1000 ? info.bitrate * 1000 : info.bitrate;
            size_t frames = out.decoded_size / (sizeof(int16_t) * info.channel);
            if (info.channel == 2) {
                for (size_t i = 0; i < frames; ++i) pcm_[i] = int16_t((int(pcm_[2 * i]) + pcm_[2 * i + 1]) / 2);
            }
            const int16_t* samples = pcm_;
            if (converter_) {
                uint32_t produced = convertedCapacity_;
                if (esp_ae_rate_cvt_process(converter_, pcm_, uint32_t(frames), converted_, &produced) != ESP_AE_ERR_OK) {
                    return Outcome::Failed;
                }
                samples = converted_;
                frames = produced;
            }
            while (frames > 0) {
                size_t queued = 0;
                bool nowPlaying = false;
                {
                    // Under the lock, so nothing of a replaced source is queued after play() or stop().
                    const std::lock_guard lock(shared.mutex);
                    if (shared.generation != generation) return Outcome::Interrupted;
                    queued = audioio::media().write(samples, frames);
                    queuedSamples += queued;
                    if (queued > 0 && buffering && audioio::media().size() >= kPrebufferSamples) {
                        buffering = false;
                        applyGate(shared.paused);
                    }
                    if (queued > 0 && !buffering && !shared.started) {
                        shared.started = true;
                        nowPlaying = shared.status.state == State::Loading;
                        if (nowPlaying) shared.status.state = State::Playing;
                    }
                }
                samples += queued;
                frames -= queued;
                if (queued > 0) audioio::kick();
                if (nowPlaying) hal::wakeUi();
                if (frames == 0) break;
                if (interrupted()) return Outcome::Interrupted;
                vTaskDelay(pdMS_TO_TICKS(10));
            }
        }
        return Outcome::Continue;
    }

private:
    bool grow(size_t samples) {
        int16_t* const pcm = static_cast<int16_t*>(heap_caps_malloc(samples * sizeof(int16_t), MALLOC_CAP_SPIRAM));
        if (!pcm) return false;
        heap_caps_free(pcm_);
        pcm_ = pcm;
        pcmCapacity_ = samples;
        rate_ = 0;  // the converter's output is sized for the input: set up again
        return true;
    }

    void close() {
        carried_ = 0;
        if (decoder_) esp_audio_simple_dec_close(decoder_);
        if (converter_) esp_ae_rate_cvt_close(converter_);
        decoder_ = nullptr;
        converter_ = nullptr;
        rate_ = 0;
    }

    bool setRate(uint32_t rate) {
        if (rate == rate_) return true;
        if (converter_) esp_ae_rate_cvt_close(converter_);
        converter_ = nullptr;
        rate_ = rate;
        if (rate == uint32_t(audioio::kOutputRate)) return true;
        esp_ae_rate_cvt_cfg_t config = {};
        config.src_rate = rate;
        config.dest_rate = audioio::kOutputRate;
        config.channel = 1;
        config.bits_per_sample = 16;
        config.complexity = 2;
        config.perf_type = ESP_AE_RATE_CVT_PERF_TYPE_SPEED;
        uint32_t most = 0;
        if (esp_ae_rate_cvt_open(&config, &converter_) != ESP_AE_ERR_OK ||
            esp_ae_rate_cvt_get_max_out_sample_num(converter_, uint32_t(pcmCapacity_), &most) != ESP_AE_ERR_OK) {
            return false;
        }
        if (most > convertedCapacity_) {
            heap_caps_free(converted_);
            converted_ = static_cast<int16_t*>(heap_caps_malloc(most * sizeof(int16_t), MALLOC_CAP_SPIRAM));
            convertedCapacity_ = converted_ ? most : 0;
        }
        return converted_ != nullptr;
    }

    esp_audio_simple_dec_handle_t decoder_ = nullptr;
    esp_ae_rate_cvt_handle_t converter_ = nullptr;
    uint32_t rate_ = 0;
    uint32_t bitrate_ = 0;
    Format format_ = Format::Mp3;
    int16_t* pcm_ = nullptr;
    size_t pcmCapacity_ = 0;
    int16_t* converted_ = nullptr;
    uint32_t convertedCapacity_ = 0;
    // Input the parser left for later, then the next read appended to it.
    static constexpr size_t kCarryBytes = 2 * kInputBytes;
    uint8_t* carry_;
    size_t carried_ = 0;
};

// Drops what is queued and restarts the position count at `positionMs`. Call
// with shared.mutex held.
void restartPosition(uint32_t positionMs) {
    audioio::media().clear();
    positionBaseMs = positionMs;
    queuedSamples = 0;
}

void playFile(const std::string& source, uint32_t generation, uint8_t* input) {
    hal::fs::mountSd();
    FILE* const file = fopen(hal::fs::path(source).c_str(), "rb");
    if (!file) return fail(generation, "cannot open the file");
    FileInfo info;
    readTags(file, info);
    fseek(file, 0, SEEK_END);
    info.audioBytes = ftell(file) - info.audioStart;
    readXing(file, info);
    fseek(file, info.audioStart, SEEK_SET);
    update(generation, [&](Shared& s) {
        s.status.title = info.title;
        s.status.artist = info.artist;
        s.status.durationMs = info.durationMs;
    });

    Decoder decoder;
    bool decoded = false;
    Outcome outcome = decoder.open() ? Outcome::Continue : Outcome::Failed;
    while (outcome != Outcome::Failed && current(generation)) {
        int64_t seekMs = -1;
        {
            const std::lock_guard lock(shared.mutex);
            std::swap(seekMs, shared.seekMs);
        }
        if (seekMs >= 0) {
            const uint32_t duration = info.durationMs;
            const uint32_t target = duration ? uint32_t(std::min<int64_t>(seekMs, duration)) : 0;
            const long offset = duration ? long(int64_t(info.audioBytes) * target / duration) : 0;
            if (fseek(file, info.audioStart + offset, SEEK_SET) != 0 || !decoder.open()) outcome = Outcome::Failed;
            const std::lock_guard lock(shared.mutex);
            if (shared.generation == generation) restartPosition(target);
            continue;
        }
        const size_t count = fread(input, 1, kInputBytes, file);
        if (count == 0) {
            if (ferror(file) || !decoded) outcome = Outcome::Failed;
            break;
        }
        outcome = decoder.feed(input, count, feof(file), generation,
                               [&] { return !current(generation) || seekPending(); });
        if (outcome == Outcome::Continue && !decoded && decoder.bitrate() > 0) {
            decoded = true;
            if (info.durationMs == 0) {
                // Constant bit rate: the size tells the length.
                info.durationMs = uint32_t(int64_t(info.audioBytes) * 8000 / decoder.bitrate());
                update(generation, [&](Shared& s) { s.status.durationMs = info.durationMs; });
            }
        }
        if (outcome == Outcome::Interrupted) outcome = Outcome::Continue;  // a seek or a new source: the loop looks
    }
    fclose(file);
    if (outcome == Outcome::Failed) return fail(generation, "the file is not playable MP3");
    // The end of the file is queued; the song ends when the mixer has played it.
    while (current(generation) && !seekPending() && audioio::media().size() > 0) vTaskDelay(pdMS_TO_TICKS(20));
    if (seekPending() && current(generation)) return playFile(source, generation, input);
    update(generation, [](Shared& s) { s.status.state = State::Ended; });
}

// Marks the station as filling when the queue has run dry. Call after a read,
// which is where it runs dry: before one, the queue has just been written to
// and is never seen empty.
void noteDry() {
    if (!buffering && audioio::media().size() == 0) {
        buffering = true;
        applyGate(false);
    }
}

// Plays `stream` until its body ends (`ended`), the source is replaced or
// paused (null), or it fails (the reason).
const char* pump(Stream& stream, Decoder& decoder, uint32_t generation, uint8_t* input, bool& ended) {
    ended = false;
    uint32_t lastData = hal::millis();
    while (current(generation) && !paused()) {
        const int count = stream.read(input, kStreamReadBytes);
        noteDry();
        if (count == kEnd) {
            ended = true;
            return nullptr;
        }
        if (count == kAgain) {
            if (hal::millis() - lastData > uint32_t(kStallMs)) return "the stream stalled";
            continue;
        }
        if (count == kFailed) return "the connection was lost";
        lastData = hal::millis();
        const Outcome outcome = decoder.feed(input, size_t(count), false, generation,
                                             [&] { return !current(generation) || paused(); });
        if (outcome == Outcome::Failed) return "the stream cannot be decoded";
        if (outcome == Outcome::Interrupted) return nullptr;
    }
    return nullptr;
}

// A station that sends one endless response (Icecast, SHOUTcast).
const char* playContinuous(const std::string& source, uint32_t generation, uint8_t* input) {
    Stream stream;
    if (const char* error = stream.open(source, generation)) return error;
    Decoder decoder;
    if (!decoder.open(formatOf(stream.contentType(), Format::Mp3))) return "no decoder";
    bool ended = false;
    const char* error = pump(stream, decoder, generation, input, ended);
    return ended ? "the connection was lost" : error;  // a live stream has no end
}

// Reads a whole playlist into `text`; the URL it came from after redirects
// goes to `url`.
const char* fetchPlaylist(std::string& url, uint32_t generation, uint8_t* input, std::string& text) {
    Stream stream;
    if (const char* error = stream.open(url, generation)) return error;
    url = stream.url();
    text.clear();
    for (const uint32_t start = hal::millis(); current(generation);) {
        const int count = stream.read(input, kInputBytes);
        if (count == kEnd) return nullptr;
        if (count == kFailed) return "the playlist was cut off";
        if (count > 0) text.append(reinterpret_cast<const char*>(input), size_t(count));
        if (text.size() > kMaxPlaylistBytes) return "the playlist is too large";
        if (hal::millis() - start > uint32_t(kStallMs)) return "the playlist stalled";
    }
    return nullptr;
}

// Waits up to `ms` while the source stays current and unpaused.
void waitFor(uint32_t generation, uint32_t ms) {
    for (const uint32_t since = hal::millis(); current(generation) && !paused() && hal::millis() - since < ms;) {
        noteDry();
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
    }
}

// An HLS station: its playlist is read again and again, and each new segment
// is fetched and played in turn. `next` is the sequence number of the segment
// to play next, kept across reconnections: one that broke off is played again
// from its start, and the station goes on from there instead of from its newest.
const char* playSegmented(const std::string& source, uint32_t generation, uint8_t* input, int64_t& next) {
    std::string url = source;
    Decoder decoder;
    uint32_t lastNew = hal::millis();  // when a segment last appeared
    for (int variants = 0; current(generation) && !paused();) {
        std::string text;
        const uint32_t loaded = hal::millis();
        if (const char* error = fetchPlaylist(url, generation, input, text)) return error;
        if (!current(generation)) return nullptr;
        core::hls::Playlist list;
        if (!core::hls::parse(text, url, list)) return "the playlist cannot be played";
        if (!list.variant.empty()) {
            if (++variants > 2) return "the playlist names only playlists";
            url = list.variant;
            continue;
        }
        const int64_t first = list.firstSequence;
        const int64_t newest = first + int64_t(list.segments.size()) - 1;
        // A first start, a station that started its numbering over, or one
        // fallen so far behind that its segments are gone: join near the newest.
        // A few segments short of `next` is a CDN node that lags the last one:
        // wait for it instead of playing again what was heard.
        if (next < first || next > newest + kHlsLeadSegments) {
            next = std::max(first, newest - (kHlsLeadSegments - 1));
        }
        const bool fresh = next <= newest;
        if (!fresh && hal::millis() - lastNew > kHlsStallTargets * list.targetMs) return "the stream stalled";
        for (; next <= newest && current(generation) && !paused(); ++next) {
            Stream stream;
            if (const char* error = stream.open(list.segments[size_t(next - first)], generation)) return error;
            const Format format = formatOf(stream.contentType(), Format::Ts);
            // One decoder across segments: they continue one another.
            if (!decoder.isOpen(format) && !decoder.open(format)) return "no decoder";
            bool ended = false;
            if (const char* error = pump(stream, decoder, generation, input, ended)) return error;
            if (!ended) return nullptr;
        }
        // Counted from the end of the segments just played, which took as long as they last.
        if (fresh) lastNew = hal::millis();
        // RFC 8216 6.3.4: reload after the target duration, or half of it when
        // the playlist had nothing new, counted from the last load.
        const uint32_t wait = fresh ? list.targetMs : list.targetMs / 2;
        const uint32_t spent = hal::millis() - loaded;
        if (spent < wait) waitFor(generation, wait - spent);
    }
    return nullptr;
}

void playStream(const std::string& source, uint32_t generation, uint8_t* input) {
    const bool segmented = core::hls::isPlaylist(source);
    int64_t next = -1;  // HLS: the segment to play next
    for (int attempt = 1; current(generation); ++attempt) {
        // A paused station is left; live radio has nothing to resume from.
        if (paused()) next = -1;
        while (paused() && current(generation)) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
        if (!current(generation)) return;
        const auto online = [] { return hal::wifi::status().state == hal::wifi::State::Connected; };
        for (const uint32_t since = hal::millis();
             !online() && current(generation) && hal::millis() - since < kOfflineWaitMs;) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(250));
        }
        if (!current(generation)) return;
        const char* error = online() ? nullptr : "offline";
        uint32_t playedMs = 0;
        if (!error) {
            hal::sys::holdAwake(true);  // between packets too: sleep would stall the stream
            board::wifiPowerSave(false);
            const uint32_t opened = hal::millis();
            error = segmented ? playSegmented(source, generation, input, next)
                              : playContinuous(source, generation, input);
            playedMs = hal::millis() - opened;
            board::wifiPowerSave(true);
            hal::sys::holdAwake(false);
        }
        buffering = false;
        applyGate(paused());
        if (!error) {
            // Paused: what is queued is stale by the time the station resumes.
            const std::lock_guard lock(shared.mutex);
            if (shared.generation == generation) restartPosition(0);
            attempt = 0;
            continue;
        }
        ESP_LOGW(kTag, "stream: %s", error);
        // A station that played for a while and dropped gets a fresh set of attempts.
        if (playedMs > 30000) attempt = 1;
        if (attempt >= kStreamAttempts) return fail(generation, "the station cannot be played");
        // What is queued plays on while the station reconnects; status() reports
        // Loading once it has run out.
        vTaskDelay(pdMS_TO_TICKS(500 * attempt));
    }
}

void player(void*) {
    esp_mp3_dec_register();
    esp_aac_dec_register();
    esp_ts_dec_register();
    uint8_t* const input = static_cast<uint8_t*>(heap_caps_malloc(kInputBytes, MALLOC_CAP_SPIRAM));
    configASSERT(input);
    uint32_t played = 0;
    for (;;) {
        std::string source;
        uint32_t generation;
        {
            const std::lock_guard lock(shared.mutex);
            source = shared.source;
            generation = shared.generation;
        }
        if (source.empty() || generation == played) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        played = generation;
        if (isStream(source)) playStream(source, generation, input);
        else playFile(source, generation, input);
    }
}

void wake() {
    if (task) xTaskNotifyGive(task);
    hal::wakeUi();
}

}  // namespace

namespace board {

void mediaInit() {
    // The stack is in PSRAM: the player reads the card and the network, never the flash.
    const BaseType_t ok =
        xTaskCreatePinnedToCoreWithCaps(player, "media", 16 * 1024, nullptr, 4, &task, 1, MALLOC_CAP_SPIRAM);
    configASSERT(ok == pdPASS);
}

}  // namespace board

namespace hal::media {

void play(const std::string& source) {
    {
        const std::lock_guard lock(shared.mutex);
        shared.source = source;
        ++shared.generation;
        shared.paused = false;
        shared.started = false;
        shared.seekMs = -1;
        shared.status = Status{};
        shared.status.state = State::Loading;
        restartPosition(0);
        applyGate(false);
    }
    wake();
}

void pause() {
    {
        const std::lock_guard lock(shared.mutex);
        if (shared.status.state != State::Loading && shared.status.state != State::Playing) return;
        shared.paused = true;
        shared.status.state = State::Paused;
        applyGate(true);
    }
    wake();
}

void resume() {
    {
        const std::lock_guard lock(shared.mutex);
        if (shared.status.state != State::Paused) return;
        shared.paused = false;
        // A station starts over; a file goes on with what is already queued.
        if (isStream(shared.source)) shared.started = false;
        shared.status.state = shared.started ? State::Playing : State::Loading;
        applyGate(false);
    }
    wake();
}

void stop() {
    {
        const std::lock_guard lock(shared.mutex);
        shared.source.clear();
        ++shared.generation;
        shared.paused = false;
        shared.seekMs = -1;
        shared.status = Status{};
        restartPosition(0);
        applyGate(false);
    }
    wake();
}

void seek(uint32_t positionMs) {
    {
        const std::lock_guard lock(shared.mutex);
        const State state = shared.status.state;
        if (isStream(shared.source) || (state != State::Playing && state != State::Paused && state != State::Loading)) {
            return;
        }
        shared.seekMs = positionMs;
    }
    wake();
}

Status status() {
    Status status;
    bool stream;
    {
        const std::lock_guard lock(shared.mutex);
        status = shared.status;
        stream = isStream(shared.source);
    }
    // A station is heard only while sound is queued and the gate is open.
    if (stream && status.state == State::Playing && (buffering || audioio::media().size() == 0)) {
        status.state = State::Loading;
    }
    if (status.state == State::Stopped || status.state == State::Failed) return status;
    const uint64_t queued = queuedSamples;
    const uint64_t waiting = audioio::media().size();
    const uint64_t played = queued > waiting ? queued - waiting : 0;
    status.positionMs = positionBaseMs + uint32_t(played * 1000 / audioio::kOutputRate);
    if (status.durationMs != 0) status.positionMs = std::min(status.positionMs, status.durationMs);
    if (status.state == State::Ended && status.durationMs != 0) status.positionMs = status.durationMs;
    return status;
}

}  // namespace hal::media
