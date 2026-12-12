// The voice path: wake word on the microphone, and a conversation's Opus in
// both directions.
//
// Two tasks, both with their stacks in PSRAM (Opus and the wake-word network
// need tens of kilobytes, and neither task touches the flash):
//   "voice"   takes the 16 kHz microphone signal and the speaker's loopback
//             from the audio engine and either encodes the microphone for a
//             conversation's uplink or, while there is no uplink, runs the wake
//             word on them (ESP-SR's front end: echo canceller, then the
//             wake-word network);
//   "speech"  decodes the assistant's packets, brings them to 48 kHz and
//             queues them for the mixer.
// The echo canceller lets the wake word through music, the assistant's own
// speech and other sound from the speaker, so the user can talk over a reply.
// A conversation's uplink is the plain microphone: the assistant service keeps
// it off while the assistant speaks.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>
#include <string>

#include "esp_ae_rate_cvt.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_opus_dec.h"
#include "esp_opus_enc.h"
#include "esp_afe_config.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "model_path.h"

#include "hal/audio.h"
#include "hal/hal.h"
#include "platform/esp32/audio_io.h"
#include "platform/esp32/board.h"

namespace {

const char* const kTag = "voice";

constexpr int kFrameMs = 60;
constexpr size_t kFrameSamples = audioio::kMicRate * kFrameMs / 1000;
constexpr size_t kMaxPacketBytes = 1500;
// Encoded frames wait here for the assistant service; when it falls behind,
// the oldest speech is dropped.
constexpr size_t kMaxUplinkFrames = 20;
// About a second of the assistant's speech; beyond it playFrame() refuses and
// the service keeps the rest.
constexpr size_t kMaxDownlinkFrames = 16;
constexpr size_t kMaxOutputSamples = audioio::kOutputRate * kFrameMs / 1000;
// What is still in the port's buffers after the queue ran empty.
constexpr uint32_t kOutputLatencyMs = 60;
// Root mean square levels shown as full scale in the UI.
constexpr float kMicFullScale = 6000.0f;
constexpr float kSpeechFullScale = 8000.0f;
// A fetch answers as soon as its feed is processed; this only bounds a fault.
constexpr uint32_t kFetchWaitMs = 100;

std::mutex mutex;  // everything below up to the codecs
bool wakeEnabled;
bool wakeUnavailable;  // no usable model: detection stays off
bool sessionOpen;
bool capturing;
std::deque<std::string> uplink;
std::deque<std::string> downlink;
uint32_t playGeneration;  // bumped by a flush: queued sound of an older one is dropped
bool decoding;

std::mutex codecMutex;  // the encoder, the decoder and the converter
void* encoder;
void* decoder;
esp_ae_rate_cvt_handle_t converter;

std::atomic<bool> wakeEvent{false};
std::atomic<float> micLevel{0.0f};
std::atomic<float> speechLevel{0.0f};
std::atomic<uint32_t> lastSpeechMs{0};
TaskHandle_t voiceTask;
TaskHandle_t speechTask;

float level(const int16_t* samples, size_t count, float fullScale) {
    if (count == 0) return 0.0f;
    float sum = 0.0f;
    for (size_t i = 0; i < count; ++i) sum += float(samples[i]) * float(samples[i]);
    return std::min(1.0f, sqrtf(sum / float(count)) / fullScale);
}

srmodel_list_t* models;  // the `model` partition, mapped at start-up

// The wake word: ESP-SR's front end with the echo canceller and the wake-word
// network, created on first use. It takes the engine's pairs as they are.
struct WakeWord {
    const esp_afe_sr_iface_t* interface = nullptr;
    esp_afe_sr_data_t* afe = nullptr;
    size_t chunk = 0;  // samples a channel per feed
    bool cancelling = true;  // the echo canceller runs

