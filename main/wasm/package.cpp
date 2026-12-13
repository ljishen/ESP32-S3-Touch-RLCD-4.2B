#include "wasm/package.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>

#include "core/json.h"
#include "hal/storage.h"
#include "sys/app.h"
#include "sys/console.h"
#include "sys/runtime.h"
#include "wasm/screen.h"

namespace wasm {

namespace {

constexpr int kGlyphSize = 30;

}  // namespace

bool validId(std::string_view id) {
    if (id.size() > kMaxIdLength) return false;
    size_t dots = 0, run = 0;
    for (char c : id) {
        if (c == '.') {
            if (run == 0) return false;
            ++dots;
            run = 0;
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') {
            ++run;
        } else {
            return false;
        }
    }
    return dots > 0 && run > 0;
}

namespace {

// MAJOR.MINOR.PATCH, each part 1 to 9 digits without a leading zero: what
// svc::update::compareVersions orders, and one spelling for each version.
bool validVersion(const std::string& version) {
    int parts = 0;
    size_t digits = 0;
    char first = 0;
    for (char c : version) {
        if (c >= '0' && c <= '9') {
            if (digits == 0) first = c;
            if (++digits > 9 || (digits == 2 && first == '0')) return false;
        } else if (c != '.' || digits == 0 || ++parts == 3) {
            return false;
        } else {
            digits = 0;
        }
    }
    return parts == 2 && digits > 0;
}

bool validName(const core::Json& name) {
    return name.isString() && !name.asString().empty() && name.asString().size() <= kMaxNameBytes;
}

// A language tag as BCP 47 spells one: a 2- or 3-letter language in lower
// case, then optional subtags of letters and digits (zh, en, pt-BR, zh-Hant).
bool validLanguageTag(std::string_view tag) {
    size_t part = 0, run = 0;
    for (char c : tag) {
        if (c == '-') {
            if (run == 0 || (part == 0 && run < 2)) return false;
            ++part;
            run = 0;
        } else if (part == 0 ? (c >= 'a' && c <= 'z')
                             : ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            if (++run > (part == 0 ? 3u : 8u)) return false;
        } else {
            return false;
        }
    }
    return run >= (part == 0 ? 2u : 1u);
}

bool sameLetters(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

// How well a valid tag names the Simplified Chinese the host shows, best first:
// 0 "zh", 1 a Hans script (zh-Hans, zh-Hans-CN), 2 a region that writes it
// (zh-CN, zh-SG, zh-MY); -1 for anything else (zh-Hant, zh-TW, zh-HK, other languages).
int simplifiedChineseRank(std::string_view tag) {
    if (tag == "zh") return 0;
    if (tag.substr(0, 3) != "zh-") return -1;
    std::string_view rest = tag.substr(3);
    std::string_view first = rest.substr(0, rest.find('-'));
    if (sameLetters(first, "hans")) return 1;
    if (sameLetters(first, "cn") || sameLetters(first, "sg") || sameLetters(first, "my")) return 2;
    return -1;
}

// name: the label under the icon by language tag. "en" is required and is
// shown for any language the map lacks. The Chinese label comes from "zh", else
// from a Simplified Chinese tag (simplifiedChineseRank); other tags are checked
// and kept out of the table.
bool readName(const core::Json& name, Package& out) {
    if (!name.isObject() || !validName(name["en"])) return false;
    int best = -1;
    for (const auto& [tag, label] : name.members()) {
        if (!validLanguageTag(tag) || !validName(label)) return false;
        int rank = simplifiedChineseRank(tag);
        if (rank >= 0 && (best < 0 || rank < best)) {
            best = rank;
            out.nameZh = label.asString();
        }
    }
    out.nameEn = name["en"].asString();
    if (best < 0) out.nameZh = out.nameEn;
    return true;
}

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
    if (int64_t api = manifest["api"].asInt(-1); api < 1 || api > kApiLevel) {
        error = "manifest api must be 1 to " + std::to_string(kApiLevel);
        return false;
    }
    out.version = manifest["version"].asString();
    if (!validVersion(out.version)) {
        error = "version must be MAJOR.MINOR.PATCH";
        return false;
    }
    if (const core::Json& permissions = manifest["permissions"];
        !permissions.isNull() && (!permissions.isArray() || permissions.size() > 0)) {
        error = "permissions are not supported yet";
        return false;
    }
    out.id = manifest["id"].asString();
    if (!validId(out.id) || dir.substr(dir.find_last_of('/') + 1) != out.id) {
        error = "id must be at most " + std::to_string(kMaxIdLength) +
                " bytes of a-z, 0-9 and '-' in parts joined by dots (owner.app), and name the directory";
        return false;
    }
    if (!readName(manifest["name"], out)) {
        error = "name must map language tags to 1 to " + std::to_string(kMaxNameBytes) + " bytes, with \"en\"";
        return false;
    }
    if (!readFile(dir + "/icon.pbm", 1024, bytes) || !parsePbm(bytes, kGlyphSize, kGlyphSize, out.glyphBits)) {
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
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    for (const hal::fs::Entry& entry : entries) {
        if (!entry.directory) continue;
        Package package;
        std::string error;
        std::string dir = std::string(kAppsDir) + "/" + entry.name;
        if (!readPackage(dir, package, error)) {
            std::fprintf(stderr, "wasm: %s: %s\n", dir.c_str(), error.c_str());
            continue;
        }
        scan.packages.push_back(std::move(package));
    }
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
                k->nameEn == package.nameEn && k->glyphBits == package.glyphBits) {
                p = std::move(k);
                break;
            }
        }
        if (p == nullptr) {
            auto made = std::make_shared<Package>(std::move(package));
            made->glyph.data = made->glyphBits.data();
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
    });
}

}  // namespace

bool installApps() {
    registerOnce();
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
