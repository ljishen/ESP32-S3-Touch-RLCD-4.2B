// Installed apps on disk: one directory per app under /data/apps, holding
//   manifest.json  {"id": "counter", "api": 1, "name": {"zh": "计数器", "en": "Counter"}}
//   app.wasm       the module (runtime.h)
//   icon.pbm       the 30 x 30 glyph as a binary PBM (P4); its black pixels are
//                  drawn in paper on the ink squircle, like the built-in glyphs
// The directory is named after the id. Nothing checks a signature yet: these are
// apps the owner put there.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gfx/canvas.h"

namespace wasm {

inline constexpr const char* kAppsDir = "/data/apps";
inline constexpr int kApiVersion = 1;         // the import modules' version, rlcd_*_v1
inline constexpr size_t kMaxIdLength = 32;
inline constexpr size_t kMaxNameBytes = 48;   // a label under a 92 px wide grid cell
inline constexpr size_t kMaxManifestBytes = 4096;

struct Package {
    std::string id;
    std::string nameZh;
    std::string nameEn;
    std::string dir;                  // virtual path, e.g. /data/apps/counter
    std::vector<uint8_t> glyphBits;   // row-major, MSB first, rows padded to bytes
    gfx::Bitmap glyph{};              // points into glyphBits
};

// Reads the manifest and icon of the package in `dir` (a virtual path); the
// module is read when the app launches. False with the reason in `error`.
bool readPackage(const std::string& dir, Package& out, std::string& error);
// Reads a whole file of at most maxBytes. False if it is missing, unreadable or larger.
bool readFile(const std::string& virtualPath, size_t maxBytes, std::vector<uint8_t>& out);
// Parses a binary PBM of exactly width x height pixels.
bool parsePbm(const std::vector<uint8_t>& file, int width, int height, std::vector<uint8_t>& bits);

// Adds the packages in kAppsDir to the app table (sys::setInstalledApps), in
// order of id. Call before sys::boot(). A package that cannot be read is left
// out with a line on stderr.
void installApps();

}  // namespace wasm
