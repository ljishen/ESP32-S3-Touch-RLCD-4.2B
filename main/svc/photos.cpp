#include "svc/photos.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <deque>
#include <mutex>
#include <set>

#include "core/l10n.h"
#include "gfx/assets/photos.h"
#include "gfx/dither.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "svc/photos_decode.h"
#include "svc/settings.h"
#include "sys/runtime.h"

namespace svc::photos {

namespace {

const char* const kCardDir = "/sd/photos";
const char* const kThumbDir = "/sd/photos/.thumbs";
// Requests waiting for the worker. More than two screens of thumbnails means the
// user has scrolled past the oldest ones, so those are dropped, not decoded.
constexpr size_t kMaxQueued = 24;

struct Entry {
    std::string id;
    std::string name;   // file name on the card; empty for built-ins
    uint32_t size = 0;  // file size, to notice a replaced file on rescan
    int builtIn = -1;   // index into gfx::assets::kPhotos
};

// Most recently used first. The sizes are small enough for a linear search.
struct Cache {
    size_t capacity;
    std::deque<std::pair<std::string, PicturePtr>> entries;

    PicturePtr find(const std::string& id) {
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            if (it->first != id) continue;
            auto hit = *it;
            entries.erase(it);
            entries.push_front(hit);
            return hit.second;
        }
        return nullptr;
    }
    void put(const std::string& id, PicturePtr picture) {
        erase(id);
        entries.emplace_front(id, std::move(picture));
        if (entries.size() > capacity) entries.pop_back();
    }
    void erase(const std::string& id) {
        std::erase_if(entries, [&](const auto& entry) { return entry.first == id; });
    }
};

struct Request {
    std::string id;
    std::string name;
    bool thumb;
};

std::mutex gMutex;  // guards everything below
std::vector<Entry> gEntries;
Cache gFull{kFullCacheSize, {}};
Cache gThumbs{kThumbCacheSize, {}};
std::deque<Request> gQueue;       // served newest first: that is what is on screen now
bool gServing = false;            // a serveOne job is posted or running; it re-posts itself while requests wait
std::set<std::string> gPending;   // "t:" or "f:" + id, queued or being decoded
std::set<std::string> gFailed;    // same keys; cleared by rescan
uint32_t gVersion = 0;

// One decode or directory scan at a time: a decode needs megabytes, and the card
// driver gains nothing from parallel access.
std::mutex gCardMutex;

std::string requestKey(const std::string& id, bool thumb) { return (thumb ? "t:" : "f:") + id; }

void bump() {
    {
        std::lock_guard lock(gMutex);
        ++gVersion;
    }
    hal::wakeUi();
}

void appendBuiltIns(std::vector<Entry>& entries) {
    for (int i = 0; i < gfx::assets::kPhotoCount; ++i) {
        entries.push_back({std::string("builtin:") + gfx::assets::kPhotos[i].id, "", 0, i});
    }
}

// "IMG_9.jpg" before "IMG_10.jpg": digit runs compare as numbers, letters without case.
bool naturalLess(const std::string& a, const std::string& b) {
    size_t i = 0;
    size_t j = 0;
    auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
    while (i < a.size() && j < b.size()) {
        if (digit(a[i]) && digit(b[j])) {
            size_t ai = i;
            size_t bj = j;
            while (ai < a.size() && a[ai] == '0') ++ai;
            while (bj < b.size() && b[bj] == '0') ++bj;
            size_t aEnd = ai;
            size_t bEnd = bj;
            while (aEnd < a.size() && digit(a[aEnd])) ++aEnd;
            while (bEnd < b.size() && digit(b[bEnd])) ++bEnd;
            // Without leading zeros the longer run is the larger number.
            if (aEnd - ai != bEnd - bj) return aEnd - ai < bEnd - bj;
            const int order = a.compare(ai, aEnd - ai, b, bj, bEnd - bj);
            if (order != 0) return order < 0;
            i = aEnd;
            j = bEnd;
            continue;
        }
        const int ca = std::tolower(static_cast<unsigned char>(a[i]));
        const int cb = std::tolower(static_cast<unsigned char>(b[j]));
        if (ca != cb) return ca < cb;
        ++i;
        ++j;
    }
    if (a.size() - i != b.size() - j) return a.size() - i < b.size() - j;
    return a < b;  // equal apart from case or zeros: still a strict order
}

bool isPictureName(const std::string& name) {
    // Dot files include the "._IMG.jpg" companions macOS writes next to each file.
    if (name.empty() || name[0] == '.') return false;
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = name.substr(dot + 1);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == "jpg" || ext == "jpeg" || ext == "png";
}

PicturePtr unpackBuiltIn(const gfx::assets::PackedImage& packed, int width, int height) {
    auto picture = std::make_shared<Picture>();
    picture->width = static_cast<uint16_t>(width);
    picture->height = static_cast<uint16_t>(height);
    picture->bits.resize(packed.rawSize);
    if (!gfx::assets::unpackPhoto(packed, picture->bits.data(), picture->bits.size())) return nullptr;
    return picture;
}

// ---- Card pictures (worker thread, under gCardMutex) --------------------------------

constexpr uint32_t kThumbMagic = 0x31485450;  // "PTH1"
constexpr size_t kThumbBytes = static_cast<size_t>((kThumbWidth + 7) / 8) * kThumbHeight;

struct ThumbHeader {
    uint32_t magic;
    uint32_t fileSize;
    uint32_t fileTime;
};

std::string thumbPath(const std::string& name) { return hal::fs::path(std::string(kThumbDir) + "/" + name + ".bin"); }

// The cache file is the header and the raw bits. It is only used while the picture
// still has the size and modification time it had when the thumbnail was made.
PicturePtr readThumbFile(const std::string& name, const ThumbHeader& expected) {
    FILE* file = std::fopen(thumbPath(name).c_str(), "rb");
    if (!file) return nullptr;
    auto picture = std::make_shared<Picture>();
    picture->width = kThumbWidth;
    picture->height = kThumbHeight;
    picture->bits.resize(kThumbBytes);
    ThumbHeader header{};
    const bool ok = std::fread(&header, sizeof header, 1, file) == 1 && header.magic == expected.magic &&
                    header.fileSize == expected.fileSize && header.fileTime == expected.fileTime &&
                    std::fread(picture->bits.data(), 1, kThumbBytes, file) == kThumbBytes &&
                    std::fgetc(file) == EOF;
    std::fclose(file);
    return ok ? picture : nullptr;
}

void writeThumbFile(const std::string& name, const ThumbHeader& header, const Picture& picture) {
    ::mkdir(hal::fs::path(kThumbDir).c_str(), 0755);  // usually exists already
    FILE* file = std::fopen(thumbPath(name).c_str(), "wb");
    if (!file) return;  // a full or read-only card just means no cache
    const bool ok = std::fwrite(&header, sizeof header, 1, file) == 1 &&
                    std::fwrite(picture.bits.data(), 1, picture.bits.size(), file) == picture.bits.size();
    if (std::fclose(file) != 0 || !ok) std::remove(thumbPath(name).c_str());
}

PicturePtr loadCardPicture(const Request& request) {
    const std::string path = hal::fs::path(std::string(kCardDir) + "/" + request.name);
    struct stat info {};
    if (::stat(path.c_str(), &info) != 0) return nullptr;
    const ThumbHeader header{kThumbMagic, static_cast<uint32_t>(info.st_size), static_cast<uint32_t>(info.st_mtime)};
    if (request.thumb) {
        if (PicturePtr cached = readThumbFile(request.name, header)) return cached;
    }

    const int width = request.thumb ? kThumbWidth : kFullWidth;
    const int height = request.thumb ? kThumbHeight : kFullHeight;
    GreyImage decoded;
    std::string error;
    if (!decodeGrey(path, width, height, decoded, error)) return nullptr;
    // Fit (centre crop to 4:3 so the picture fills the screen), then levels, then dither.
    std::unique_ptr<uint8_t, FreeDeleter> grey(static_cast<uint8_t*>(std::malloc(static_cast<size_t>(width) * height)));
    if (!grey) return nullptr;
    gfx::resizeGrey(decoded.pixels.get(), decoded.width, decoded.height, grey.get(), width, height);
    decoded.pixels.reset();
    gfx::autoLevels(grey.get(), width, height);
    auto picture = std::make_shared<Picture>();
    picture->width = static_cast<uint16_t>(width);
    picture->height = static_cast<uint16_t>(height);
    picture->bits.resize(static_cast<size_t>((width + 7) / 8) * height);
    gfx::ditherGrey(grey.get(), width, height, picture->bits.data(), gfx::Dither::Atkinson);
    if (request.thumb) writeThumbFile(request.name, header, *picture);
    return picture;
}

// Serves the newest request in the queue: after a fast scroll the pictures now
// on screen come first. One job is outstanding at a time, however many requests
// wait, so the worker's queue cannot fill up and block the UI thread; other work
// gets its turn between two pictures.
void scan();

void serveOne() {
    bool cardPresent = false;
    bool more = false;
    {
        std::lock_guard card(gCardMutex);
        Request request;
        {
            std::lock_guard lock(gMutex);
            if (gQueue.empty()) {
                gServing = false;
                return;
            }
            request = std::move(gQueue.back());
            gQueue.pop_back();
        }
        cardPresent = hal::fs::mountSd();
        PicturePtr picture = cardPresent ? loadCardPicture(request) : nullptr;
        std::lock_guard lock(gMutex);
        const std::string key = requestKey(request.id, request.thumb);
        gPending.erase(key);
        if (picture) {
            (request.thumb ? gThumbs : gFull).put(request.id, std::move(picture));
        } else {
            gFailed.insert(key);
        }
        more = !gQueue.empty();
        gServing = more;
    }
    // Posted from the UI thread: the worker must not wait on its own full queue.
    if (more) sys::post([] { sys::async(serveOne); });
    // The card was pulled while its pictures were listed: drop them from the library.
    if (cardPresent) {
        bump();
    } else {
        scan();
    }
}

void scan() {
    std::lock_guard card(gCardMutex);
    std::vector<Entry> entries;
    appendBuiltIns(entries);
    std::vector<hal::fs::Entry> files;
    if (hal::fs::mountSd() && hal::fs::list(kCardDir, files)) {
        std::erase_if(files, [](const hal::fs::Entry& file) { return file.directory || !isPictureName(file.name); });
        std::sort(files.begin(), files.end(),
                  [](const hal::fs::Entry& a, const hal::fs::Entry& b) { return naturalLess(a.name, b.name); });
        if (files.size() > static_cast<size_t>(kMaxCardPictures)) files.resize(kMaxCardPictures);
        for (const hal::fs::Entry& file : files) entries.push_back({"sd:" + file.name, file.name, file.size, -1});
    }
    {
        std::lock_guard lock(gMutex);
        // Decoded pictures stay valid across a rescan unless their file went away
        // or was replaced by one of another size.
        for (const Entry& old : gEntries) {
            if (old.builtIn >= 0) continue;
            const auto same = std::find_if(entries.begin(), entries.end(),
                                           [&](const Entry& entry) { return entry.id == old.id; });
            if (same != entries.end() && same->size == old.size) continue;
            gFull.erase(old.id);
            gThumbs.erase(old.id);
        }
        gFailed.clear();
        gEntries = std::move(entries);
    }
    bump();
}

PicturePtr get(int index, bool thumb) {
    {
        std::lock_guard lock(gMutex);
        if (index < 0 || index >= static_cast<int>(gEntries.size())) return nullptr;
        const Entry& entry = gEntries[index];
        Cache& cache = thumb ? gThumbs : gFull;
        if (PicturePtr hit = cache.find(entry.id)) return hit;
        if (entry.builtIn >= 0) {
            const gfx::assets::Photo& photo = gfx::assets::kPhotos[entry.builtIn];
            PicturePtr picture = thumb ? unpackBuiltIn(photo.thumb, kThumbWidth, kThumbHeight)
                                       : unpackBuiltIn(photo.full, kFullWidth, kFullHeight);
            if (picture) cache.put(entry.id, picture);
            return picture;
        }
        const std::string key = requestKey(entry.id, thumb);
        if (gFailed.count(key) || !gPending.insert(key).second) return nullptr;
        gQueue.push_back({entry.id, entry.name, thumb});
        if (gQueue.size() > kMaxQueued) {
            // Forgotten, not failed: asking again queues it again.
            gPending.erase(requestKey(gQueue.front().id, gQueue.front().thumb));
            gQueue.pop_front();
        }
        if (gServing) return nullptr;
        gServing = true;
    }
    // Outside the lock: on the simulator the work runs inline, right here.
    sys::async(serveOne);
    return nullptr;
}

}  // namespace

