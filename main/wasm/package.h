// Installed apps on disk: one directory per app under /data/apps, holding
//   manifest.json  {"id": "example.counter", "version": "1.0.0", "api": 1,
//                   "name": {"zh": "计数器", "en": "Counter"}}
//                  id       parts of a-z, 0-9 and '-' joined by dots, at least
//                           one dot (owner.app), the last part not digits only,
//                           at most core::kMaxAppIdLength bytes
//                           (core/app_manifest.h). Built-in apps have no dot,
//                           so a firmware that adds one never takes an
//                           installed app's id
//                  version  the app's own, MAJOR.MINOR.PATCH, to tell releases apart
//                  api      the lowest host API level the app needs (kApiLevel)
//                  name     the label under the icon by BCP 47 language tag
//                           ("zh", "en", "pt-BR"), each 1 to core::kMaxAppNameBytes.
//                           "en" is required and is shown for a language the
//                           map lacks; a language the system adds later needs
//                           only a new key. Chinese is shown from "zh", or
//                           from zh-Hans, zh-CN and the like
//                  routes   API level 2, optional: {"name": screen, ...}, pages
//                           the assistant can open (core::readAppRoutes)
//                  permissions  reserved: absent or [] until the host grants any;
//                           a package that asks for one is refused
//   app.wasm       the module (runtime.h)
//   icon.pbm       the 30 x 30 glyph as a binary PBM (P4); its black pixels are
//                  drawn in paper on the ink squircle, like the built-in glyphs
// The directory is named after the id: /data/apps/<id> for one the owner copied
// there, /data/apps/<id>.<gen> for one the store installed (svc/store.h), whose
// catalog is signed. Where both exist the store's is used.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/app_manifest.h"
#include "gfx/canvas.h"

namespace wasm {

inline constexpr const char* kAppsDir = core::kAppsDir;
// The API level this host offers (core::kAppApiLevel): an app built for any
// level up to it runs; the import modules keep the suffix of the level that
// added them (rlcd_*_v1).
inline constexpr int kApiLevel = core::kAppApiLevel;
inline constexpr size_t kMaxManifestBytes = core::kMaxAppManifestBytes;

struct Package {
    std::string id;
    std::string version;
    int api = 1;  // the lowest level it needs
    std::string nameZh;  // name["zh"], else zh-Hans or zh-CN and the like, else name["en"]
    std::string nameEn;
    std::string dir;                  // virtual path, e.g. /data/apps/example.counter
    std::vector<uint8_t> glyphBits;   // row-major, MSB first, rows padded to bytes
    gfx::Bitmap glyph{};              // points into glyphBits
    core::AppRoutes routes;           // name, screen
    std::vector<const char*> routeNames;  // into routes, for AppInfo::routes; set where the package stays
};

// Reads the manifest and icon of the package in `dir` (a virtual path); the
// module is read when the app launches. False with the reason in `error`.
bool readPackage(const std::string& dir, Package& out, std::string& error);
// Reads a whole file of at most maxBytes. False if it is missing, unreadable or larger.
bool readFile(const std::string& virtualPath, size_t maxBytes, std::vector<uint8_t>& out);
// Parses a binary PBM of exactly width x height pixels.
bool parsePbm(const std::vector<uint8_t>& file, int width, int height, std::vector<uint8_t>& bits);

// Readies the store (svc::store::prepare) and puts the packages in kAppsDir in
// the app table (sys::setInstalledApps), in order of id; the store's changes
// rescan it. Called before sys::boot(). A package that cannot be read is
// left out with a line on stderr. False, the table untouched, when kAppsDir cannot
// be listed (it is missing or the file system failed).
bool installApps();
// The same after packages were added, updated or removed (console `rescan`),
// from the UI thread: the packages are read on a worker, then the table changes
// on the UI thread. Of rescans that overlap, the last one asked for wins.
void rescanApps();

}  // namespace wasm
