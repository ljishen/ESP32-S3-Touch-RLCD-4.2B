// Board diagnostics on the debug console, for bring-up and tests/board:
//   stat                 heap, sleep, touch and display counters, clock, Wi-Fi, boot slot
//   tasks                every task with the least stack it has had left
//   locks                the power-management locks (what keeps the CPU awake)
//   sense                climate sensor and battery voltage
//   sd [DIR]             card contents (default /sd)
//   tone [MS]            a 440 Hz system sound through the mixer
//   media URL|PATH | media pause|resume|stop|status
//   fetch URL [SECONDS]  downloads through hal::http, uncompressed, for at most SECONDS
//                        (default 10) from the first byte, and reports the bytes, the
//                        time to the first byte and the time after it, to tell a slow
//                        network from a slow consumer (Wi-Fi power save stays on, unlike
//                        during a stream). Other transfers wait meanwhile.
//   fetch stop           ends a running fetch
//   mic [MS]             opens a voice session and reports the microphone level and
//                        the Opus frames it produced
//   ota URL|self [abort] writes the image at URL, or a copy of the running one, to the
//                        inactive slot, validates it and makes it the boot target
//                        (abort: stops after 256 KB and drops it)
//   reboot
// Commands that block run on a worker (fetch on a task of its own) and answer
// when they finish, so wait for the OK or ERR line (board.py: until=...).
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_pm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "hal/audio.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "hal/net.h"
#include "hal/storage.h"
#include "platform/esp32/audio_io.h"
#include "platform/esp32/board.h"
#include "sys/console.h"

namespace {

using sys::console::Args;
using sys::console::Writer;

// A reply line from a worker.
void reply(const char* format, ...) {
    char text[768];
    va_list args;
    va_start(args, format);
    const int length = vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    board::consoleLine({text, size_t(std::clamp(length, 0, int(sizeof(text)) - 1))});
}

void cmdStat(const Args&, Writer& out) {
    const board::TouchStats touch = board::touchStats();
    const board::SleepStats sleep = board::sleepStats();
    char text[512];
    snprintf(text, sizeof(text),
             "OK {\"internal_free\":%u,\"internal_min\":%u,\"internal_largest\":%u,\"dma_largest\":%u,"
             "\"psram_free\":%u,\"psram_min\":%u,\"sleeps\":%lu,\"slept_ms\":%llu,\"uptime_ms\":%lu,"
             "\"touch_present\":%d,\"touch_polls\":%lu,\"touch_errors\":%lu,\"display_errors\":%lu,"
             "\"display_selftest\":%d,\"ui_stack_left\":%u,\"worker_stack_left\":%u}",
             unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
             unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
             unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)),
             unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
             unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM)), static_cast<unsigned long>(sleep.count),
             static_cast<unsigned long long>(sleep.micros / 1000), static_cast<unsigned long>(hal::millis()),
             touch.present, static_cast<unsigned long>(touch.polls), static_cast<unsigned long>(touch.errors),
             static_cast<unsigned long>(board::displayErrors()), board::displaySelfTest(),
             unsigned(uxTaskGetStackHighWaterMark(nullptr)), unsigned(board::workerStackHeadroom()));
    static constexpr const char* kWifiStates[] = {"off", "disconnected", "connecting", "connected"};
    const hal::wifi::Status wifi = hal::wifi::status();
    std::string line(text);
    line.pop_back();
    line += ",\"epoch\":" + std::to_string(static_cast<long long>(time(nullptr))) + ",\"wifi\":\"" +
            kWifiStates[int(wifi.state)] + "\",\"wifi_rssi\":" + std::to_string(wifi.rssi);
    // The slot that booted, and whether the bootloader still waits for it to be confirmed.
    const esp_partition_t* running = esp_ota_get_running_partition();
    esp_ota_img_states_t image = ESP_OTA_IMG_UNDEFINED;
    esp_ota_get_state_partition(running, &image);
    line += std::string(",\"slot\":\"") + running->label + "\",\"unconfirmed\":" +
            (image == ESP_OTA_IMG_PENDING_VERIFY ? "true" : "false") + "}";
    out.line(line);
}