void begin() {
    {
        std::lock_guard lock(gMutex);
        gEntries.clear();
        appendBuiltIns(gEntries);
        gFull.entries.clear();
        gThumbs.entries.clear();
        gQueue.clear();
        gServing = false;
        gPending.clear();
        gFailed.clear();
    }
    rescan();
}

void rescan() { sys::async(scan); }

int count() {
    std::lock_guard lock(gMutex);
    return static_cast<int>(gEntries.size());
}

Item item(int index) {
    std::lock_guard lock(gMutex);
    if (index < 0 || index >= static_cast<int>(gEntries.size())) return {"", "", "", Kind::Card};
    const Entry& entry = gEntries[index];
    if (entry.builtIn >= 0) {
        const gfx::assets::Photo& photo = gfx::assets::kPhotos[entry.builtIn];
        return {entry.id, L(photo.titleZh, photo.titleEn), L(photo.creditZh, photo.creditEn), Kind::BuiltIn};
    }
    return {entry.id, entry.name.substr(0, entry.name.rfind('.')), "", Kind::Card};
}

int indexOf(const std::string& id) {
    std::lock_guard lock(gMutex);
    for (size_t i = 0; i < gEntries.size(); ++i) {
        if (gEntries[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

PicturePtr thumbnail(int index) { return get(index, true); }
PicturePtr full(int index) { return get(index, false); }

bool failed(int index) {
    std::lock_guard lock(gMutex);
    if (index < 0 || index >= static_cast<int>(gEntries.size())) return false;
    return gFailed.count(requestKey(gEntries[index].id, false)) || gFailed.count(requestKey(gEntries[index].id, true));
}

int standbyIndex() {
    const std::string chosen = settings::getString(settings::key::kStandbyPhoto);
    const int index = chosen.empty() ? -1 : indexOf(chosen);
    return index >= 0 ? index : 0;
}

uint32_t version() {
    std::lock_guard lock(gMutex);
    return gVersion;
}

}  // namespace svc::photos
