#include "svc/store.h"

#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>

#include "core/app_manifest.h"
#include "core/crc32.h"
#include "core/json.h"
#include "core/sha256.h"
#include "hal/hal.h"
#include "hal/net.h"
#include "hal/storage.h"
#include "svc/appdata.h"
#include "svc/files.h"
#include "svc/network.h"
#include "svc/update.h"
#include "sys/runtime.h"

namespace svc::store {

namespace {

constexpr const char* kIndexFiles[2] = {"/data/store-a", "/data/store-b"};
constexpr size_t kMaxIndexBytes = 16 * 1024;  // about 200 apps of 80 bytes; an install past it fails
// Left free on /data after an install, for settings, the layout and app data.
constexpr uint64_t kSpareBytes = 64 * 1024;
constexpr uint32_t kHourMs = 3'600'000;
constexpr uint32_t kCheckEveryMs = 24 * kHourMs;  // for revoked versions of what is installed

struct Entry {
    uint32_t gen = 0;
    std::string version;
};

// What store-a or store-b holds.
struct Index {
    uint32_t seq = 0;      // the newer valid file wins
    int64_t serial = 0;    // the newest catalog accepted
    uint32_t nextGen = 1;  // for the next install
    std::map<std::string, Entry> apps;
};

std::mutex gMutex;  // guards everything below
Index gIndex;
int gSlot = -1;  // the file gIndex came from; the next write goes to the other
// An index file is there but neither could be read: writing a new index would
// lose what it holds (the apps, the newest serial), so nothing is written.
bool gUnreadable = false;
Snapshot gData;
bool gBusy = false;
uint32_t gCatalogAtMs = 0;  // when gData.catalog came
std::atomic<uint32_t> gVersion{0};
std::atomic<bool> gCancel{false};  // asked to stop the running operation
// UI thread only.
std::function<void()> gChanged;
sys::TimerId gHourly = 0;

void bump() {
    gData.version = ++gVersion;
    hal::wakeUi();
}

std::string dirOf(const std::string& id, uint32_t gen) {
    return std::string(core::kAppsDir) + "/" + id + "." + std::to_string(gen);
}

// gData.installed from gIndex.
void publishIndex() {
    gData.installed.clear();
    for (const auto& [id, entry] : gIndex.apps) gData.installed.push_back({id, entry.version, dirOf(id, entry.gen)});
}

// The generation in a directory name <id>.<gen>, 0 when it is not one. An id's
// last part is never digits only (core/app_manifest.h), so a developer's
// apps/<id> never looks like one.
uint32_t genOf(const std::string& name, std::string& id) {
    size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot + 1 == name.size() || name.size() - dot > 10) return 0;
    uint32_t gen = 0;
    for (size_t i = dot + 1; i < name.size(); ++i) {
        if (name[i] < '0' || name[i] > '9') return 0;
        gen = gen * 10 + static_cast<uint32_t>(name[i] - '0');
    }
    id = name.substr(0, dot);
    return core::validAppId(id) ? gen : 0;
}

// Deletes the generations `index` does not name.
void sweep(const Index& index) {
    std::vector<hal::fs::Entry> entries;
    if (!hal::fs::list(core::kAppsDir, entries)) return;
    for (const hal::fs::Entry& e : entries) {
        std::string id;
        uint32_t gen = e.directory ? genOf(e.name, id) : 0;
        if (gen == 0) continue;
        auto it = index.apps.find(id);
        if (it == index.apps.end() || it->second.gen != gen) files::removeTree(std::string(core::kAppsDir) + "/" + e.name);
    }
}

uint32_t crcOf(std::string_view text) {
    return core::crc32(reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

// The index as text: a JSON line, then its CRC-32 in hex, so a file cut short
// or written in part is never taken for a valid one.
std::string encode(const Index& index) {
    core::Json apps = core::Json::object();
    for (const auto& [id, entry] : index.apps) {
        core::Json app = core::Json::object();
        app.set("gen", static_cast<int64_t>(entry.gen));
        app.set("version", entry.version);
        apps.set(id, std::move(app));
    }
    core::Json root = core::Json::object();
    root.set("seq", static_cast<int64_t>(index.seq));
    root.set("serial", index.serial);
    root.set("next", static_cast<int64_t>(index.nextGen));
    root.set("apps", std::move(apps));
    std::string text = root.dump();
    char crc[10];
    std::snprintf(crc, sizeof crc, "\n%08x", static_cast<unsigned>(crcOf(text)));
    return text + crc;
}

bool decode(const std::string& text, Index& out) {
    size_t newline = text.rfind('\n');
    if (newline == std::string::npos || text.size() - newline != 9) return false;
    unsigned crc = 0;
    if (std::sscanf(text.c_str() + newline + 1, "%8x", &crc) != 1 || crc != crcOf(std::string_view(text).substr(0, newline))) {
        return false;
    }
    bool ok = false;
    core::Json root = core::Json::parse(std::string_view(text).substr(0, newline), &ok);
    if (!ok || !root.isObject() || !root["apps"].isObject()) return false;
    Index index;
    index.seq = static_cast<uint32_t>(root["seq"].asInt(0));
    index.serial = root["serial"].asInt(0);
    index.nextGen = static_cast<uint32_t>(root["next"].asInt(1));
    for (const auto& [id, entry] : root["apps"].members()) {
        int64_t gen = entry["gen"].asInt(0);
        if (!core::validAppId(id) || gen < 1 || gen >= index.nextGen || !core::validAppVersion(entry["version"].asString())) {
            return false;
        }
        index.apps[id] = {static_cast<uint32_t>(gen), entry["version"].asString()};
    }
    out = std::move(index);
    return true;
}

// Writes `next` over the older file; true once it is the index. Only the
// running operation writes, so no lock is held while writing.
bool commit(Index next) {
    int slot;
    {
        std::lock_guard lock(gMutex);
        if (gUnreadable) return false;
        next.seq = gIndex.seq + 1;
        slot = gSlot == 0 ? 1 : 0;
    }
    std::string text = encode(next);
    if (text.size() > kMaxIndexBytes || !files::write(kIndexFiles[slot], text)) return false;  // prepare() would refuse it
    std::lock_guard lock(gMutex);
    gIndex = std::move(next);
    gSlot = slot;
    publishIndex();
    bump();
    return true;
}

void installedChanged() {
    sys::post([] {
        if (gChanged) gChanged();
    });
}

Index currentIndex() {
    std::lock_guard lock(gMutex);
    return gIndex;
}

// --- Operations, on a worker -------------------------------------------------

// A connection that brings no data for kStallMs is dropped and the download
// resumes where it stopped, with a Range request. Attempts that bring no new
// byte are spaced by pauses that double up to kMaxPauseMs; after kGiveUpMs
// without a new byte it fails (as svc/update.cpp does), so a slow link that
// keeps trickling gets there.
constexpr uint32_t kStallMs = 15'000;
constexpr uint32_t kMaxPauseMs = 15'000;
constexpr uint32_t kGiveUpMs = 180'000;

// Waits before the next attempt. False if it was cancelled meanwhile.
bool pause(uint32_t ms, const std::atomic<bool>& cancel) {
    for (uint32_t waited = 0; waited < ms && !cancel; waited += 100) hal::sleep(100);
    return !cancel;
}

// Downloads `url` into `body`: exactly `size` bytes when it is known, else a
// whole response of at most `maxBytes`. `received` is told the bytes so far.
// `giveUpMs` without a new byte ends it; 0 makes one attempt, resumed only
// while each brings bytes. `cancel` stops it.
Failure fetch(const std::string& url, size_t size, size_t maxBytes, std::string& body,
              const std::function<void(size_t)>& received = {}, uint32_t giveUpMs = kGiveUpMs,
              const std::atomic<bool>& cancel = gCancel) {
    body.clear();
    if (size != 0) body.reserve(size);
    size_t skip = 0;  // bytes of this response that are in `body` already
    bool tooLong = false;
    hal::http::Request request;
    request.url = url;
    request.timeoutMs = kStallMs;
    request.cancelled = [&cancel] { return cancel.load(); };
    request.onStatus = [&](int status) {
        // 206 continues where it stopped; a server that ignores the Range sends
        // it all again with 200, and what is in `body` is skipped.
        if (status == 206 && !body.empty()) skip = 0;
        else if (status == 200) skip = body.size();
        else return false;
        return true;
    };
    request.onData = [&](const uint8_t* data, size_t length) {
        size_t drop = std::min(skip, length);
        skip -= drop;
        if (body.size() + length - drop > maxBytes) {
            tooLong = true;
            return false;
        }
        body.append(reinterpret_cast<const char*>(data) + drop, length - drop);
        if (received && length > drop) received(body.size());
        return true;
    };
    uint32_t pauseMs = 0;
    uint32_t progressMs = hal::millis();  // when the last new byte arrived
    for (;;) {
        // Offsets count bytes as stored, so the transfer must not be compressed.
        request.headers = {{"Accept-Encoding", "identity"}};
        if (!body.empty()) request.headers.emplace_back("Range", "bytes=" + std::to_string(body.size()) + "-");
        size_t before = body.size();
        hal::http::Response response = hal::http::perform(request);
        if (cancel) return Failure::Cancelled;
        if (tooLong) return Failure::Corrupt;  // more than the catalog lists
        if (response.status >= 400 && response.status < 500) return Failure::Network;  // not there: trying again will not help
        // All the bytes are in even if the connection broke after them.
        if (size != 0 ? body.size() == size : response.ok()) return Failure::None;
        if (body.size() > before) {
            progressMs = hal::millis();
            pauseMs = 0;
            continue;
        }
        if (hal::millis() - progressMs >= giveUpMs) return Failure::Network;
        pauseMs = std::min(pauseMs ? pauseMs * 2 : 1'000, kMaxPauseMs);
        if (!pause(pauseMs, cancel)) return Failure::Cancelled;
    }
}

void eraseData(const std::string& id) {
    appdata::erase(id);
    files::removeTree(std::string(appdata::kAppDataDir) + "/" + id);  // anything else there
}

// Deletes what apps saved that are gone and cannot come back: revoked, with no other
// version listed. The user has no way left to delete it. A developer's copy keeps its own.
void sweepData(const Catalog& catalog) {
    std::vector<hal::fs::Entry> saved;
    hal::fs::list(appdata::kAppDataDir, saved);
    const Index index = currentIndex();
    for (const hal::fs::Entry& e : saved) {
        struct stat info {};
        const std::string copy = std::string(core::kAppsDir) + "/" + e.name;
        if (!index.apps.contains(e.name) && catalog.find(e.name) == nullptr &&
            ::stat(hal::fs::path(copy).c_str(), &info) != 0) {
            eraseData(e.name);
        }
    }
}

Failure runRefresh() {
    std::string text, signature;
    if (Failure failure = fetch(std::string(kReleaseUrl) + "catalog.json", 0, kMaxCatalogBytes, text); failure != Failure::None) {
        return failure == Failure::Corrupt ? Failure::BadCatalog : failure;
    }
    if (Failure failure = fetch(std::string(kReleaseUrl) + "catalog.sig", 0, 64, signature); failure != Failure::None) {
        return failure == Failure::Corrupt ? Failure::BadSignature : failure;
    }
    if (!verifySignature(text, signature)) return Failure::BadSignature;
    Catalog catalog;
    std::string error;
    if (!parseCatalog(text, catalog, error)) {
        std::fprintf(stderr, "store: catalog refused: %s\n", error.c_str());
        return Failure::BadCatalog;
    }
    Index next = currentIndex();
    if (catalog.serial < next.serial) return Failure::OldCatalog;
    // A revoked version is uninstalled; its directory goes at the next boot.
    bool revoked = std::erase_if(next.apps, [&](const auto& app) { return catalog.isRevoked(app.first, app.second.version); }) > 0;
    if (catalog.serial != next.serial || revoked) {
        next.serial = catalog.serial;
        if (!commit(std::move(next))) return Failure::Storage;
    }
    if (revoked) installedChanged();
    sweepData(catalog);
    std::lock_guard lock(gMutex);
    gData.catalog = std::move(catalog);
    gData.haveCatalog = true;
    gCatalogAtMs = hal::millis();
    return Failure::None;
}

Failure runInstall(const std::string& id) {
    Listing listing;
    {
        std::lock_guard lock(gMutex);
        const Listing* found = gData.catalog.find(id);
        if (found == nullptr) return Failure::NotListed;
        if (gData.catalog.isRevoked(found->id, found->version)) return Failure::Revoked;
        listing = *found;
    }
    if (listing.api > core::kAppApiLevel) return Failure::NeedsUpdate;
    Index next = currentIndex();
    auto full = [&] {
        hal::fs::Space space{};
        return hal::fs::space("/data", space) && space.freeBytes < listing.bytes() + kSpareBytes;
    };
    // What was removed or replaced since boot goes only when its room is needed: the
    // app table may point at the last of it for a moment yet.
    if (full()) sweep(next);
    if (full()) return Failure::NoSpace;

    // Every file is downloaded and checked before anything is written: a package is small.
    std::array<std::string, kPackageFiles.size()> bodies;
    const uint32_t total = listing.bytes();
    uint32_t before = 0;
    for (size_t i = 0; i < kPackageFiles.size(); ++i) {
        std::string url = std::string(kReleaseUrl) + id + "-" + listing.version + "-" + kPackageFiles[i].name;
        auto received = [&](size_t bytes) {
            std::lock_guard lock(gMutex);
            float progress = static_cast<float>(before + bytes) / static_cast<float>(total);
            if (progress - gData.progress >= 0.05f) {  // a redraw every 5%, not every chunk
                gData.progress = progress;
                bump();
            }
        };
        const FileRef& file = listing.files[i];
        if (Failure failure = fetch(url, file.size, file.size, bodies[i], received); failure != Failure::None) return failure;
        core::Sha256 sha;
        sha.update(bodies[i].data(), bodies[i].size());
        if (sha.finish() != file.sha256) return Failure::Corrupt;
        before += file.size;
    }
    {
        std::lock_guard lock(gMutex);
        if (gCancel) return Failure::Cancelled;
        gData.phase = Phase::Installing;
        gData.progress = 1;
        bump();
    }
    const uint32_t gen = next.nextGen;
    const std::string dir = dirOf(id, gen);
    ::mkdir(hal::fs::path(core::kAppsDir).c_str(), 0755);
    files::removeTree(dir);  // a write of this generation cut short before; the index never named it
    bool written = ::mkdir(hal::fs::path(dir).c_str(), 0755) == 0;
    for (size_t i = 0; written && i < kPackageFiles.size(); ++i) written = files::write(dir + "/" + kPackageFiles[i].name, bodies[i]);
    next.apps[id] = {gen, listing.version};
    next.nextGen = gen + 1;
    if (!written || !commit(std::move(next))) {
        files::removeTree(dir);  // what the next boot would delete anyway
        return Failure::Storage;
    }
    installedChanged();  // the generation it replaced goes at the next boot
    return Failure::None;
}

Failure runRemove(const std::string& id) {
    Index next = currentIndex();
    if (next.apps.erase(id) == 0) return Failure::NotListed;  // not one the store installed
    // First: power lost after it leaves an app to remove again, not data without an app.
    eraseData(id);
    if (!commit(std::move(next))) return Failure::Storage;
    installedChanged();
    return Failure::None;
}

// Never set: an icon is not cancelled with the operation, and gCancel stays
// set after a cancelled one until the next starts.
const std::atomic<bool> kNoCancel{false};

// A release asset the catalog lists as `file`, in one attempt: a Store row shows an
// outline until its icon comes, and asks again when the Store is opened again;
// an app's page asks for its details each time it opens. Empty when it failed
// or is not the catalog's. `reserve` bytes are taken up front, so that a block
// that must go to PSRAM is never first a smaller one in internal RAM.
std::string runAsset(const std::string& asset, const FileRef& file, size_t reserve = 0) {
    std::string url = kReleaseUrl + asset;
    std::string body;
    body.reserve(reserve);
    if (fetch(url, file.size, file.size, body, {}, 0, kNoCancel) != Failure::None) return {};
    core::Sha256 sha;
    sha.update(body.data(), body.size());
    return sha.finish() == file.sha256 ? std::move(body) : std::string{};
}

// One of the files published for `listing`, as runAsset fetches it.
std::string runFile(const Listing& listing, const char* name, const FileRef& file, size_t reserve = 0) {
    return runAsset(listing.id + "-" + listing.version + "-" + name, file, reserve);
}

bool start(Phase phase, std::string id, std::function<Failure()> work,
           std::function<void(Failure)> done = {}) {
    {
        std::lock_guard lock(gMutex);
        if (gBusy) return false;
        gBusy = true;
        gCancel = false;
        gData.phase = phase;
        gData.lastId = id;
        gData.busyId = std::move(id);
        gData.progress = 0;
        gData.cancelling = false;
        gData.failure = Failure::None;
        bump();
    }
    // Removing needs no network: it does not wait behind a transfer.
    auto run = phase == Phase::Removing ? sys::async : sys::transfer;
    auto result = std::make_shared<Failure>(Failure::None);
    run([work = std::move(work), result] {
        Failure failure = work();
        *result = failure;
        if (failure != Failure::None) std::fprintf(stderr, "store: %s\n", failureName(failure));
        std::lock_guard lock(gMutex);
        gBusy = false;
        gData.phase = Phase::Idle;
        gData.cancelling = false;
        gData.busyId.clear();
        gData.failure = failure;
        bump();
    }, done ? std::function<void()>([done = std::move(done), result] { done(*result); }) : nullptr);
    return true;
}

}  // namespace

const char* failureName(Failure failure) {
    switch (failure) {
        case Failure::None: return "none";
        case Failure::Network: return "network";
        case Failure::BadSignature: return "bad signature";
        case Failure::BadCatalog: return "bad catalog";
        case Failure::OldCatalog: return "old catalog";
        case Failure::NotListed: return "not listed";
        case Failure::Revoked: return "revoked";
        case Failure::NeedsUpdate: return "needs a newer firmware";
        case Failure::Corrupt: return "corrupt download";
        case Failure::NoSpace: return "no space";
        case Failure::Cancelled: return "cancelled";
        case Failure::Storage: return "storage";
    }
    return "?";
}

void prepare() {
    sys::cancel(gHourly);
    gHourly = sys::every(kHourMs, [] {
        // Behind a firmware download it would keep the store busy for as long.
        if (!network::connected() || update::snapshot().state == update::State::Downloading) return;
        const Snapshot s = snapshot();
        if (s.haveCatalog || !s.installed.empty()) refreshIfOld(kCheckEveryMs);
    });
    Index best;
    int slot = -1;
    for (int i = 0; i < 2; ++i) {
        std::string text;
        Index index;
        if (files::read(kIndexFiles[i], kMaxIndexBytes, text) && decode(text, index) && (slot < 0 || index.seq > best.seq)) {
            best = std::move(index);
            slot = i;
        }
    }
    // An index there but unreadable is no reason to delete every app, nor to
    // start a new index without them and the newest serial: the apps stay on
    // disk, not shown, and the store writes nothing (a refresh fails Storage, so
    // install and remove find nothing) until a boot reads an index again or /data is reset.
    // The first file alone is another matter: it was cut short in the first commit of all,
    // a refresh's, when no app was installed. The second is written from then on.
    struct stat info;
    const bool unreadable = slot < 0 && ::stat(hal::fs::path(kIndexFiles[1]).c_str(), &info) == 0;
    if (!unreadable) sweep(best);
    std::lock_guard lock(gMutex);
    gIndex = std::move(best);
    gSlot = slot;
    gUnreadable = unreadable;
    gBusy = false;
    gData = {};
    publishIndex();
    bump();
}

std::vector<Installed> installed() {
    std::lock_guard lock(gMutex);
    return gData.installed;
}

Snapshot snapshot() {
    std::lock_guard lock(gMutex);
    return gData;
}

uint32_t version() { return gVersion; }

bool refresh() { return start(Phase::Checking, "", runRefresh); }

bool refreshIfOld(uint32_t ageMs) {
    {
        std::lock_guard lock(gMutex);
        if (gData.haveCatalog && hal::millis() - gCatalogAtMs < ageMs) return false;
    }
    return refresh();
}

bool install(const std::string& id) {
    return start(Phase::Downloading, id, [id] { return runInstall(id); });
}

void fetchIcon(const Listing& listing, std::function<void(std::string)> done) {
    sys::transfer([listing, done = std::move(done)]() mutable {
        std::string file = runFile(listing, kPackageFiles[kIconFile].name, listing.files[kIconFile]);
        sys::post([file = std::move(file), done = std::move(done)] { done(file); });
    });
}

void fetchIcons(const FileRef& file, std::vector<IconPiece> pieces,
                std::function<void(std::string, std::vector<IconPiece>)> done) {
    sys::transfer([file, pieces = std::move(pieces), done = std::move(done)]() mutable {
        std::string bundle = runAsset(kIconsFile, file);
        std::erase_if(pieces, [&](const IconPiece& piece) {
            if (piece.at > bundle.size() || bundle.size() - piece.at < piece.file.size) return true;
            std::string_view icon = std::string_view(bundle).substr(piece.at, piece.file.size);
            core::Sha256 sha;
            sha.update(icon.data(), icon.size());
            return sha.finish() != piece.file.sha256 || core::appIconBits(icon).empty();
        });
        sys::post([bundle = std::move(bundle), pieces = std::move(pieces), done = std::move(done)]() mutable {
            done(std::move(bundle), std::move(pieces));
        });
    });
}

void fetchDetails(const Listing& listing, std::function<void(std::shared_ptr<const Details>)> done) {
    sys::transfer([listing, done = std::move(done)]() mutable {
        std::shared_ptr<Details> details;
        if (listing.details.size != 0) {
            std::string file = runFile(listing, kDetailsFile, listing.details, kMaxDetailsBytes);
            std::string error;
            details = std::make_shared<Details>();
            if (file.empty() || !parseDetails(file, *details, error)) {
                if (!error.empty()) std::fprintf(stderr, "store: %s details refused: %s\n", listing.id.c_str(), error.c_str());
                details.reset();
            }
        }
        sys::post([details = std::move(details), done = std::move(done)] { done(details); });
    });
}

void fetchScreenshot(const Listing& listing, size_t index, const FileRef& file,
                     std::function<void(std::shared_ptr<const Screenshot>)> done) {
    sys::transfer([listing, index, file, done = std::move(done)]() mutable {
        std::string name = "shot-" + std::to_string(index + 1) + ".pbm";
        auto shot = std::make_shared<Screenshot>();
        shot->file = runFile(listing, name.c_str(), file, kMaxScreenshotBytes);
        std::string_view bits = core::pbmBits(shot->file, kScreenshotWidth, kScreenshotHeight);
        if (bits.empty()) {
            if (!shot->file.empty()) std::fprintf(stderr, "store: %s %s is not a screenshot\n", listing.id.c_str(), name.c_str());
            shot.reset();
        } else {
            shot->bits = static_cast<size_t>(bits.data() - shot->file.data());
        }
        sys::post([shot = std::move(shot), done = std::move(done)] { done(shot); });
    });
}

void cancel() {
    std::lock_guard lock(gMutex);
    if (gData.phase != Phase::Checking && gData.phase != Phase::Downloading) return;
    gCancel = true;
    gData.cancelling = true;
    bump();
}

bool remove(const std::string& id, std::function<void(Failure)> done) {
    return start(Phase::Removing, id, [id] { return runRemove(id); }, std::move(done));
}

void onInstalledChanged(std::function<void()> changed) { gChanged = std::move(changed); }

}  // namespace svc::store
