// The store's catalog: what it offers, signed once as a whole (tools/store_publish.py
// writes it). Parsing and checking only; the store fetches it.
//
//   catalog.json  {"format": 1, "serial": N, "revoked": [{"id", "version"}],
//                  "icons": {"size", "sha256"},
//                  "apps": [{"id", "version", "api", "name": {...},
//                            "subtitle": {...}, "category": "tools",
//                            "files": {"manifest.json": {"size", "sha256"},
//                                      "app.wasm": {...}, "icon.pbm": {...}},
//                            "extras": {"details.json": {"size", "sha256"}}}]}
//   catalog.sig   ECDSA P-256 over the exact bytes of catalog.json, r then s
//
// icons, subtitle, category and extras are optional, and the format stays 1: firmware from
// before them reads the keys it knows and passes over the rest. A file that is
// not part of the package goes under extras, never under files, which that
// firmware refuses unless it has exactly the three of kPackageFiles, and with
// it the whole catalog. A key of extras this firmware does not know is passed
// over the same way.
//
//   <id>-<version>-details.json  {"description": {...}, "whats_new": {...},
//                                 "screenshots": [{"size", "sha256"}, ...]},
//                  all optional; the texts by language tag as name is, up to
//                  kMaxScreenshots screenshots in order; fetched only for the
//                  app's page
//   <id>-<version>-shot-<n>.pbm  screenshot n (from 1): a binary PBM (P4) of
//                  kScreenshotWidth x kScreenshotHeight, the panel's size;
//                  fetched only while the page's preview shows
//
//   icons.bin     the apps' icon.pbm files end to end, in the order of
//                  "apps" in catalog.json: the Store's list fetches it once in
//                  place of every icon on its own. The listings' icon.pbm sizes
//                  give where each starts; when they do not add up to its
//                  size, or "icons" is out of shape, it is passed over and
//                  each icon fetched on its own. Each piece is checked against
//                  its listing's SHA-256 as well.
//
// category is one of kCategories. One this firmware does not know (a
// category added later) is passed over as none, so the app is still listed.
//
// The screenshots are listed in details.json, not in the catalog: the catalog
// is fetched whole on every check, and the details' SHA-256 in it covers them
// as well. Firmware from before them passes over the key.
//
// The firmware holds two public keys (kKeys in store_catalog.cpp): the one that
// signs, and a backup kept offline that takes over if the first is lost. Either
// signature is accepted. serial only goes up (the publisher uses the time of
// signing): a device refuses a catalog older than the newest it has accepted,
// so an old catalog served again cannot bring back a revoked version.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/app_manifest.h"

