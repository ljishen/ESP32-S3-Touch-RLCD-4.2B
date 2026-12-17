// The rules an installed app's manifest follows (wasm/package.h documents
// manifest.json), in core so that services can apply them too.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core {

class Json;

// The API level this firmware offers installed apps (wasm/package.h). A level
// adds imports and never changes or removes one.
inline constexpr int kAppApiLevel = 3;
// Where installed apps live, one directory each (wasm/package.h).
inline constexpr const char* kAppsDir = "/data/apps";
inline constexpr size_t kMaxAppIdLength = 32;
inline constexpr size_t kMaxAppNameBytes = 48;  // a label under a 92 px wide grid cell
// The largest file of each kind in a package (wasm reads them, the store downloads them).
inline constexpr size_t kMaxAppManifestBytes = 4096;
inline constexpr size_t kMaxAppIconBytes = 1024;
inline constexpr size_t kMaxAppModuleBytes = 256 * 1024;
// icon.pbm is the glyph drawn in paper on the ink squircle, the size of the
// built-in ones: a binary PBM (P4) of kAppIconSize square.
inline constexpr int kAppIconSize = 30;
inline constexpr size_t kAppIconBitsBytes = (kAppIconSize + 7) / 8 * kAppIconSize;

// Parts of a-z, 0-9 and '-' joined by dots, at least one dot (owner.app), the
// last part not digits only (so that <id>.<number> never reads as an id), at
// most kMaxAppIdLength bytes. Built-in apps have no dot.
bool validAppId(std::string_view id);
// MAJOR.MINOR.PATCH, each part 1 to 9 digits without a leading zero.
bool validAppVersion(std::string_view version);
// "routes" (API level 2): pages the assistant can open, by name. Each name is
// 1 to kMaxAppRouteLength bytes of a-z, 0-9 and '_', and leads to a screen
// number from 1 to kMaxAppRouteScreen, which the system pushes over the root.
inline constexpr size_t kMaxAppRoutes = 8;  // RLCD_MAX_ROUTES in sdk/rlcd.h (wasm/runtime.h checks)
inline constexpr size_t kMaxAppRouteLength = 24;
inline constexpr int kMaxAppRouteScreen = 1000000;
using AppRoutes = std::vector<std::pair<std::string, int>>;
// Null reads as none. False for anything but an object of valid entries.
bool readAppRoutes(const Json& routes, AppRoutes& out);

// The pixel rows of a binary PBM (P4) of `width` x `height` (row-major, MSB
// first, 1 = ink, rows padded to bytes: gfx::Bitmap's layout), a view into
// `pbm`; empty when it is anything else.
std::string_view pbmBits(std::string_view pbm, int width, int height);
// pbmBits of an icon.pbm: kAppIconBitsBytes, of a kAppIconSize square.
std::string_view appIconBits(std::string_view pbm);

// A text map by BCP 47 tag, each text 1 to `maxBytes` bytes, with "en"
// required: the Chinese text (from "zh", else a Simplified Chinese tag, else
// "en") and the English one.
bool readLocalized(const Json& texts, size_t maxBytes, std::string& zh, std::string& en);
// The name map, readLocalized with kMaxAppNameBytes.
bool readAppName(const Json& name, std::string& zh, std::string& en);

}  // namespace core