void cmdTasks(const Args&, Writer& out) {
    std::vector<TaskStatus_t> tasks(uxTaskGetNumberOfTasks() + 4);
    const UBaseType_t count = uxTaskGetSystemState(tasks.data(), tasks.size(), nullptr);
    std::string text = "OK";
    for (UBaseType_t i = 0; i < count; ++i) {
        text += ' ';
        // One word for each task: "Tmr Svc" has a space.
        for (const char* c = tasks[i].pcTaskName; *c; ++c) text += *c == ' ' ? '_' : *c;
        text += ':';
        text += std::to_string(tasks[i].usStackHighWaterMark);
    }
    out.line(text);
}

void cmdLocks(const Args&, Writer& out) {
    esp_pm_dump_locks(stdout);
    fflush(stdout);
    out.line("OK");
}

void cmdSense(const Args&, Writer&) {
    hal::worker([] {
        hal::climate::Reading reading = {};
        int millivolts = 0;
        const bool climate = hal::climate::read(reading);
        const bool battery = hal::battery::readMillivolts(millivolts);
        if (!climate || !battery) {
            reply("ERR climate=%d battery=%d", climate, battery);
        } else {
            reply("OK {\"temperature_c\":%.2f,\"humidity\":%.1f,\"battery_mv\":%d}", reading.temperatureC,
                  reading.humidityPercent, millivolts);
        }
    });
}

void cmdSd(const Args& args, Writer&) {
    hal::worker([dir = std::string(args.size() > 1 ? args[1] : "/sd")] {
        std::vector<hal::fs::Entry> entries;
        if (!hal::fs::mountSd()) {
            reply("ERR no card");
        } else if (!hal::fs::list(dir, entries)) {
            reply("ERR no such directory");
        } else {
            for (const hal::fs::Entry& entry : entries) {
                reply("%s %lu %s", entry.directory ? "DIR " : "FILE", static_cast<unsigned long>(entry.size),
                      entry.name.c_str());
            }
            hal::fs::Space space = {};
            hal::fs::space("/sd", space);
            reply("OK %u entries, %llu MB free of %llu", unsigned(entries.size()),
                  static_cast<unsigned long long>(space.freeBytes >> 20),
                  static_cast<unsigned long long>(space.totalBytes >> 20));
        }
    });
}

void cmdTone(const Args& args, Writer& out) {
    static std::vector<int16_t> tone;
    static int handle;
    int ms = 500;
    if (args.size() > 1 && (!sys::console::parseInt(args[1], ms) || ms < 10 || ms > 5000)) {
        out.line("ERR usage: tone [MS]");
        return;
    }
    hal::audio::stopPcm(handle);  // the buffer must not change under a playing voice
    tone.resize(size_t(hal::audio::kSampleRate) * ms / 1000);
    for (size_t i = 0; i < tone.size(); ++i) {
        // Short ramps at both ends so the tone does not click.
        const size_t edge = std::min(i, tone.size() - 1 - i);
        const float gain = edge < 480 ? float(edge) / 480.0f : 1.0f;
        tone[i] = int16_t(12000.0f * gain * sinf(float(i) * 2.0f * float(M_PI) * 440.0f / hal::audio::kSampleRate));
    }
    handle = hal::audio::playPcm(tone.data(), tone.size(), false);
    out.line(handle ? "OK" : "ERR the mixer refused the sound");
}

void cmdMedia(const Args& args, Writer& out) {
    static constexpr const char* kStates[] = {"stopped", "loading", "playing", "paused", "ended", "failed"};
    const std::string_view verb = args.size() > 1 ? args[1] : "status";
    if (verb == "pause") hal::media::pause();
    else if (verb == "resume") hal::media::resume();
    else if (verb == "stop") hal::media::stop();
    else if (verb != "status") {
        // A file's name may have spaces; the console split it at them.
        std::string source(verb);
        for (size_t i = 2; i < args.size(); ++i) source.append(" ").append(args[i]);
        hal::media::play(source);
    }
    const hal::media::Status status = hal::media::status();
    sys::console::Fields fields;
    fields.text("state", kStates[int(status.state)]);
    fields.number("position_ms", status.positionMs);
    fields.number("duration_ms", status.durationMs);
    fields.text("title", status.title);
    fields.text("artist", status.artist);
    fields.text("error", status.error);
    out.line("OK {" + fields.json() + "}");
}