namespace svc::store {

// Every firmware in the field refuses a catalog over 64 KB, so the publisher
// keeps to it however much a newer firmware would take: raising it would let
// through catalogs that the older devices refuse whole. A listing cannot be
// made smaller either: older firmware reads each of its files' SHA-256 as hex,
// and four of them with their keys are about 380 bytes of each. So the count
// of apps is what 64 KB holds, with 4 KB for the revoked list, of listings
// whose id, zh and en names and subtitles are all at their limits, with a
// category, about 790 bytes each. Texts in more languages can still overrun it; the publisher
// refuses the catalog by its bytes then. Firmware from before this allowed
// 128 and takes any catalog this allows; this refuses one of 78 to 128 short
// listings that an older publisher could have signed.
inline constexpr size_t kMaxCatalogBytes = 64 * 1024;
inline constexpr size_t kMaxCatalogApps = 77;
inline constexpr size_t kMaxRevoked = 256;
inline constexpr int kMaxApi = 1000;  // the highest API level a listing may need
// One line under the name in the Store's rows: about 20 CJK characters.
inline constexpr size_t kMaxSubtitleBytes = 60;
// The Store's categories, in the order of its segments; the Store names them.
inline constexpr std::array<std::string_view, 4> kCategories = {"tools", "work", "games", "life"};
inline constexpr size_t kMaxDetailsBytes = 4 * 1024;
inline constexpr size_t kMaxDescriptionBytes = 1200;  // each language
inline constexpr size_t kMaxWhatsNewBytes = 400;      // each language
inline constexpr char kDetailsFile[] = "details.json";
inline constexpr size_t kMaxScreenshots = 3;
inline constexpr int kScreenshotWidth = 400;
inline constexpr int kScreenshotHeight = 300;
inline constexpr size_t kScreenshotBitsBytes = (kScreenshotWidth + 7) / 8 * kScreenshotHeight;
inline constexpr size_t kMaxScreenshotBytes = 16 * 1024;
static_assert(kMaxScreenshotBytes >= kScreenshotBitsBytes + 64, "a screenshot's PBM, header included");
// The files of a package, in the order they are fetched, each with the most
// bytes the host reads of it.
struct PackageFile {
    const char* name;
    size_t maxBytes;
};
inline constexpr std::array<PackageFile, 3> kPackageFiles = {{
    {"manifest.json", core::kMaxAppManifestBytes},
    {"icon.pbm", core::kMaxAppIconBytes},
    {"app.wasm", core::kMaxAppModuleBytes},
}};
inline constexpr size_t kIconFile = 1;  // the Store's rows fetch it alone, or in icons.bin
inline constexpr char kIconsFile[] = "icons.bin";
inline constexpr size_t kMaxIconsBytes = kMaxCatalogApps * core::kMaxAppIconBytes;
static_assert(std::string_view(kPackageFiles[kIconFile].name) == "icon.pbm");

struct FileRef {
    uint32_t size = 0;
    std::array<uint8_t, 32> sha256{};
};

struct Listing {
    std::string id;
    std::string version;
    int api = 0;
    std::string nameZh;
    std::string nameEn;
    std::string subtitleZh;  // both empty when the catalog gives none
    std::string subtitleEn;
    int category = -1;  // in kCategories; -1 for none
    std::array<FileRef, kPackageFiles.size()> files;  // as kPackageFiles
    FileRef details;                                    // size 0 when there is none
    uint32_t iconAt = 0;                                // where its icon.pbm starts in icons.bin
    uint32_t bytes() const;                             // all its package files
};

struct Catalog {
    int64_t serial = 0;
    FileRef icons;              // icons.bin; size 0 when there is none
    std::vector<Listing> apps;  // by id
    std::vector<std::pair<std::string, std::string>> revoked;  // id, version

    const Listing* find(std::string_view id) const;
    bool isRevoked(std::string_view id, std::string_view version) const;
};

// What an app's details.json says. The texts are kept end to end in one
// block of kMaxDetailsBytes, which goes to PSRAM: an allocation under
// CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL (2048) would take internal RAM, which is
// what runs out first. Moved, never copied, so the block stays one.
class Details {
public:
    Details() = default;
    Details(Details&&) = default;
    Details& operator=(Details&&) = default;
    Details(const Details&) = delete;
    Details& operator=(const Details&) = delete;

    // Empty when the file gives none.
    std::string_view description(bool chinese) const { return part(chinese ? 0 : 1); }
    std::string_view whatsNew(bool chinese) const { return part(chinese ? 2 : 3); }
    // The screenshot files, in order: shot-1.pbm first.
    size_t screenshotCount() const { return shotCount_; }
    const FileRef& screenshot(size_t i) const { return shots_[i]; }

private:
    friend bool parseDetails(std::string_view text, Details& out, std::string& error);
    std::string text_;
    std::array<std::pair<uint16_t, uint16_t>, 4> parts_{};  // offset, length in text_
    std::array<FileRef, kMaxScreenshots> shots_{};
    uint8_t shotCount_ = 0;

    std::string_view part(size_t i) const { return std::string_view(text_).substr(parts_[i].first, parts_[i].second); }
};
static_assert(kMaxDetailsBytes >= 2048 && 2 * (kMaxDescriptionBytes + kMaxWhatsNewBytes) <= kMaxDetailsBytes,
              "Details keeps its texts in one block of kMaxDetailsBytes, in PSRAM");

// True when `signature` (64 bytes) is one of the firmware's keys' over `text`.
bool verifySignature(std::string_view text, std::string_view signature);
// Parses a catalog whose signature was checked. False with the reason in `error`
// for anything out of shape or bounds: one bad listing refuses the whole catalog.
bool parseCatalog(std::string_view text, Catalog& out, std::string& error);
// Parses a details.json whose size and SHA-256 were checked against the
// catalog's. False with the reason in `error` when it is out of shape.
bool parseDetails(std::string_view text, Details& out, std::string& error);

}  // namespace svc::store
