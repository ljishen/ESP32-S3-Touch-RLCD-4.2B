// The store's catalog: what it offers, signed once as a whole (tools/store_publish.py
// writes it). Parsing and checking only; the store fetches it.
//
//   catalog.json  {"format": 1, "serial": N, "revoked": [{"id", "version"}],
//                  "apps": [{"id", "version", "api", "name": {...},
//                            "files": {"manifest.json": {"size", "sha256"},
//                                      "app.wasm": {...}, "icon.pbm": {...}}}]}
//   catalog.sig   ECDSA P-256 over the exact bytes of catalog.json, r then s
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

inline constexpr size_t kMaxCatalogBytes = 64 * 1024;
inline constexpr size_t kMaxCatalogApps = 128;
inline constexpr size_t kMaxRevoked = 256;
inline constexpr int kMaxApi = 1000;  // the highest API level a listing may need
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
inline constexpr size_t kIconFile = 1;  // the Store's rows fetch it alone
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
    std::array<FileRef, kPackageFiles.size()> files;  // as kPackageFiles
    uint32_t bytes() const;                             // all its files
};

struct Catalog {
    int64_t serial = 0;
    std::vector<Listing> apps;  // by id
    std::vector<std::pair<std::string, std::string>> revoked;  // id, version

    const Listing* find(std::string_view id) const;
    bool isRevoked(std::string_view id, std::string_view version) const;
};

// True when `signature` (64 bytes) is one of the firmware's keys' over `text`.
bool verifySignature(std::string_view text, std::string_view signature);
// Parses a catalog whose signature was checked. False with the reason in `error`
// for anything out of shape or bounds: one bad listing refuses the whole catalog.
bool parseCatalog(std::string_view text, Catalog& out, std::string& error);

}  // namespace svc::store