void cmdMic(const Args& args, Writer& out) {
    int ms = 2000;
    if (args.size() > 1 && (!sys::console::parseInt(args[1], ms) || ms < 100 || ms > 20000)) {
        out.line("ERR usage: mic [MS]");
        return;
    }
    hal::worker([ms] {
        if (!hal::voice::startSession(16000)) {
            reply("ERR the voice session did not start");
            return;
        }
        hal::voice::setCapturing(true);
        float peak = 0.0f, sum = 0.0f;
        int samples = 0, frames = 0;
        size_t bytes = 0;
        std::string frame;
        for (const uint32_t start = hal::millis(); hal::millis() - start < uint32_t(ms);) {
            vTaskDelay(pdMS_TO_TICKS(20));
            const float level = hal::voice::level();
            peak = std::max(peak, level);
            sum += level;
            ++samples;
            while (hal::voice::readFrame(frame)) {
                ++frames;
                bytes += frame.size();
            }
        }
        hal::voice::stopSession();
        reply("OK {\"level_avg\":%.4f,\"level_peak\":%.4f,\"opus_frames\":%d,\"opus_bytes\":%u}",
              samples ? sum / float(samples) : 0.0f, peak, frames, unsigned(bytes));
    });
}

// One fetch at a time, on a task of its own with its stack in PSRAM (it never
// writes the flash), so a long one leaves the workers to the services.
std::atomic<bool> fetchRunning{false};
std::atomic<bool> fetchStop{false};

struct FetchJob {
    std::string url;
    uint32_t limitMs;
};

void runFetch(const FetchJob* job) {
    const uint32_t start = hal::millis();
    uint32_t firstByte = 0;
    size_t bytes = 0;
    hal::http::Request request;
    request.url = job->url;
    request.timeoutMs = 5000;
    // Bytes as they came over the air, not what gzip inflates them to.
    request.headers = {{"Accept-Encoding", "identity"}};
    // The clock starts at the first byte: the time before it is the wait for
    // other transfers, the connection and the response headers.
    const auto overdue = [&] { return bytes > 0 && hal::millis() - firstByte >= job->limitMs; };
    request.cancelled = [&] { return fetchStop.load() || overdue(); };
    request.onData = [&](const uint8_t*, size_t length) {
        if (bytes == 0 && length > 0) firstByte = hal::millis();
        bytes += length;
        return !overdue();
    };
    const hal::http::Response response = hal::http::perform(request);
    const uint32_t end = hal::millis();
    sys::console::Fields fields;
    fields.number("status", response.status);
    fields.number("bytes", static_cast<long long>(bytes));
    fields.number("first_byte_ms", bytes ? long(firstByte - start) : -1);
    fields.number("body_ms", bytes ? end - firstByte : 0);
    // Reaching the time limit is how a long download is meant to end.
    fields.text("error", overdue() ? "" : response.error);
    // Free before the answer, so a script may start the next fetch on reading it.
    fetchRunning = false;
    reply("%s {%s}", response.status ? "OK" : "ERR", fields.json().c_str());
}

void fetchTask(void* arg) {
    // In a function of its own: the task's deletion does not return, so nothing
    // left on this frame would ever be destroyed.
    {
        const std::unique_ptr<FetchJob> job(static_cast<FetchJob*>(arg));
        runFetch(job.get());
    }
    vTaskDeleteWithCaps(nullptr);
}