    bool load() {
        if (!models || models->num == 0 || !esp_srmodel_filter(models, ESP_WN_PREFIX, nullptr)) {
            ESP_LOGW(kTag, "no wake-word model in the model partition");
            return false;
        }
        afe_config_t* config = afe_config_init("MR", models, AFE_TYPE_SR, AFE_MODE_LOW_COST);
        if (!config) return false;
        config->aec_init = true;
        config->aec_mode = AEC_MODE_SR_LOW_COST;
        config->se_init = false;  // one microphone
        config->ns_init = false;
        config->vad_init = false;
        config->agc_init = false;
        config->wakenet_init = true;
        config->wakenet_mode = DET_MODE_95;
        config->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
        interface = esp_afe_handle_from_config(config);
        afe = interface ? interface->create_from_config(config) : nullptr;
        const char* const name = config->wakenet_model_name;
        if (afe) {
            chunk = size_t(interface->get_feed_chunksize(afe));
            ESP_LOGI(kTag, "wake word %s, %u samples a step", name ? name : "?", unsigned(chunk));
        }
        afe_config_free(config);
        if (!afe) {
            ESP_LOGW(kTag, "the wake word's front end does not start");
            return false;
        }
        // One fetch for each feed, as detect() does.
        return chunk > 0 && chunk <= kFrameSamples && interface->get_feed_channel_num(afe) == 2 &&
               size_t(interface->get_fetch_chunksize(afe)) == chunk;
    }

