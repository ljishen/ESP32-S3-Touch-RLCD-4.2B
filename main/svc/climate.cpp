#include "svc/climate.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>

#include "core/l10n.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "svc/battery.h"
#include "svc/clock.h"
#include "sys/runtime.h"

namespace svc::climate {

namespace {

constexpr uint32_t kSampleMs = 60 * 1000;
constexpr int kLowPowerEvery = 5;  // in low power mode only every fifth tick reads the sensor

// History file: a header, then kCapacity records addressed by slot % kCapacity,
// where slot = UTC seconds / kSlotSeconds. All fields little-endian.
//   header: magic u32, version u16, slot seconds u16, capacity u16, reserved u16,
//           newest slot i64 (0 = empty)
//   record: temperature x100 i16 (kNoData = none), humidity x100 u16
// A record is written before the header that makes it current, so a crash between
// the two leaves the previous, consistent state.
constexpr const char* kFile = "/data/climate.bin";
constexpr uint32_t kMagic = 0x4D494C43;  // "CLIM"
constexpr uint16_t kVersion = 1;
constexpr int kSlotSeconds = 600;
constexpr int kCapacity = 7 * 24 * 3600 / kSlotSeconds;
constexpr size_t kHeaderBytes = 20;
constexpr size_t kRecordBytes = 4;
constexpr int16_t kNoData = INT16_MIN;

struct Record {
    int16_t temperature = kNoData;
    uint16_t humidity = 0;
};

struct State {
    Snapshot snapshot;
    Record ring[kCapacity];
    int64_t newestSlot = 0;
    // Readings of the slot in progress, averaged into one record when it ends.
    int64_t pendingSlot = 0;
    float temperatureSum = 0;
    float humiditySum = 0;
    int pendingCount = 0;
    int ticksSinceSample = 0;
};

std::mutex gMutex;
// On the heap, so the board puts its 4 KB in PSRAM rather than internal RAM.
State& gState = *new State;
std::mutex gFileMutex;  // one writer at a time, whatever the platform's worker pool does
std::atomic<uint32_t> gVersion{0};
sys::TimerId gTimer = 0;

int indexOf(int64_t slot) {
    return static_cast<int>(slot % kCapacity);
}

void put16(uint8_t* at, uint16_t value) {
    at[0] = static_cast<uint8_t>(value);
    at[1] = static_cast<uint8_t>(value >> 8);
}

uint16_t get16(const uint8_t* at) {
    return static_cast<uint16_t>(at[0] | (at[1] << 8));
}

void encodeHeader(uint8_t* out, int64_t newestSlot) {
    put16(out, kMagic & 0xFFFF);
    put16(out + 2, kMagic >> 16);
    put16(out + 4, kVersion);
    put16(out + 6, kSlotSeconds);
    put16(out + 8, kCapacity);
    put16(out + 10, 0);
    for (int i = 0; i < 8; ++i) out[12 + i] = static_cast<uint8_t>(static_cast<uint64_t>(newestSlot) >> (8 * i));
}

void encodeRecord(uint8_t* out, const Record& record) {
    put16(out, static_cast<uint16_t>(record.temperature));
    put16(out + 2, record.humidity);
}

// Fills the state from the file; anything unexpected means starting empty.
void loadLocked(State& s) {
    std::FILE* file = std::fopen(hal::fs::path(kFile).c_str(), "rb");
    if (file == nullptr) return;
    uint8_t bytes[kHeaderBytes + kCapacity * kRecordBytes];
    const bool whole = std::fread(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
    std::fclose(file);
    uint8_t expected[kHeaderBytes];
    encodeHeader(expected, 0);
    if (!whole || !std::equal(expected, expected + 12, bytes)) return;
    for (int i = 0; i < 8; ++i) s.newestSlot |= static_cast<int64_t>(bytes[12 + i]) << (8 * i);
    for (int i = 0; i < kCapacity; ++i) {
        const uint8_t* at = bytes + kHeaderBytes + i * kRecordBytes;
        s.ring[i] = {static_cast<int16_t>(get16(at)), get16(at + 2)};
    }
}

// Stores `record` for `slot` in the ring and returns the first slot whose record
// changed (the caller persists first..slot). Slots skipped while the device was
// off become gaps.
int64_t storeLocked(State& s, int64_t slot, const Record& record) {
    int64_t first = slot;
    if (slot > s.newestSlot) {
        first = std::max(s.newestSlot + 1, slot - kCapacity + 1);
        for (int64_t gap = first; gap < slot; ++gap) s.ring[indexOf(gap)] = Record{};
        s.newestSlot = slot;
    } else if (s.newestSlot - slot >= kCapacity) {
        // The clock went back by more than the ring holds (it was wrong before):
        // what is stored lies in the future and is dropped.
        std::fill(std::begin(s.ring), std::end(s.ring), Record{});
        s.newestSlot = slot;
        first = slot - kCapacity + 1;
    }
    s.ring[indexOf(slot)] = record;
    return first;
}

void persist(const Record* ring, int64_t firstSlot, int64_t lastSlot, int64_t newestSlot) {
    std::lock_guard lock(gFileMutex);
    const std::string path = hal::fs::path(kFile);
    std::FILE* file = std::fopen(path.c_str(), "r+b");
    bool fresh = false;
    if (file == nullptr) {
        file = std::fopen(path.c_str(), "w+b");
        fresh = true;
    }
    if (file == nullptr) return;
    if (fresh || lastSlot - firstSlot + 1 >= kCapacity) {
        // Whole file. The header goes last here too: until then the magic is missing.
        const uint8_t blank[kHeaderBytes] = {};
        std::fseek(file, 0, SEEK_SET);
        std::fwrite(blank, 1, sizeof(blank), file);
        for (int i = 0; i < kCapacity; ++i) {
            uint8_t bytes[kRecordBytes];
            encodeRecord(bytes, ring[i]);
            std::fwrite(bytes, 1, sizeof(bytes), file);
        }
    } else {
        for (int64_t slot = firstSlot; slot <= lastSlot; ++slot) {
            uint8_t bytes[kRecordBytes];
            encodeRecord(bytes, ring[indexOf(slot)]);
            std::fseek(file, static_cast<long>(kHeaderBytes + indexOf(slot) * kRecordBytes), SEEK_SET);
            std::fwrite(bytes, 1, sizeof(bytes), file);
        }
    }
    std::fflush(file);
    uint8_t header[kHeaderBytes];
    encodeHeader(header, newestSlot);
    std::fseek(file, 0, SEEK_SET);
    std::fwrite(header, 1, sizeof(header), file);
    std::fclose(file);
}

Record pendingAverage(const State& s) {
    return {static_cast<int16_t>(std::lround(s.temperatureSum / s.pendingCount * 100)),
            static_cast<uint16_t>(std::lround(s.humiditySum / s.pendingCount * 100))};
}

// Worker: reads the sensor, folds the reading into the slot in progress and
// writes the slot that just ended, if one did.
void sample() {
    hal::climate::Reading reading{};
    const bool ok = hal::climate::read(reading);
    const bool timed = clock::valid();
    const int64_t slot = clock::now() / kSlotSeconds;

    bool flush = false;
    int64_t firstSlot = 0, lastSlot = 0, newestSlot = 0;
    Record ring[kCapacity];
    {
        std::lock_guard lock(gMutex);
        State& s = gState;
        s.snapshot.valid = ok;
        if (ok) {
            s.snapshot.temperatureC = reading.temperatureC;
            s.snapshot.humidityPercent = reading.humidityPercent;
            s.snapshot.comfort = comfortOf(reading.temperatureC, reading.humidityPercent);
        } else {
            s.snapshot.comfort = Comfort::Unknown;
        }
        if (timed && s.pendingCount > 0 && slot != s.pendingSlot) {
            lastSlot = s.pendingSlot;
            firstSlot = storeLocked(s, lastSlot, pendingAverage(s));
            newestSlot = s.newestSlot;
            std::copy(std::begin(s.ring), std::end(s.ring), ring);
            s.pendingCount = 0;
            flush = true;
        }
        if (timed && ok) {
            if (s.pendingCount == 0) {
                s.pendingSlot = slot;
                s.temperatureSum = 0;
                s.humiditySum = 0;
            }
            s.temperatureSum += reading.temperatureC;
            s.humiditySum += reading.humidityPercent;
            ++s.pendingCount;
        }
    }
    if (flush) persist(ring, firstSlot, lastSlot, newestSlot);
    gVersion.fetch_add(1);
    hal::wakeUi();
}

void tick() {
    {
        std::lock_guard lock(gMutex);
        const int every = battery::lowPowerMode() ? kLowPowerEvery : 1;
        if (++gState.ticksSinceSample < every) return;
        gState.ticksSinceSample = 0;
    }
    sys::async(sample);
}

// The record for `slot`, from the slot in progress or the ring.
bool lookupLocked(const State& s, int64_t slot, Record& out) {
    if (s.pendingCount > 0 && slot == s.pendingSlot) {
        out = pendingAverage(s);
        return true;
    }
    if (slot > s.newestSlot || s.newestSlot - slot >= kCapacity) return false;
    out = s.ring[indexOf(slot)];
    return out.temperature != kNoData;
}

}  // namespace

void begin() {
    {
        std::lock_guard lock(gMutex);
        gState = State{};
        loadLocked(gState);
    }
    sys::cancel(gTimer);
    gTimer = sys::every(kSampleMs, tick);
    sys::async(sample);
}

Snapshot snapshot() {
    std::lock_guard lock(gMutex);
    return gState.snapshot;
}

uint32_t version() {
    return gVersion.load();
}

Series history(Range range) {
    const int slotsPerPoint = range == Range::Day ? 1 : 6;
    const int count = range == Range::Day ? 144 : 168;
    Series out;
    out.stepSeconds = slotsPerPoint * kSlotSeconds;
    out.points.resize(count);
    if (!clock::valid()) return out;

    const int64_t endSlot = clock::now() / kSlotSeconds;  // the slot in progress, inclusive
    const int64_t startSlot = endSlot - static_cast<int64_t>(count) * slotsPerPoint + 1;
    out.startUtc = startSlot * kSlotSeconds;

    std::lock_guard lock(gMutex);
    for (int i = 0; i < count; ++i) {
        float temperature = 0, humidity = 0;
        int found = 0;
        for (int k = 0; k < slotsPerPoint; ++k) {
            Record record;
            if (!lookupLocked(gState, startSlot + static_cast<int64_t>(i) * slotsPerPoint + k, record)) continue;
            temperature += record.temperature / 100.0f;
            humidity += record.humidity / 100.0f;
            ++found;
        }
        if (found == 0) continue;
        Point& point = out.points[i];
        point = {true, temperature / found, humidity / found};
        if (!out.any) {
            out.minTemperatureC = out.maxTemperatureC = point.temperatureC;
            out.minHumidityPercent = out.maxHumidityPercent = point.humidityPercent;
            out.any = true;
        }
        out.minTemperatureC = std::min(out.minTemperatureC, point.temperatureC);
        out.maxTemperatureC = std::max(out.maxTemperatureC, point.temperatureC);
        out.minHumidityPercent = std::min(out.minHumidityPercent, point.humidityPercent);
        out.maxHumidityPercent = std::max(out.maxHumidityPercent, point.humidityPercent);
    }
    return out;
}

// Temperature decides first: at a comfortable temperature the air can still be
// too dry or too damp.
Comfort comfortOf(float temperatureC, float humidityPercent) {
    if (temperatureC < 18) return Comfort::Cold;
    if (temperatureC > 27) return Comfort::Hot;
    if (humidityPercent < 30) return Comfort::Dry;
    if (humidityPercent > 70) return Comfort::Humid;
    return Comfort::Comfortable;
}

const char* comfortText(Comfort comfort) {
    switch (comfort) {
        case Comfort::Comfortable: return L("舒适", "Comfortable");
        case Comfort::Cold: return L("偏冷", "Cold");
        case Comfort::Hot: return L("偏热", "Hot");
        case Comfort::Dry: return L("干燥", "Dry");
        case Comfort::Humid: return L("潮湿", "Humid");
        case Comfort::Unknown: break;
    }
    return "";
}

}  // namespace svc::climate
