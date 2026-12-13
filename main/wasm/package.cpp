#include "wasm/package.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <utility>

#include "core/app_manifest.h"
#include "core/json.h"
#include "hal/storage.h"
#include "svc/store.h"
#include "sys/app.h"
#include "sys/console.h"
#include "sys/runtime.h"
#include "wasm/screen.h"

namespace wasm {

namespace {

constexpr int kGlyphSize = 30;

// PBM header fields are separated by whitespace, with '#' comments to the end of the line.
bool pbmNumber(const std::vector<uint8_t>& file, size_t& i, int& out) {
    for (;;) {
        while (i < file.size() && std::isspace(file[i])) ++i;
        if (i < file.size() && file[i] == '#') {
            while (i < file.size() && file[i] != '\n') ++i;
            continue;
        }
        break;
    }
    out = 0;
    size_t start = i;
    while (i < file.size() && file[i] >= '0' && file[i] <= '9' && i - start < 5) out = out * 10 + (file[i++] - '0');
    return i > start;
}

}  // namespace

bool readFile(const std::string& virtualPath, size_t maxBytes, std::vector<uint8_t>& out) {
    std::FILE* file = std::fopen(hal::fs::path(virtualPath).c_str(), "rb");
    if (file == nullptr) return false;
    out.clear();
    uint8_t chunk[1024];
    size_t got = 0;
    bool ok = true;
    while ((got = std::fread(chunk, 1, sizeof chunk, file)) > 0) {
        if (out.size() + got > maxBytes) {
            ok = false;
            break;
        }
        out.insert(out.end(), chunk, chunk + got);
    }
    ok = ok && !std::ferror(file);
    std::fclose(file);
    return ok;
}

bool parsePbm(const std::vector<uint8_t>& file, int width, int height, std::vector<uint8_t>& bits) {
    if (file.size() < 2 || file[0] != 'P' || file[1] != '4') return false;
    size_t i = 2;
    int w = 0, h = 0;
    if (!pbmNumber(file, i, w) || !pbmNumber(file, i, h) || w != width || h != height) return false;
    // Exactly one whitespace character ends the header.
    if (i >= file.size() || !std::isspace(file[i])) return false;
    ++i;
    size_t bytes = static_cast<size_t>((width + 7) / 8) * height;
    if (file.size() - i != bytes) return false;
    bits.assign(file.begin() + static_cast<std::ptrdiff_t>(i), file.end());
    return true;
}

bool readPackage(const std::string& dir, Package& out, std::string& error) {
    std::vector<uint8_t> bytes;
    if (!readFile(dir + "/manifest.json", kMaxManifestBytes, bytes)) {
        error = "manifest.json missing or larger than " + std::to_string(kMaxManifestBytes) + " bytes";
        return false;
    }
    bool ok = false;
    core::Json manifest = core::Json::parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), &ok);
    if (!ok || !manifest.isObject()) {
        error = "manifest.json is not a JSON object";
        return false;
    }
    // An app built for a newer host would call imports this one lacks.
    int64_t api = manifest["api"].asInt(-1);
    if (api < 1 || api > kApiLevel) {
        error = "manifest api must be 1 to " + std::to_string(kApiLevel);
        return false;
    }
    out.api = static_cast<int>(api);
    if (!core::readAppRoutes(manifest["routes"], out.routes) || (api < 2 && !out.routes.empty())) {
        error = "routes need api 2 and must map up to " + std::to_string(core::kMaxAppRoutes) +
                " names of a-z, 0-9 and '_' to screens 1 to " + std::to_string(core::kMaxAppRouteScreen);
        return false;
    }
    out.version = manifest["version"].asString();
    if (!core::validAppVersion(out.version)) {
        error = "version must be MAJOR.MINOR.PATCH";
        return false;
    }
    if (const core::Json& permissions = manifest["permissions"];
        !permissions.isNull() && (!permissions.isArray() || permissions.size() > 0)) {
        error = "permissions are not supported yet";
        return false;
    }
    out.id = manifest["id"].asString();
    // The directory is <id>, or <id>.<gen> from the store.
    std::string_view named = std::string_view(dir).substr(dir.find_last_of('/') + 1);
    if (size_t dot = named.find_last_of('.');
        dot != std::string_view::npos && dot + 1 < named.size() &&
        std::all_of(named.begin() + dot + 1, named.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        named = named.substr(0, dot);
    }
    if (!core::validAppId(out.id) || named != out.id) {
        error = "id must be at most " + std::to_string(core::kMaxAppIdLength) +
                " bytes of a-z, 0-9 and '-' in parts joined by dots (owner.app), the last "
                "not digits only, and name the directory";
        return false;
    }
    if (!core::readAppName(manifest["name"], out.nameZh, out.nameEn)) {
        error = "name must map language tags to 1 to " + std::to_string(core::kMaxAppNameBytes) + " bytes, with \"en\"";
        return false;
    }
    if (!readFile(dir + "/icon.pbm", core::kMaxAppIconBytes, bytes) || !parsePbm(bytes, kGlyphSize, kGlyphSize, out.glyphBits)) {
        error = "icon.pbm must be a " + std::to_string(kGlyphSize) + " x " + std::to_string(kGlyphSize) + " binary PBM";
        return false;
    }
    out.glyph = {out.glyphBits.data(), kGlyphSize, kGlyphSize};
    out.dir = dir;
    return true;
}

