// The interface between the shell and the apps: what an app is, and the shell
// services an app may call. UI thread only.
//
// An app is one row of the table in apps/registry.cpp. The shell creates a
// ui::NavStack for the app that is opened, pushes the Screen returned by makeRoot()
// as its root, and keeps the stack alive while the app is suspended (at Home or on
// StandBy). Opening a different app destroys it. Screens reach their stack through
// ui::Screen::nav() and push further screens themselves.
//
// Safe area: the stack covers the whole 400 x 300 screen with insets of
// kAppInsetTop (status bar) and kAppInsetBottom (home indicator), so
// Screen::contentRect() is already the usable area. The shell draws the status bar
// and the home indicator over the app; a screen that fills the display (a photo)
// calls setChromeHidden(true) while it is visible.
//
// The bottom 32 px, the left 16 px and the top-right corner start system gestures
// (Home, Back, Control Center); keep controls that need a drag out of them. A
// tap there still reaches the app; a pull away from the edge may be taken by the
// system, and so is a long press on the home indicator (the bottom 16 px).
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "core/geom.h"
#include "gfx/canvas.h"
#include "ui/metrics.h"
#include "ui/nav_stack.h"
#include "ui/screen.h"
#include "ui/sheet.h"
#include "ui/view.h"

namespace sys {

inline constexpr int kAppInsetTop = ui::metrics::kStatusBarHeight;
inline constexpr int kAppInsetBottom = 12;

struct AppInfo {
    const char* id;      // built-in: "clock", "calendar", ... with no dot; installed: "owner.app"
    const char* nameZh;  // label under the icon
    const char* nameEn;
    const gfx::Bitmap* glyph;  // 30 px, drawn in paper on the ink squircle
    // Root screen of the app's NavStack. Called each time the app is launched cold.
    std::function<std::unique_ptr<ui::Screen>()> makeRoot;
    // Optional live icon (Calendar's date, Clock's hands): draws the whole 54 x 54
    // icon into `rect`. Null = ink squircle with the glyph. It is redrawn when the
    // minute changes.
    void (*drawIcon)(gfx::Canvas&, core::Rect rect);
    bool dock;  // in the dock (no label) instead of the grid
    // Optional deep link: called after the app has come to the foreground (freshly
    // launched or resumed) when openApp() was given a route. Unknown routes are ignored.
    void (*openRoute)(ui::NavStack& nav, const char* route) = nullptr;
    // Optional: the route that leads back to where the app is now, "" for its root.
    // Screens hold their strings, so the shell relaunches the visible app when the
    // language changes (unless followsLanguage), and opens this route so that the
    // user stays in place.
    std::string (*route)(const ui::NavStack& nav) = nullptr;
    // Every route openRoute handles. The shell offers them to the assistant
    // (self.screen.open), so a page left out here cannot be opened by voice.
    std::span<const char* const> routes = {};
    // Its screens rebuild their own text when the language changes (installed
    // apps describe each screen again), so the shell keeps the app, with its
    // state and its screens, instead of relaunching it.
    bool followsLanguage = false;

    const char* name() const;  // in the current language
};

// The app table: built-in apps, then installed ones. Home lays out the grid apps
// by id (sys/shell/home_layout.h); the dock apps are its dock, left to right.
// Defined in apps/registry.cpp.
const std::vector<AppInfo>& apps();
const AppInfo* findApp(const char* id);  // null for an unknown id
// Apps installed on the device (main/wasm), in the table after the built-in ones;
// Home places them by id on its pages. None whose id lacks a dot is kept
// (owner.app; built-in ids have none). A row owns what it points to (through
// its makeRoot). Called again after the table is in use (on the UI thread), it
// rebuilds the table, calls the onAppsChanged listener and then frees the old
// rows, so a pointer into the table, or into a row's strings and glyph, is good
// until that listener returns.
void setInstalledApps(std::vector<AppInfo> installed);
// The shell's: finds its apps again by id in the new table.
void onAppsChanged(std::function<void()> changed);
// Counts the table's rebuilds: a screen holding a row's glyph or strings
// compares it in tick(), which runs before the next draw, and lets go.
uint32_t appsVersion();

// The standard icon: ink squircle with `glyph` centred in paper.
void drawAppIcon(gfx::Canvas& c, core::Rect rect, const gfx::Bitmap& glyph);
// An app's icon as Home shows it (live if it has drawIcon).
void drawAppIcon(gfx::Canvas& c, core::Rect rect, const AppInfo& app);

// --- Shell services -------------------------------------------------------------
// All of these are no-ops before sys::boot() has created the shell.

// Brings an app to the foreground from any scene: resumes it if it is the suspended
// one, otherwise launches it (destroying the previous app). `route` is passed to the
// app's openRoute. Returns false for an unknown id.
bool openApp(const char* id, const char* route = nullptr);
// Id of the app in the foreground, or "" at Home and on StandBy.
const char* foregroundApp();
// Destroys app `id` if it is in the foreground (going Home) or suspended: an
// installed app that has stopped. Safe to call from the app's own callbacks.
void quitApp(const char* id);

// Alerts, action sheets and sheets presented above the current app, below the
// system overlays. Modals are dismissed when the app leaves the foreground.
ui::ModalHost& modals();

// Hides the status bar and home indicator over the current app (a photo shown full
// screen). Reset when the app leaves the foreground.
void setChromeHidden(bool hidden);
// Hides the status bar only, over the current app (a game's canvas); the home
// indicator stays. Reset when the app leaves the foreground.
void setStatusBarHidden(bool hidden);
// Over the current app (a game's canvas): a pull up from the bottom edge (Home)
// or in from the left (Back) only shows a hint the first time; another while
// the hint shows (kExitHintMs) goes through. Reset when the app leaves the foreground.
void setExitGuard(bool guarded);
inline constexpr uint32_t kExitHintMs = 2000;

// Counts as a touch for auto-lock: call while something the user is watching would
// be cut off by StandBy (a slideshow). Playback of audio does not need it.
void noteUserActivity();

}  // namespace sys
