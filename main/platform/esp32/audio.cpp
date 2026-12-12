// The audio engine: ES8311 DAC and speaker amplifier, ES7210 microphone ADC,
// one I2S port, and the mixer.
//
// The port always runs at 48 kHz with four 16-bit slots per frame, in both
// directions, because the two directions share the bit and frame clocks. The
// DAC takes slot 0; the ADC fills all four with its channels. Everything that
// plays is brought to 48 kHz mono before it gets here. The microphone and the
// ADC's loopback of the speaker are decimated to 16 kHz together, for the
// wake word's echo canceller and the Opus encoder.
//
// One task does all of it in 10 ms blocks: mix, write, and while capturing
// read. With nothing to play and the microphone off it shuts the codecs, the
// amplifier and the port down and blocks, so the CPU can sleep.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

#include "driver/gpio.h"
#include "driver/i2s_tdm.h"
#include "es7210_adc.h"
#include "es8311_codec.h"
#include "esp_attr.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "hal/audio.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "platform/esp32/audio_io.h"
#include "platform/esp32/board.h"

namespace {

using audioio::Fifo;
using audioio::kMicRate;
using audioio::kOutputRate;
static_assert(kOutputRate == hal::audio::kSampleRate);

const char* const kTag = "audio";

constexpr int kPinMclk = 16;
constexpr int kPinBclk = 9;
constexpr int kPinWs = 45;
constexpr int kPinDin = 10;   // from the ADC
constexpr int kPinDout = 8;   // to the DAC
constexpr int kPinAmplifier = 46;

constexpr int kBlock = kOutputRate / 100;  // 10 ms
constexpr int kAdcChannels = 4;  // slots in a frame, one for each of the ADC's channels
constexpr int kDecimation = kOutputRate / kMicRate;
constexpr int kMicBlock = kBlock / kDecimation;
static_assert(kBlock % kDecimation == 0);
// Low-pass before dropping two samples of three: 7.2 kHz, Hamming window.
constexpr int kTaps = 48;
constexpr float kCutoffHz = 7200.0f;

// The amplifier and the DAC stay on this long after the last sound, so sounds
// in quick succession do not each pay the start-up silence.
constexpr uint32_t kLingerMs = 1000;
// Silence written before the amplifier is switched on, and before the first
// sound after that; without it the start is audible as a pop. The amplifier
// is silent for 80 to 90 ms after its enable rises (measured through the
// microphone: a 50 ms sound that followed 30 ms of silence was lost whole),
// which would swallow a touch sound after every pause.
constexpr int kDacSettleBlocks = 6;
constexpr int kAmplifierSettleBlocks = 12;
constexpr float kMicGainDb = 37.5f;  // the ADC's maximum
// The speaker's loopback reaches full scale at the maximum volume with the
// microphone's gain (measured: 0.2 % of the samples clipped); the canceller
// needs it unclipped. The chip sets gain in 3 dB steps.
constexpr float kReferenceGainDb = 27.0f;
// The ADC's slots carry its inputs in the order MIC1, MIC3, MIC2, MIC4: the
// microphone is MIC1, the speaker's loopback MIC3. Gain is set by input.
constexpr int kMicSlot = 0;
constexpr int kReferenceSlot = 1;
constexpr int kReceivedSlots = 2;  // only these two are received, to keep DMA memory down
constexpr int kReferenceInput = 2;  // MIC3
constexpr int kVoices = 4;
// A sound that is cut off is ramped to zero over this many samples.
constexpr int kFadeSamples = 96;
// Music under a system sound, in 1/256.
constexpr int kDuckedGain = 77;

struct Voice {
    const int16_t* samples = nullptr;  // null: free
    size_t count = 0;
    size_t position = 0;
    bool loop = false;
    int handle = 0;
    int16_t last = 0;
};

i2s_chan_handle_t tx;
i2s_chan_handle_t rx;
const audio_codec_if_t* dac;
const audio_codec_if_t* adc;
TaskHandle_t task;

portMUX_TYPE voiceLock = portMUX_INITIALIZER_UNLOCKED;
Voice voices[kVoices];
int nextHandle = 1;
int32_t cutTail;  // level left hanging by sounds that were stopped mid-wave

std::atomic<int> volumePercent{50};
std::atomic<bool> volumeChanged{false};
std::atomic<bool> captureWanted{false};
std::atomic<bool> mediaPaused{false};
std::atomic<bool> amplifierOn{false};

int16_t coefficients[kTaps];  // Q15
// The last kTaps - 1 samples of the previous block ahead of this one, for the
// microphone and the reference.
EXT_RAM_BSS_ATTR int16_t history[2][kTaps - 1 + kBlock];
EXT_RAM_BSS_ATTR int16_t received[kBlock * kReceivedSlots];

float decibels(int percent) { return 30.0f * log10f(float(percent) / 100.0f); }

void applyVolume() {
    const int percent = volumePercent;
    dac->mute(dac, percent == 0);
    if (percent > 0) dac->set_vol(dac, decibels(percent));
}

void setAmplifier(bool on) {
    gpio_set_level(gpio_num_t(kPinAmplifier), on);
    amplifierOn = on;
}

void writeBlock(const int16_t* block) {
    size_t written = 0;
    const esp_err_t err = i2s_channel_write(tx, block, kBlock * sizeof(int16_t), &written, pdMS_TO_TICKS(200));
    if (err != ESP_OK) ESP_LOGW(kTag, "write: %s", esp_err_to_name(err));
}

void writeSilence(int blocks) {
    static const int16_t kSilence[kBlock] = {};
    for (int i = 0; i < blocks; ++i) writeBlock(kSilence);
}

void startOutput() {
    hal::sys::holdAwake(true);
    ESP_ERROR_CHECK(i2s_channel_enable(tx));
    esp_codec_dev_sample_info_t format = {};
    format.bits_per_sample = 16;
    format.channel = 1;
    format.sample_rate = kOutputRate;
    if (dac->set_fs(dac, &format) != ESP_CODEC_DEV_OK || dac->enable(dac, true) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(kTag, "the DAC does not start");
    }
    applyVolume();
    writeSilence(kDacSettleBlocks);
}

void stopOutput() {
    dac->enable(dac, false);
    i2s_channel_disable(tx);
    hal::sys::holdAwake(false);
}

void startCapture() {
    esp_codec_dev_sample_info_t format = {};
    format.bits_per_sample = 16;
    format.channel = kAdcChannels;
    format.channel_mask = (1 << kAdcChannels) - 1;
    format.sample_rate = kOutputRate;
    if (adc->set_fs(adc, &format) != ESP_CODEC_DEV_OK || adc->enable(adc, true) != ESP_CODEC_DEV_OK ||
        adc->set_mic_gain(adc, kMicGainDb) != ESP_CODEC_DEV_OK ||
        adc->set_mic_channel_gain(adc, 1 << kReferenceInput, kReferenceGainDb) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(kTag, "the ADC does not start");
    }
    memset(history, 0, sizeof(history));
    audioio::mic().clear();
    ESP_ERROR_CHECK(i2s_channel_enable(rx));
}

void stopCapture() {
    i2s_channel_disable(rx);
    adc->enable(adc, false);
}

// Reads the block that was recorded while the last one played, and queues its
// microphone and reference at 16 kHz, interleaved.
void capture() {
    size_t got = 0;
    if (i2s_channel_read(rx, received, sizeof(received), &got, pdMS_TO_TICKS(200)) != ESP_OK ||
        got != sizeof(received)) {
        return;
    }
    int16_t out[kMicBlock * 2];
    // With the amplifier off the reference is silence: send that and save the
    // filter. Its history is stale for one block when the amplifier comes on,
    // which is during the silence written ahead of the sound.
    const bool reference = amplifierOn;
    if (!reference) {
        for (int j = 0; j < kMicBlock; ++j) out[j * 2 + 1] = 0;
    }
    for (int c = 0; c < (reference ? 2 : 1); ++c) {
        int16_t* const h = history[c];
        const int slot = c == 0 ? kMicSlot : kReferenceSlot;
        for (int i = 0; i < kBlock; ++i) h[kTaps - 1 + i] = received[i * kReceivedSlots + slot];
        for (int j = 0; j < kMicBlock; ++j) {
            const int16_t* window = h + j * kDecimation;
            int32_t sum = 0;
            for (int t = 0; t < kTaps; ++t) sum += int32_t(coefficients[t]) * window[t];
            out[j * 2 + c] = int16_t(std::clamp(sum >> 15, int32_t(INT16_MIN), int32_t(INT16_MAX)));
        }
        memmove(h, h + kBlock, (kTaps - 1) * sizeof(int16_t));
    }
    // Whole blocks or none, so the reader never loses step between the two.
    Fifo& mic = audioio::mic();
    if (mic.capacity() - mic.size() >= kMicBlock * 2) mic.write(out, kMicBlock * 2);
}

// Adds every source into `out`. Returns false if there was nothing to play.
bool mix(int16_t* out) {
    static int32_t sum[kBlock];
    static int16_t source[kBlock];
    static int duck = 256;       // current gain of the music, in 1/256
    static int16_t lastMedia;    // for the ramp when the music or the speech stops short
    static int16_t lastSpeech;
    memset(sum, 0, sizeof(sum));
    bool heard = false;

    bool sound = false;
    portENTER_CRITICAL(&voiceLock);
    for (Voice& voice : voices) {
        if (!voice.samples) continue;
        sound = true;
        for (int i = 0; i < kBlock; ++i) {
            if (voice.position == voice.count) {
                if (!voice.loop) {
                    voice.samples = nullptr;
                    break;
                }
                voice.position = 0;
            }
            voice.last = voice.samples[voice.position++];
            sum[i] += voice.last;
        }
    }
    int32_t tail = cutTail;
    cutTail = 0;
    portEXIT_CRITICAL(&voiceLock);
    heard = sound;

    const size_t music = mediaPaused ? 0 : audioio::media().read(source, kBlock);
    const int target = sound ? kDuckedGain : 256;
    for (size_t i = 0; i < music; ++i) {
        // About 5 ms from one gain to the other.
        if (duck != target) duck += duck < target ? 1 : -1;
        sum[i] += source[i] * duck >> 8;
    }
    if (music > 0) {
        heard = true;
        lastMedia = int16_t(source[music - 1] * duck >> 8);
    }
    if (music < size_t(kBlock)) {
        tail += lastMedia;
        lastMedia = 0;
    }

    const size_t speech = audioio::speech().read(source, kBlock);
    for (size_t i = 0; i < speech; ++i) sum[i] += source[i];
    if (speech > 0) {
        heard = true;
        lastSpeech = source[speech - 1];
    }
    if (speech < size_t(kBlock)) {
        tail += lastSpeech;
        lastSpeech = 0;
    }

    if (tail != 0) {
        // Whatever was cut off mid-wave (a stopped sound, a queue that ran
        // empty) is led to zero instead of dropping there, which would click.
        for (int i = 0; i < kFadeSamples; ++i) sum[i] += tail * (kFadeSamples - i) / kFadeSamples;
        heard = true;
    }
    for (int i = 0; i < kBlock; ++i) out[i] = int16_t(std::clamp(sum[i], int32_t(INT16_MIN), int32_t(INT16_MAX)));
    return heard;
}

void engine(void*) {
    static int16_t block[kBlock];
    bool running = false;    // port and DAC
    bool amplifier = false;
    bool capturing = false;
    uint32_t lastHeard = 0;
    for (;;) {
        const bool heard = mix(block);
        const uint32_t now = hal::millis();
        if (heard) lastHeard = now;
        const bool wantAmplifier = heard || (amplifier && now - lastHeard < kLingerMs);
        const bool wantCapture = captureWanted;

        if (!wantAmplifier && !wantCapture) {
            if (capturing) stopCapture();
            if (amplifier) setAmplifier(false);
            if (running) stopOutput();
            running = amplifier = capturing = false;
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        if (!running) {
            startOutput();
            running = true;
        }
        if (volumeChanged.exchange(false)) applyVolume();
        if (wantAmplifier != amplifier) {
            amplifier = wantAmplifier;
            setAmplifier(amplifier);
            // Block by block, reading the microphone between them: the settle
            // outlasts the capture DMA's 40 ms.
            for (int i = 0; amplifier && i < kAmplifierSettleBlocks; ++i) {
                writeSilence(1);
                if (capturing) capture();
            }
        }
        if (wantCapture != capturing) {
            capturing = wantCapture;
            if (capturing) startCapture();
            else stopCapture();
        }
        writeBlock(block);
        if (capturing) capture();
    }
}

void makeCoefficients() {
    float taps[kTaps];
    float total = 0.0f;
    for (int t = 0; t < kTaps; ++t) {
        const float x = float(t) - float(kTaps - 1) / 2.0f;
        const float angle = 2.0f * float(M_PI) * kCutoffHz / float(kOutputRate) * x;
        const float sinc = fabsf(x) < 1e-6f ? 1.0f : sinf(angle) / angle;
        const float window = 0.54f - 0.46f * cosf(2.0f * float(M_PI) * float(t) / float(kTaps - 1));
        taps[t] = sinc * window;
        total += taps[t];
    }
    for (int t = 0; t < kTaps; ++t) coefficients[t] = int16_t(lroundf(taps[t] / total * 32767.0f));
}

const audio_codec_ctrl_if_t* control(uint8_t address) {
    audio_codec_i2c_cfg_t config = {};
    config.port = I2C_NUM_0;
    config.addr = address;
    config.bus_handle = board::i2cBus();
    return audio_codec_new_i2c_ctrl(&config);
}

}  // namespace

namespace audioio {

Fifo::Fifo(size_t capacity)
    : data_(static_cast<int16_t*>(heap_caps_malloc(capacity * sizeof(int16_t), MALLOC_CAP_SPIRAM))),
      capacity_(capacity) {
    configASSERT(data_);
}

size_t Fifo::write(const int16_t* samples, size_t count) {
    portENTER_CRITICAL(&lock_);
    const size_t used = count_;
    const size_t taken = std::min(count, capacity_ - used);
    const size_t at = (head_ + used) % capacity_;
    const size_t first = std::min(taken, capacity_ - at);
    memcpy(data_ + at, samples, first * sizeof(int16_t));
    memcpy(data_, samples + first, (taken - first) * sizeof(int16_t));
    count_ = used + taken;
    portEXIT_CRITICAL(&lock_);
    return taken;
}

size_t Fifo::read(int16_t* out, size_t count) {
    portENTER_CRITICAL(&lock_);
    const size_t used = count_;
    const size_t taken = std::min(count, used);
    const size_t first = std::min(taken, capacity_ - head_);
    memcpy(out, data_ + head_, first * sizeof(int16_t));
    memcpy(out + first, data_, (taken - first) * sizeof(int16_t));
    head_ = (head_ + taken) % capacity_;
    count_ = used - taken;
    portEXIT_CRITICAL(&lock_);
    return taken;
}

void Fifo::clear() {
    portENTER_CRITICAL(&lock_);
    head_ = 0;
    count_ = 0;
    portEXIT_CRITICAL(&lock_);
}

Fifo& media() {
    // Eight seconds: a station over a path that loses packets arrives in bursts
    // with gaps of a few seconds between them.
    static Fifo fifo(kOutputRate * 8);
    return fifo;
}

Fifo& speech() {
    static Fifo fifo(kOutputRate * 3 / 10);
    return fifo;
}

Fifo& mic() {
    static Fifo fifo(kMicRate);  // half a second of pairs
    return fifo;
}

void setMediaPaused(bool paused) {
    mediaPaused = paused;
    kick();
}

void kick() {
    if (task) xTaskNotifyGive(task);
}

bool sounding() { return amplifierOn; }

void setCapture(bool on) {
    captureWanted = on;
    kick();
}

}  // namespace audioio

namespace board {

void audioInit() {
    // The amplifier first, and held off through light sleep: a floating enable
    // pin lets it hiss.
    gpio_config_t amplifier = {};
    amplifier.pin_bit_mask = 1ULL << kPinAmplifier;
    amplifier.mode = GPIO_MODE_OUTPUT;
    ESP_ERROR_CHECK(gpio_config(&amplifier));
    setAmplifier(false);
    keepInSleep(kPinAmplifier);

    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.auto_clear = true;  // a late block plays as silence, not as the last one again
    channel.dma_desc_num = 8;
    channel.dma_frame_num = kBlock / 2;  // 40 ms in all
    ESP_ERROR_CHECK(i2s_new_channel(&channel, &tx, &rx));

    i2s_tdm_config_t tdm = {};
    tdm.clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(uint32_t(kOutputRate));
    tdm.gpio_cfg.mclk = gpio_num_t(kPinMclk);
    tdm.gpio_cfg.bclk = gpio_num_t(kPinBclk);
    tdm.gpio_cfg.ws = gpio_num_t(kPinWs);
    tdm.gpio_cfg.dout = gpio_num_t(kPinDout);
    tdm.gpio_cfg.din = gpio_num_t(kPinDin);
    tdm.slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO, I2S_TDM_SLOT0);
    tdm.slot_cfg.total_slot = kAdcChannels;
    ESP_ERROR_CHECK(i2s_channel_init_tdm_mode(tx, &tdm));
    // Receiving takes the microphone's and the reference's slots.
    static_assert(kMicSlot == 0 && kReferenceSlot == 1);
    tdm.slot_cfg.slot_mode = I2S_SLOT_MODE_STEREO;
    tdm.slot_cfg.slot_mask = i2s_tdm_slot_mask_t(I2S_TDM_SLOT0 | I2S_TDM_SLOT1);
    ESP_ERROR_CHECK(i2s_channel_init_tdm_mode(rx, &tdm));