void cmdFetch(const Args& args, Writer& out) {
    if (args.size() == 2 && args[1] == "stop") {
        fetchStop = true;
        out.line(fetchRunning ? "OK stopping" : "OK nothing to stop");
        return;
    }
    if (args.size() < 2) {
        out.line("ERR usage: fetch URL [SECONDS] | fetch stop");
        return;
    }
    int seconds = 10;
    if (args.size() > 2 && (!sys::console::parseInt(args[2], seconds) || seconds < 1 || seconds > 600)) {
        out.line("ERR the time is 1 to 600 seconds");
        return;
    }
    if (fetchRunning.exchange(true)) {
        out.line("ERR a fetch is running (fetch stop)");
        return;
    }
    fetchStop = false;
    auto* job = new FetchJob{std::string(args[1]), uint32_t(seconds) * 1000};
    if (xTaskCreatePinnedToCoreWithCaps(fetchTask, "fetch", 12 * 1024, job, tskIDLE_PRIORITY + 1, nullptr, 1,
                                        MALLOC_CAP_SPIRAM) != pdPASS) {
        delete job;
        fetchRunning = false;
        out.line("ERR no memory for the task");
    }
}

// What `ota` writes: the image at a URL, or the running image read back from flash.
bool otaSource(const std::string& source, bool abortEarly, size_t& written, std::string& error) {
    constexpr size_t kAbortAfter = 256 * 1024;
    if (source != "self") {
        bool writeOk = true;
        hal::http::Request request;
        request.url = source;
        request.timeoutMs = 20000;
        request.onData = [&](const uint8_t* data, size_t length) {
            writeOk = hal::ota::write(data, length);
            written += length;
            return writeOk && !(abortEarly && written >= kAbortAfter);
        };
        const hal::http::Response response = hal::http::perform(request);
        if (!writeOk) error = "write";
        else if (abortEarly ? written < kAbortAfter : !response.ok()) error = "download: " + response.error;
        return error.empty();
    }
    const esp_partition_t* running = esp_ota_get_running_partition();
    const esp_partition_pos_t position = {running->address, running->size};
    esp_image_metadata_t image = {};
    if (esp_image_get_metadata(&position, &image) != ESP_OK) {
        error = "the running image does not read";
        return false;
    }
    std::vector<uint8_t> block(4096);
    const size_t size = abortEarly ? kAbortAfter : image.image_len;
    while (written < size) {
        const size_t length = std::min(block.size(), size - written);
        if (esp_partition_read(running, written, block.data(), length) != ESP_OK || !hal::ota::write(block.data(), length)) {
            error = "copy";
            return false;
        }
        written += length;
    }
    return true;
}

void cmdOta(const Args& args, Writer& out) {
    if (args.size() < 2) {
        out.line("ERR usage: ota URL|self [abort]");
        return;
    }
    hal::worker([source = std::string(args[1]), abortEarly = args.size() > 2 && args[2] == "abort"] {
        const uint32_t start = hal::millis();
        if (!hal::ota::begin(0)) {
            reply("ERR begin");
            return;
        }
        size_t written = 0;
        std::string error, version;
        hal::sys::holdAwake(true);
        const bool copied = otaSource(source, abortEarly, written, error);
        hal::sys::holdAwake(false);
        if (!copied) {
            hal::ota::abort();
            reply("ERR %s (%u bytes written)", error.c_str(), unsigned(written));
        } else if (abortEarly) {
            hal::ota::abort();
            const bool refused = !hal::ota::write("", 1) && !hal::ota::finish(version);
            reply("%s {\"written\":%u,\"closed_after_abort\":%d}", refused ? "OK" : "ERR", unsigned(written), refused);
        } else if (!hal::ota::finish(version)) {
            reply("ERR the image did not validate (%u bytes)", unsigned(written));
        } else if (!hal::ota::activate()) {
            reply("ERR activate");
        } else {
            reply("OK {\"written\":%u,\"version\":\"%s\",\"ms\":%lu}", unsigned(written), version.c_str(),
                  static_cast<unsigned long>(hal::millis() - start));
        }
    });
}

}  // namespace

namespace board {

void registerDiagnostics() {
    using sys::console::registerCommand;
    registerCommand("stat", cmdStat);
    registerCommand("tasks", cmdTasks);
    registerCommand("locks", cmdLocks);
    registerCommand("sense", cmdSense);
    registerCommand("sd", cmdSd);
    registerCommand("tone", cmdTone);
    registerCommand("media", cmdMedia);
    registerCommand("fetch", cmdFetch);
    registerCommand("mic", cmdMic);
    registerCommand("ota", cmdOta);
    registerCommand("reboot", [](const Args&, Writer&) { hal::sys::reboot(); });
}

}  // namespace board
