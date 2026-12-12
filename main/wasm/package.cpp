#include "wasm/package.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <deque>
#include <string>

#include "core/json.h"
#include "hal/storage.h"
#include "sys/app.h"
#include "wasm/screen.h"

namespace wasm {

namespace {

constexpr int kGlyphSize = 30;

bool validId(const std::string& id) {
    if (id.empty() || id.size() > kMaxIdLength) return false;
    return std::all_of(id.begin(), id.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
}

bool validName(const std::string& name) {
    return !name.empty() && name.size() <= kMaxNameBytes;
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
    if (manifest["api"].asInt(-1) != kApiVersion) {
        error = "manifest api is not " + std::to_string(kApiVersion);
        return false;
    }
    out.id = manifest["id"].asString();
    if (!validId(out.id) || dir.substr(dir.find_last_of('/') + 1) != out.id) {
        error = "id must be 1 to " + std::to_string(kMaxIdLength) + " of a-z, 0-9 and '-', and name the directory";
        return false;
    }
    out.nameZh = manifest["name"]["zh"].asString();
    out.nameEn = manifest["name"]["en"].asString();
    if (!validName(out.nameZh) || !validName(out.nameEn)) {
        error = "name.zh and name.en must be 1 to " + std::to_string(kMaxNameBytes) + " bytes";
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

void installApps() {
    registerConsole();
    // The table points at these for the rest of the program; a deque never moves them.
    static std::deque<Package> packages;
    std::vector<hal::fs::Entry> entries;
    if (!hal::fs::list(kAppsDir, entries)) return;
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    std::vector<sys::AppInfo> rows;
    for (const hal::fs::Entry& entry : entries) {
        if (!entry.directory) continue;
        Package package;
        std::string error;
        std::string dir = std::string(kAppsDir) + "/" + entry.name;
        if (!readPackage(dir, package, error)) {
            std::fprintf(stderr, "wasm: %s: %s\n", dir.c_str(), error.c_str());
            continue;
        }
        Package& p = packages.emplace_back(std::move(package));
        p.glyph.data = p.glyphBits.data();
        rows.push_back({.id = p.id.c_str(),
                        .nameZh = p.nameZh.c_str(),
                        .nameEn = p.nameEn.c_str(),
                        .glyph = &p.glyph,
                        .makeRoot = [&p] { return makeRoot(p); },
                        .drawIcon = nullptr,
                        .dock = false});
    }
    sys::setInstalledApps(std::move(rows));
}

}  // namespace wasm