    es8311_codec_cfg_t speaker = {};
    speaker.ctrl_if = control(ES8311_CODEC_DEFAULT_ADDR);
    speaker.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
    speaker.pa_pin = -1;  // switched by the engine, which knows when there is sound
    speaker.use_mclk = true;
    speaker.hw_gain.pa_voltage = 5.0f;
    speaker.hw_gain.codec_dac_voltage = 3.3f;
    speaker.hw_gain.pa_gain = 6.0f;
    dac = es8311_codec_new(&speaker);

    es7210_codec_cfg_t microphones = {};
    microphones.ctrl_if = control(ES7210_CODEC_DEFAULT_ADDR);
    // All four, although two are read (MIC1 and MIC3): the chip frames its
    // output in four slots only with more than two channels on.
    microphones.mic_selected = ES7120_SEL_MIC1 | ES7120_SEL_MIC2 | ES7120_SEL_MIC3 | ES7120_SEL_MIC4;
    adc = es7210_codec_new(&microphones);
    configASSERT(dac && adc);
    // Both chips power up running; through enable they reach their standby state.
    dac->enable(dac, true);
    dac->enable(dac, false);
    adc->enable(adc, true);
    adc->enable(adc, false);

    makeCoefficients();
    audioio::media();
    audioio::speech();
    audioio::mic();
    // Above the UI and the decoders: a late block is a gap in the sound.
    const BaseType_t ok = xTaskCreatePinnedToCore(engine, "audio", 4096, nullptr, 18, &task, 1);
    configASSERT(ok == pdPASS);
}

}  // namespace board