namespace {

// What one read of kAppsDir found.
struct Scan {
    bool listed = false;
    std::vector<Package> packages;  // in order of id
};

Scan scanApps() {
    Scan scan;
    std::vector<hal::fs::Entry> entries;
    if (!hal::fs::list(kAppsDir, entries)) return scan;
    scan.listed = true;
    // The store's apps, then each directory a developer named after an id the
    // store did not install. A generation the store no longer names (<id>.<gen>)
    // is left out: the store deletes it.
    std::vector<std::string> dirs;
    std::set<std::string> ids;
    for (const svc::store::Installed& app : svc::store::installed()) {
        dirs.push_back(app.dir);
        ids.insert(app.id);
    }
    for (const hal::fs::Entry& entry : entries) {
        if (!entry.directory || ids.contains(entry.name)) continue;
        if (core::validAppId(entry.name)) {
            dirs.push_back(std::string(kAppsDir) + "/" + entry.name);
        } else if (size_t dot = entry.name.find_last_of('.');
                   dot == std::string::npos || dot + 1 == entry.name.size() ||
                   entry.name.find_first_not_of("0123456789", dot + 1) != std::string::npos ||
                   !core::validAppId(std::string_view(entry.name).substr(0, dot))) {
            // Not <id>.<gen> either: a developer's directory misnamed.
            std::fprintf(stderr, "wasm: %s/%s: a package's directory is named after its id (owner.app)\n", kAppsDir,
                         entry.name.c_str());
        }
    }
    for (const std::string& dir : dirs) {
        Package package;
        std::string error;
        if (!readPackage(dir, package, error)) {
            std::fprintf(stderr, "wasm: %s: %s\n", dir.c_str(), error.c_str());
            continue;
        }
        scan.packages.push_back(std::move(package));
    }
    std::sort(scan.packages.begin(), scan.packages.end(), [](const Package& a, const Package& b) { return a.id < b.id; });
    return scan;
}

// Every package read so far that a table row or a running app still holds.
std::vector<std::weak_ptr<const Package>> gKnown;
uint32_t gMade = 0;  // packages read into new ones since boot, the boot's own read included

size_t livePackages() {
    std::erase_if(gKnown, [](const auto& known) { return known.expired(); });
    return gKnown.size();
}

// Puts what a scan found in the app table. UI thread, or before sys::boot().
void applyScan(std::vector<Package> found) {
    // A row holds its package (what id, names and glyph point into) through its
    // makeRoot, and a running app through its session, so a package replaced by
    // an update is freed once the table has moved on and the app closed. One
    // read again unchanged is reused.
    livePackages();
    std::vector<sys::AppInfo> rows;
    for (Package& package : found) {
        std::shared_ptr<const Package> p;
        for (const auto& known : gKnown) {
            std::shared_ptr<const Package> k = known.lock();
            if (k != nullptr && k->dir == package.dir && k->version == package.version && k->nameZh == package.nameZh &&
                k->nameEn == package.nameEn && k->glyphBits == package.glyphBits && k->routes == package.routes && k->api == package.api) {
                p = std::move(k);
                break;
            }
        }
        if (p == nullptr) {
            auto made = std::make_shared<Package>(std::move(package));
            made->glyph.data = made->glyphBits.data();
            for (const auto& route : made->routes) made->routeNames.push_back(route.first.c_str());
            p = made;
            gKnown.push_back(p);
            ++gMade;
        }
        rows.push_back({.id = p->id.c_str(),
                        .nameZh = p->nameZh.c_str(),
                        .nameEn = p->nameEn.c_str(),
                        .glyph = &p->glyph,
                        .makeRoot = [p] { return makeRoot(p); },
                        .drawIcon = nullptr,
                        .dock = false,
                        .openRoute = p->routes.empty() ? nullptr : openRoute,
                        .routes = p->routeNames,
                        .followsLanguage = true});
    }
    sys::setInstalledApps(std::move(rows));
}

// One scan at a time: rescans asked for while one runs make one more scan
// after it, never a worker job each. UI thread only.
bool gScanning = false;
bool gScanAgain = false;
std::string gScanError;  // why the last rescan left the table as it was, "" when it did not

void registerOnce() {
    static bool registered = false;
    if (registered) return;
    registered = true;
    registerConsole();
    sys::console::addStateHook([](sys::console::Fields& f) {
        f.flag("appsScanning", gScanning);
        f.text("appsScanError", gScanError);
        f.number("appsPackages", static_cast<long long>(livePackages()));
        f.number("appsPackagesMade", gMade);
        svc::store::Snapshot store = svc::store::snapshot();
        static constexpr const char* kPhases[] = {"idle", "checking", "downloading", "installing", "removing"};
        f.text("storePhase", kPhases[static_cast<int>(store.phase)]);
        f.text("storeFailure", svc::store::failureName(store.failure));
        f.number("storeSerial", store.haveCatalog ? store.catalog.serial : 0);
        std::string installed;
        for (const svc::store::Installed& app : store.installed) installed += (installed.empty() ? "" : " ") + app.id + "@" + app.version;
        f.text("storeInstalled", installed);
    });
    // The store without its app: `store refresh`, `store install ID`, `store
    // remove ID`, `store cancel`. Answers once the operation has started; `state` shows
    // storePhase until it is done, then storeFailure.
    sys::console::registerCommand("store", [](const sys::console::Args& args, sys::console::Writer& out) {
        std::string verb = args.size() > 1 ? std::string(args[1]) : "";
        std::string id = args.size() > 2 ? std::string(args[2]) : "";
        if (verb == "cancel") {
            svc::store::cancel();
            return out.line("OK");
        }
        bool started = verb == "refresh"   ? svc::store::refresh()
                       : verb == "install" ? !id.empty() && svc::store::install(id)
                       : verb == "remove"  ? !id.empty() && svc::store::remove(id)
                                           : false;
        out.line(started ? "OK" : "ERR store refresh | install ID | remove ID | cancel, one at a time");
    });
}

}  // namespace

bool installApps() {
    registerOnce();
    svc::store::prepare();
    svc::store::onInstalledChanged(rescanApps);
    Scan scan = scanApps();
    if (!scan.listed) return false;
    applyScan(std::move(scan.packages));
    return true;
}

void rescanApps() {
    if (gScanning) {
        gScanAgain = true;
        return;
    }
    gScanning = true;
    auto scan = std::make_shared<Scan>();
    sys::async([scan] { *scan = scanApps(); },
               [scan] {
                   gScanning = false;
                   if (std::exchange(gScanAgain, false)) return rescanApps();  // what it read may be stale
                   if (!scan->listed) {
                       gScanError = std::string(kAppsDir) + " cannot be listed";
                       std::fprintf(stderr, "wasm: %s; the app table is unchanged\n", gScanError.c_str());
                       return;
                   }
                   gScanError.clear();
                   applyScan(std::move(scan->packages));
               });
}

}  // namespace wasm