    // Takes `chunk` pairs; true when they complete the wake word.
    bool detect(const int16_t* pairs) {
        // With the speaker off there is no echo, and the canceller would take
        // most of the time this costs (measured: 15 % of a core instead of 3.5).
        // The amplifier comes on ahead of the sound by more than one feed.
        if (audioio::sounding() != cancelling) {
            cancelling = !cancelling;
            if (cancelling) interface->enable_aec(afe);
            else interface->disable_aec(afe);
        }
        interface->feed(afe, pairs);
        const afe_fetch_result_t* result = interface->fetch_with_delay(afe, pdMS_TO_TICKS(kFetchWaitMs));
        return result && result->ret_value != ESP_FAIL && result->wakeup_state == WAKENET_DETECTED;
    }
};

void encode(const int16_t* frame) {
    static uint8_t* const packet = static_cast<uint8_t*>(heap_caps_malloc(kMaxPacketBytes, MALLOC_CAP_SPIRAM));
    esp_audio_enc_in_frame_t in = {};
    in.buffer = reinterpret_cast<uint8_t*>(const_cast<int16_t*>(frame));
    in.len = kFrameSamples * sizeof(int16_t);
    esp_audio_enc_out_frame_t out = {};
    out.buffer = packet;
    out.len = kMaxPacketBytes;
    {
        const std::lock_guard lock(codecMutex);
        if (!encoder || esp_opus_enc_process(encoder, &in, &out) != ESP_AUDIO_ERR_OK || out.encoded_bytes == 0) return;
    }
    const std::lock_guard lock(mutex);
    if (!capturing) return;
    if (uplink.size() == kMaxUplinkFrames) uplink.pop_front();
    uplink.emplace_back(reinterpret_cast<const char*>(packet), out.encoded_bytes);
}

// What the voice task does with the microphone.
enum class Use : uint8_t {
    Off,
    Wake,    // the wake word
    Encode,  // a conversation's uplink
    Drop,    // a conversation without uplink or wake word: keep it on, so it has
             // settled when the uplink reopens
};

void voice(void*) {
    EXT_RAM_BSS_ATTR static int16_t pairs[kFrameSamples * 2];
    EXT_RAM_BSS_ATTR static int16_t frame[kFrameSamples];
    WakeWord wakeWord;
    size_t have = 0;  // pairs
    Use last = Use::Off;
    for (;;) {
        Use use;
        {
            const std::lock_guard lock(mutex);
            if (sessionOpen && capturing) use = Use::Encode;
            else if (wakeEnabled && !wakeUnavailable) use = Use::Wake;
            else use = sessionOpen ? Use::Drop : Use::Off;
        }
        if (use == Use::Off) {
            audioio::setCapture(false);
            micLevel = 0.0f;
            last = use;
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        if (use == Use::Wake && !wakeWord.afe && !wakeWord.load()) {
            const std::lock_guard lock(mutex);
            wakeUnavailable = true;
            continue;
        }
        if (use != last) {
            have = 0;  // the uses take different amounts
            // What the front end holds is from before: an uplink, or silence.
            if (use == Use::Wake) wakeWord.interface->reset_buffer(wakeWord.afe);
        }
        last = use;
        audioio::setCapture(true);
        const size_t want = use == Use::Wake ? wakeWord.chunk : kFrameSamples;
        have += audioio::mic().read(pairs + have * 2, (want - have) * 2) / 2;
        if (have < want) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        have = 0;
        if (use == Use::Wake) {
            micLevel = 0.0f;
            if (wakeWord.detect(pairs)) {
                ESP_LOGI(kTag, "wake word");
                wakeEvent = true;
                hal::wakeUi();
            }
        } else if (use == Use::Encode) {
            for (size_t i = 0; i < kFrameSamples; ++i) frame[i] = pairs[i * 2];
            micLevel = level(frame, kFrameSamples, kMicFullScale);
            encode(frame);
        } else {
            micLevel = 0.0f;
        }
        // With a backlog (a flash write holds this core up for long stretches
        // during an update) the queue never runs empty; the idle task must
        // still get its turn, or the watchdog restarts the device.
        vTaskDelay(1);
    }
}

// Decodes one packet to 48 kHz. Returns the number of samples in `out`.
size_t decode(const std::string& packet, int16_t* out) {
    static int16_t* const pcm = static_cast<int16_t*>(heap_caps_malloc(kMaxOutputSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM));
    esp_audio_dec_in_raw_t raw = {};
    raw.buffer = reinterpret_cast<uint8_t*>(const_cast<char*>(packet.data()));
    raw.len = uint32_t(packet.size());
    esp_audio_dec_out_frame_t decoded = {};
    decoded.buffer = reinterpret_cast<uint8_t*>(converter ? pcm : out);
    decoded.len = kMaxOutputSamples * sizeof(int16_t);
    esp_audio_dec_info_t info = {};
    if (!decoder || esp_opus_dec_decode(decoder, &raw, &decoded, &info) != ESP_AUDIO_ERR_OK) return 0;
    uint32_t samples = decoded.decoded_size / sizeof(int16_t);
    if (!converter) return samples;
    uint32_t produced = kMaxOutputSamples;
    if (esp_ae_rate_cvt_process(converter, pcm, samples, out, &produced) != ESP_AE_ERR_OK) return 0;
    return produced;
}

void speech(void*) {
    EXT_RAM_BSS_ATTR static int16_t out[kMaxOutputSamples];
    for (;;) {
        std::string packet;
        uint32_t generation = 0;
        bool idle;
        {
            const std::lock_guard lock(mutex);
            idle = downlink.empty();
            decoding = !idle;
            if (!idle) {
                packet = std::move(downlink.front());
                downlink.pop_front();
                generation = playGeneration;
            }
        }
        if (idle) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        size_t count;
        {
            const std::lock_guard lock(codecMutex);
            count = decode(packet, out);
        }
        speechLevel = level(out, count, kSpeechFullScale);
        for (const int16_t* samples = out; count > 0;) {
            size_t queued;
            {
                // Under the lock, so nothing is queued behind a flush.
                const std::lock_guard lock(mutex);
                if (generation != playGeneration) break;
                queued = audioio::speech().write(samples, count);
            }
            samples += queued;
            count -= queued;
            lastSpeechMs = hal::millis();
            if (queued > 0) audioio::kick();
            if (count > 0) vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

void closeCodecs() {
    const std::lock_guard lock(codecMutex);
    if (encoder) esp_opus_enc_close(encoder);
    if (decoder) esp_opus_dec_close(decoder);
    if (converter) esp_ae_rate_cvt_close(converter);
    encoder = nullptr;
    decoder = nullptr;
    converter = nullptr;
}

bool openCodecs(int downlinkRate) {
    const std::lock_guard lock(codecMutex);
    esp_opus_enc_config_t encoding = ESP_OPUS_ENC_CONFIG_DEFAULT();
    encoding.sample_rate = audioio::kMicRate;
    encoding.channel = ESP_AUDIO_MONO;
    encoding.bits_per_sample = ESP_AUDIO_BIT16;
    encoding.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS;
    encoding.bitrate = ESP_OPUS_BITRATE_AUTO;
    encoding.application_mode = ESP_OPUS_ENC_APPLICATION_AUDIO;
    encoding.enable_dtx = true;
    encoding.enable_vbr = true;
    esp_opus_dec_cfg_t decoding = ESP_OPUS_DEC_CONFIG_DEFAULT();
    decoding.sample_rate = uint32_t(downlinkRate);
    decoding.channel = ESP_AUDIO_MONO;
    decoding.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_60_MS;
    bool ok = esp_opus_enc_open(&encoding, sizeof(encoding), &encoder) == ESP_AUDIO_ERR_OK &&
              esp_opus_dec_open(&decoding, sizeof(decoding), &decoder) == ESP_AUDIO_ERR_OK;
    if (ok && downlinkRate != audioio::kOutputRate) {
        esp_ae_rate_cvt_cfg_t conversion = {};
        conversion.src_rate = uint32_t(downlinkRate);
        conversion.dest_rate = audioio::kOutputRate;
        conversion.channel = 1;
        conversion.bits_per_sample = 16;
        conversion.complexity = 2;
        conversion.perf_type = ESP_AE_RATE_CVT_PERF_TYPE_SPEED;
        ok = esp_ae_rate_cvt_open(&conversion, &converter) == ESP_AE_ERR_OK;
    }
    return ok;
}

void wakeTasks() {
    xTaskNotifyGive(voiceTask);
    xTaskNotifyGive(speechTask);
}

}  // namespace

namespace board {

void voiceInit() {
    // Here and not in the voice task: mapping the partition suspends the flash
    // cache, which a task with its stack in PSRAM must not do.
    models = esp_srmodel_init("model");
    BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(voice, "voice", 32 * 1024, nullptr, 5, &voiceTask, 1, MALLOC_CAP_SPIRAM);
    configASSERT(ok == pdPASS);
    ok = xTaskCreatePinnedToCoreWithCaps(speech, "speech", 24 * 1024, nullptr, 5, &speechTask, 1, MALLOC_CAP_SPIRAM);
    configASSERT(ok == pdPASS);
}

}  // namespace board

namespace hal::voice {

void setWakeWordEnabled(bool enabled) {
    {
        const std::lock_guard lock(mutex);
        wakeEnabled = enabled;
    }
    if (!enabled) wakeEvent = false;
    xTaskNotifyGive(voiceTask);
}

bool takeWakeEvent() { return wakeEvent.exchange(false); }

bool startSession(int downlinkSampleRate) {
    stopSession();
    static constexpr int kOpusRates[] = {8000, 12000, 16000, 24000, 48000};
    if (std::find(std::begin(kOpusRates), std::end(kOpusRates), downlinkSampleRate) == std::end(kOpusRates) ||
        !openCodecs(downlinkSampleRate)) {
        ESP_LOGW(kTag, "no codecs for a session at %d Hz", downlinkSampleRate);
        closeCodecs();
        return false;
    }
    {
        const std::lock_guard lock(mutex);
        sessionOpen = true;
        capturing = false;
    }
    wakeTasks();
    return true;
}

void stopSession() {
    {
        const std::lock_guard lock(mutex);
        if (!sessionOpen) return;
        sessionOpen = false;
        capturing = false;
        uplink.clear();
    }
    flushPlayback();
    closeCodecs();
    wakeTasks();
}

void setCapturing(bool on) {
    const std::lock_guard lock(mutex);
    capturing = sessionOpen && on;
    if (!capturing) uplink.clear();
}

bool readFrame(std::string& opusOut) {
    const std::lock_guard lock(mutex);
    if (uplink.empty()) return false;
    opusOut = std::move(uplink.front());
    uplink.pop_front();
    return true;
}

bool playFrame(const void* opus, size_t length) {
    {
        const std::lock_guard lock(mutex);
        if (!sessionOpen || downlink.size() >= kMaxDownlinkFrames) return false;
        downlink.emplace_back(static_cast<const char*>(opus), length);
    }
    xTaskNotifyGive(speechTask);
    return true;
}

bool speaking() {
    {
        const std::lock_guard lock(mutex);
        if (!sessionOpen) return false;
        if (!downlink.empty() || decoding) return true;
    }
    return audioio::speech().size() > 0 || hal::millis() - lastSpeechMs < kOutputLatencyMs;
}

void flushPlayback() {
    const std::lock_guard lock(mutex);
    downlink.clear();
    ++playGeneration;
    audioio::speech().clear();
}

float level() {
    bool up;
    {
        const std::lock_guard lock(mutex);
        up = capturing;
    }
    if (up) return micLevel;
    return speaking() ? float(speechLevel) : 0.0f;
}

}  // namespace hal::voice
