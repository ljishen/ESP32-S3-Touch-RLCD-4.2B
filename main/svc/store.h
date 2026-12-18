// The app store: fetches the signed catalog (store_catalog.h), installs,
// updates and removes apps in /data, and keeps what is installed. Thread-safe;
// the transfers run in the background (sys::transfer), one operation at a time.
//
// On /data:
//   apps/<id>.<gen>/      a package the store installed (manifest.json,
//                         icon.pbm, app.wasm). gen counts up with every
//                         install, so an update never writes into the
//                         directory an app was read from
//   store-a, store-b      the index: the generation and version of each app
//                         installed, the newest catalog serial accepted and the
//                         next generation, with a sequence number and a CRC-32.
//                         The newer valid file counts. A change is written over
//                         the older one, so power lost mid-write leaves the
//                         other whole: writing it is the commit
//   apps/<id>/            a package copied there by hand (development); the
//                         store leaves it alone, and an installed generation of
//                         the same id is shown in its place
//   appdata/<id>/         the app's saved data; removing the app deletes it
// A directory <id>.<gen> that the index does not name (a download cut short,
// the generation an update replaced, a removed app) is deleted at boot, before
// the app table is read, or earlier when an install is short of space.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "svc/store_catalog.h"

namespace svc::store {

// Assets of the GitHub release tagged "store": catalog.json, catalog.sig and
// each package file as <id>-<version>-<file> (tools/store_publish.py).
inline constexpr const char* kReleaseUrl = "https://github.com/ljishen/ESP32-S3-Touch-RLCD-4.2B/releases/download/store/";

// Reads the index and deletes the generations it does not name. At boot,
// before the app table is read (wasm::installApps).
void prepare();

struct Installed {
    std::string id;
    std::string version;
    std::string dir;  // /data/apps/<id>.<gen>
};
// What the store installed, in order of id.
std::vector<Installed> installed();

enum class Phase : uint8_t { Idle, Checking, Downloading, Installing, Removing };
enum class Failure : uint8_t {
    None,
    Network,       // a download failed
    BadSignature,  // the catalog is not signed by a key the firmware holds
    BadCatalog,    // signed but out of shape
    OldCatalog,    // older than one accepted before
    NotListed,     // no catalog yet, or the app is not in it
    Revoked,
    NeedsUpdate,   // the app needs a newer API level than this firmware's
    Corrupt,       // a file's size or SHA-256 is not the catalog's
    NoSpace,
    Storage,       // writing to /data failed
    Cancelled,
};
const char* failureName(Failure failure);

struct Snapshot {
    uint32_t version = 0;  // bumps with every change
    Phase phase = Phase::Idle;
    std::string busyId;               // the app being installed or removed
    float progress = 0;               // of the download, 0..1
    bool cancelling = false;          // cancel() was asked; a connection being made ends first
    Failure failure = Failure::None;  // of the last operation
    std::string lastId;               // the app it was for; empty for a refresh
    bool haveCatalog = false;         // since boot
    Catalog catalog;
    std::vector<Installed> installed;
};
Snapshot snapshot();
uint32_t version();

// The Store app's route to an app's page is this, then the id; and to the
// page's preview of the screenshots, that then kPreviewRoute.
inline constexpr char kAppPageRoute[] = "app/";
inline constexpr char kPreviewRoute[] = "/preview";

// Each starts in the background and returns at once; false while another runs. A
// transfer (sys::transfer) lasts up to kGiveUpMs (store.cpp) without a new byte
// for each file, or until cancel().
bool refresh();                       // fetches and checks the catalog
// refresh() when there is no catalog yet or it came longer ago than that. The
// service itself does so daily once it has one or an app is installed, so that a
// revoked one goes and the assistant does not offer what is long gone.
inline constexpr uint32_t kShownForMs = 4 * 3'600'000;  // before the Store app asks again
bool refreshIfOld(uint32_t ageMs = kShownForMs);
bool install(const std::string& id);  // installs or updates to the catalog's version
// Removes the app and what it saved (svc/appdata.h). `done`, when given, runs on the UI thread
// with the result once the removal has ended (not when this returns false).
bool remove(const std::string& id, std::function<void(Failure)> done = {});
// Downloads the listing's icon.pbm (sys::transfer) and checks it against the
// catalog's size and SHA-256; `done` runs on the UI thread with the file, or
// empty when that failed. One attempt, of at most a connection's timeout. It is
// no operation: one running does not cancel it.
void fetchIcon(const Listing& listing, std::function<void(std::string)> done);
// An icon in icons.bin: where it starts (Listing::iconAt) and its icon.pbm.
struct IconPiece {
    uint32_t at = 0;
    FileRef file;
};
// The catalog's icons.bin, `file` as the catalog gives it, fetched and
// checked as fetchIcon fetches an icon. `done` gets the file (empty when that
// failed) and those of `pieces` whose bytes in it are their size and SHA-256
// and a 30 x 30 PBM: checked on the worker, as hashing every icon took about
// 24 ms of the UI thread's 31 ms frame for 79 of them on the board.
void fetchIcons(const FileRef& file, std::vector<IconPiece> pieces,
                std::function<void(std::string, std::vector<IconPiece>)> done);
// The listing's details.json, fetched, checked and parsed as fetchIcon fetches
// an icon; null when that failed or the listing has none.
void fetchDetails(const Listing& listing, std::function<void(std::shared_ptr<const Details>)> done);
// A screenshot as fetched: the PBM file, kept whole in one block in PSRAM
// (kMaxScreenshotBytes is reserved first, so it is never a small block in
// internal RAM), and where its pixel rows start in it: kScreenshotBitsBytes in
// gfx::Bitmap's layout.
struct Screenshot {
    std::string file;
    size_t bits = 0;
};
// Screenshot `index` (from 0) of the listing's details, `file` as they give
// it, fetched and checked as fetchIcon fetches an icon; null when that failed
// or it is not a kScreenshotWidth x kScreenshotHeight binary PBM.
void fetchScreenshot(const Listing& listing, size_t index, const FileRef& file,
                     std::function<void(std::shared_ptr<const Screenshot>)> done);
// Stops a check or download at its next chunk or pause, or once the connection it
// is making is made or given up (seconds), or its turn comes behind a firmware
// download (minutes): Snapshot::cancelling until then. The operation ends Cancelled
// with nothing installed. Writing to /data, once begun, is not stopped.
void cancel();

// Called on the UI thread after the installed apps changed (the app table
// must be read again). Set once, by wasm.
void onInstalledChanged(std::function<void()> changed);

}  // namespace svc::store
