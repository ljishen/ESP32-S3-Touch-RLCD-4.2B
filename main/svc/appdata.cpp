#include "svc/appdata.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

#include "core/crc32.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "svc/files.h"

namespace svc::appdata {

namespace {

// A file: "RLSV", then the sequence number, the data's size and the CRC-32 of
// those two and the data, little-endian, then the data.
constexpr char kMagic[4] = {'R', 'L', 'S', 'V'};
constexpr size_t kHeaderBytes = 16;
constexpr size_t kMaxFileBytes = kHeaderBytes + 64 * 1024;  // far above what wasm lets an app save

struct Entry {
    std::shared_ptr<const std::vector<uint8_t>> latest;  // saved, not yet on disk
    bool pending = false;  // latest waits for a writer
    bool writing = false;  // a worker is writing this app's saves
    uint32_t epoch = 0;    // erase() moves it on, so a write taken before it is dropped
    size_t room = SIZE_MAX;  // roomFor() when last asked, on a worker: it waits for the flash
};

std::mutex gMutex;  // the entries
std::mutex gFiles;  // the files: one reader or writer at a time; taken before gMutex, never inside it
std::map<std::string, Entry> gEntries;

std::string dirOf(const std::string& id) { return std::string(kAppDataDir) + "/" + id; }
std::string fileOf(const std::string& id, int slot) { return dirOf(id) + (slot == 0 ? "/save-a" : "/save-b"); }

void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
uint32_t get32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
           static_cast<uint32_t>(p[3]) << 24;
}

// One file's data and sequence number. False when it is missing or not whole.
bool readSlot(const std::string& id, int slot, std::vector<uint8_t>& data, uint32_t& seq) {
    std::vector<uint8_t> bytes;
    if (!files::read(fileOf(id, slot), kMaxFileBytes, bytes) || bytes.size() < kHeaderBytes ||
        std::memcmp(bytes.data(), kMagic, 4) != 0) {
        return false;
    }
    uint32_t size = get32(&bytes[8]);
    if (bytes.size() != kHeaderBytes + size) return false;
    uint32_t crc = core::crc32(&bytes[4], 8);
    crc = core::crc32(bytes.data() + kHeaderBytes, size, crc);
    if (crc != get32(&bytes[12])) return false;
    seq = get32(&bytes[4]);
    data.assign(bytes.begin() + kHeaderBytes, bytes.end());
    return true;
}

// The most bytes the app's next save may have for /data to hold it. A file takes whole
// clusters, of one sector each (platform/esp32/storage.cpp); the save goes over the older
// file, whose clusters it gets back, and the first one makes up to two directories.
// gFiles held.
size_t roomFor(const std::string& id) {
    constexpr uint64_t kCluster = 4096;
    uint64_t older = UINT64_MAX;
    bool first = true;
    for (int slot = 0; slot < 2; ++slot) {
        struct stat info {};
        const bool there = ::stat(hal::fs::path(fileOf(id, slot)).c_str(), &info) == 0;
        older = std::min(older, there ? (static_cast<uint64_t>(info.st_size) + kCluster - 1) / kCluster : 0);
        first = first && !there;
    }
    hal::fs::Space space{};
    hal::fs::space("/data", space);
    const uint64_t clusters = space.freeBytes / kCluster + older;
    const uint64_t taken = first ? 2 : 0;
    return clusters > taken ? static_cast<size_t>((clusters - taken) * kCluster - kHeaderBytes) : 0;
}

// The newer whole file: its slot (-1 for none), data and sequence number. gFiles held.
int newest(const std::string& id, std::vector<uint8_t>& data, uint32_t& seq) {
    std::vector<uint8_t> a, b;
    uint32_t seqA = 0, seqB = 0;
    bool haveA = readSlot(id, 0, a, seqA), haveB = readSlot(id, 1, b, seqB);
    if (!haveA && !haveB) return -1;
    // Sequence numbers wrap: the newer is the one the other is just behind.
    bool takeA = haveA && (!haveB || static_cast<int32_t>(seqA - seqB) > 0);
    data = std::move(takeA ? a : b);
    seq = takeA ? seqA : seqB;
    return takeA ? 0 : 1;
}

// gFiles held.
bool write(const std::string& id, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> old;
    uint32_t seq = 0;
    int slot = newest(id, old, seq);
    int target = slot == 0 ? 1 : 0;
    std::vector<uint8_t> bytes(kHeaderBytes + data.size());
    std::memcpy(bytes.data(), kMagic, 4);
    put32(&bytes[4], seq + 1);
    put32(&bytes[8], static_cast<uint32_t>(data.size()));
    if (!data.empty()) std::memcpy(&bytes[kHeaderBytes], data.data(), data.size());
    uint32_t crc = core::crc32(&bytes[4], 8);
    put32(&bytes[12], core::crc32(bytes.data() + kHeaderBytes, data.size(), crc));
    ::mkdir(hal::fs::path(kAppDataDir).c_str(), 0755);
    ::mkdir(hal::fs::path(dirOf(id)).c_str(), 0755);
    return files::write(fileOf(id, target), {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}

// Writes the app's saves until none waits. On a worker.
void drain(const std::string& id) {
    bool failed = false;
    for (;;) {
        std::shared_ptr<const std::vector<uint8_t>> data;
        uint32_t epoch = 0;
        {
            std::lock_guard lock(gMutex);
            Entry& e = gEntries[id];
            if (!e.pending) {
                e.writing = false;
                if (!failed) e.latest.reset();  // on disk now: load() reads it there
                return;
            }
            e.pending = false;
            data = e.latest;
            epoch = e.epoch;
        }
        std::lock_guard files(gFiles);
        bool current = false;
        {
            std::lock_guard lock(gMutex);
            current = gEntries[id].epoch == epoch;
        }
        failed = current && !write(id, *data);
        if (failed) std::fprintf(stderr, "appdata: %s not saved\n", id.c_str());
        const size_t room = roomFor(id);
        std::lock_guard lock(gMutex);
        gEntries[id].room = room;
    }
}

}  // namespace

uint32_t open(const std::string& id) {
    hal::worker([id] {
        std::lock_guard files(gFiles);
        const size_t room = roomFor(id);
        std::lock_guard lock(gMutex);
        gEntries[id].room = room;
    });
    std::lock_guard lock(gMutex);
    return gEntries[id].epoch;
}

bool save(const std::string& id, std::vector<uint8_t> data, uint32_t epoch) {
    {
        std::lock_guard lock(gMutex);
        Entry& e = gEntries[id];
        if (e.epoch != epoch || data.size() > e.room) return false;
        e.latest = std::make_shared<const std::vector<uint8_t>>(std::move(data));
        e.pending = true;
        if (e.writing) return true;
        e.writing = true;
    }
    hal::worker([id] { drain(id); });
    return true;
}

bool load(const std::string& id, std::vector<uint8_t>& out) {
    {
        std::lock_guard lock(gMutex);
        auto it = gEntries.find(id);
        if (it != gEntries.end() && it->second.latest != nullptr) {
            out = *it->second.latest;
            return true;
        }
    }
    std::lock_guard files(gFiles);
    uint32_t seq = 0;
    return newest(id, out, seq) >= 0;
}

void erase(const std::string& id) {
    {
        std::lock_guard lock(gMutex);
        Entry& e = gEntries[id];
        ++e.epoch;
        e.pending = false;
        e.latest.reset();
    }
    std::lock_guard files(gFiles);
    for (int slot = 0; slot < 2; ++slot) ::unlink(hal::fs::path(fileOf(id, slot)).c_str());
    ::rmdir(hal::fs::path(dirOf(id)).c_str());
}

}  // namespace svc::appdata