namespace hal::audio {

void setVolume(int percent) {
    volumePercent = std::clamp(percent, 0, 100);
    volumeChanged = true;
}

int playPcm(const int16_t* samples, size_t count, bool loop) {
    if (!samples || count == 0) return 0;
    int handle = 0;
    portENTER_CRITICAL(&voiceLock);
    for (Voice& voice : voices) {
        if (voice.samples) continue;
        handle = nextHandle;
        nextHandle = nextHandle == INT32_MAX ? 1 : nextHandle + 1;
        voice = {samples, count, 0, loop, handle, 0};
        break;
    }
    portEXIT_CRITICAL(&voiceLock);
    if (handle) audioio::kick();
    return handle;
}

void stopPcm(int handle) {
    portENTER_CRITICAL(&voiceLock);
    for (Voice& voice : voices) {
        if (!voice.samples || voice.handle != handle) continue;
        cutTail += voice.last;
        voice.samples = nullptr;
    }
    portEXIT_CRITICAL(&voiceLock);
}

bool pcmPlaying(int handle) {
    bool playing = false;
    portENTER_CRITICAL(&voiceLock);
    for (const Voice& voice : voices) playing = playing || (voice.samples && voice.handle == handle);
    portEXIT_CRITICAL(&voiceLock);
    return playing;
}

}  // namespace hal::audio
