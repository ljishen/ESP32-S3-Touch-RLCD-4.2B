// The views the shell is made of. Internal to main/sys/shell; their hooks back
// into the shell are in shell.h.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "core/l10n.h"
#include "gfx/canvas.h"
#include "svc/alarms.h"
#include "svc/assistant.h"
#include "svc/notify.h"
#include "svc/photos.h"
#include "sys/app.h"
#include "sys/runtime.h"
#include "sys/shell/home_layout.h"
#include "sys/shell/shell.h"
#include "ui/animation.h"
#include "ui/controls/button.h"
#include "ui/controls/list_view.h"
#include "ui/controls/progress.h"
#include "ui/controls/slider.h"
#include "ui/nav_stack.h"
#include "ui/scroll_view.h"
#include "ui/sheet.h"
#include "ui/view.h"

namespace sys::shell {

// --- Shared drawing (draw.cpp) ------------------------------------------------------
// The icon a service names ("timer", "music_note", "cloud_sun"), at 12, 24 or 32 px.
// Null when there is none of that name and size.
const gfx::Bitmap* iconNamed(std::string_view name, int size);
// The app a banner or activity with this icon belongs to, or null.
const char* appForIcon(std::string_view name);
// Battery outline with a level fill, 24 x 12 including the terminal nub.
inline constexpr int kBatteryWidth = 24;
inline constexpr int kBatteryHeight = 12;
void drawBattery(gfx::Canvas& c, int x, int y, int percent, gfx::Paint paint = gfx::kInk);
// Paints the four corners of `r` outside a rounded rectangle of `radius`.
void maskCorners(gfx::Canvas& c, core::Rect r, int radius, gfx::Paint paint);
// A sys::every timer that cancels itself when its owner goes away.
class Repeater {
public:
    ~Repeater() { stop(); }
    void start(uint32_t periodMs, std::function<void()> fn);
    void stop();
    bool running() const { return id_ != 0; }

private:
    TimerId id_ = 0;
};

// --- Status bar -------------------------------------------------------------------
class StatusBar : public ui::View {
public:
    StatusBar();
    // Icon name of the live activity in the pill, "" when there is none.
    const std::string& pillIcon() const { return model_.pillIcon; }
    void tick(uint32_t nowMs) override;
    void draw(gfx::Canvas& c) override;
    ui::View* hitTest(core::Point local) override;
    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override;

private:
    struct Model {
        std::string time;
        std::string pillIcon;
        std::string pillText;
        int pillKind = -1;
        int battery = -1;  // percent, -1 unknown
        int wifi = -1;     // -1 off, 0 enabled but not connected, 1..3 bars
        bool charging = false;
        bool dnd = false;
        bool alarm = false;
        bool operator==(const Model&) const = default;
    };
    Model model_;
    uint32_t seen_ = 0;  // sum of the service versions the model was built from
    Repeater second_;    // runs while a live activity is shown
    ui::PressHighlight press_;

    Model build(uint32_t nowMs) const;
    void refresh(uint32_t nowMs);
    core::Rect pillRect() const;
};

// The capsule at the bottom edge. Drawn in paper where what lies under it is ink.
class HomeIndicator : public ui::View {
public:
    HomeIndicator();
    void draw(gfx::Canvas& c) override;
    // Where a long press summons the assistant, in screen coordinates.
    static core::Rect pressRect();
};

// --- Home -------------------------------------------------------------------------
// A set of app icons that open their app when tapped: one page of the grid, or the dock.
class HomeIcons : public ui::View {
public:
    struct Placed {
        const AppInfo* app;
        core::Rect rect;  // in this view's coordinates
    };
    void set(std::vector<Placed> icons);
    void showsLabels(bool labels) { labels_ = labels; }
    void draw(gfx::Canvas& c) override;
    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override;

private:
    core::Rect target(size_t i) const;

    std::vector<Placed> icons_;
    bool labels_ = true;
    int pressed_ = -1;
    ui::PressHighlight press_;
};

// Home's last page: every app, built-in and installed, dock included, in a list
// by name (core/collation.h) under a large title. A tap opens the app.
class HomeAllApps : public ui::View {
public:
    HomeAllApps();
    ~HomeAllApps() override;
    // The list exists only while the page is on screen, not under an app: its rows
    // are small blocks, which go to internal RAM, one per app.
    void setLive(bool live);
    // After the app table or the language changed.
    void reload();
    void layout() override;
    void tick(uint32_t nowMs) override;

private:
    class Title : public ui::View {
    public:
        void draw(gfx::Canvas& c) override;
    };
    struct List;
    std::unique_ptr<List> list_;
    core::Language language_ = core::language();
};

// Pages of 4 x 2 grid icons, laid out by app id (HomeLayout, kept in /data/home.json),
// then All Apps; the page dots under them and the fixed dock, which slide down out
// of the way as All Apps comes in.
class HomeView : public ui::View {
public:
    HomeView();
    // After the app table changed: brings the layout in line and saves it.
    void reload();
    const HomeLayout& layout() const { return layout_; }
    // Where the zoom of an app's card starts and ends, in screen coordinates: its
    // icon when it is in the dock or on the page showing, else the middle of the screen.
    core::Rect iconRect(const AppInfo& app) const;
    int page() const;
    int pageCount() const;  // grid pages, All Apps not counted
    bool showsAllApps() const { return page() == pageCount(); }
    // Set instead of `hidden`: All Apps lets its list go while Home is hidden.
    void setHidden(bool hide);
    void tick(uint32_t nowMs) override;
    void draw(gfx::Canvas& c) override;

private:
    ui::ScrollView pager_{ui::ScrollView::Axis::Horizontal};
    std::vector<std::unique_ptr<HomeIcons>> pages_;
    HomeAllApps allApps_;
    ui::PageDots dots_;
    HomeIcons dock_;
    HomeLayout layout_;
    int slide_ = 0;  // how far the dock and the dots have slid down for All Apps
    uint32_t minute_ = 0;

    void slide(int offset);
};

// --- StandBy ----------------------------------------------------------------------
class StandByView : public ui::View {
public:
    enum Page : int { kWidgets, kClock, kPhoto, kPageCount };
    enum Face : int { kDigital, kAnalog, kWorld, kFaceCount };

    // What the pages draw; rebuilt when a service changes and compared, so StandBy
    // presents a frame only when something visible is different.
    struct Model {
        std::string time;
        std::string date;        // "12月9日 星期三"
        std::string lunar;       // "冬月初一", empty in English
        std::string lunarLong;   // "丙午年冬月初一 · 大雪"
        std::string status;      // replaces the date line: timer, next alarm, now playing
        std::string statusIcon;
        std::string worldTime;   // second zone: "UTC 12:53"
        std::string weatherIcon;
        std::string temperature, condition, highLow;
        std::string indoorTemperature, indoorHumidity;
        int hour = 0, minute = 0, second = -1;  // second -1: the seconds hand is hidden
        int batteryLow = -1;     // percent while the battery is low, else -1
        bool hasWeather = false;
        bool hasIndoor = false;
        bool dark = false;
        bool english = false;
        svc::photos::PicturePtr photo;
        bool operator==(const Model&) const = default;
    };

    StandByView();
    ~StandByView() override;
    // Called when StandBy comes on screen: shows the page dots for a moment.
    void wake();
    int page() const;
    int face() const;
    void setPage(int page, bool animated);
    void setFace(int face, bool animated);
    const Model& model() const { return model_; }
    bool dotsVisible() const { return dots_; }

    void tick(uint32_t nowMs) override;
    void draw(gfx::Canvas& c) override;
    void drawOverlay(gfx::Canvas& c) override;

private:
    ui::ScrollView pager_{ui::ScrollView::Axis::Horizontal};
    ui::ScrollView faces_{ui::ScrollView::Axis::Vertical};
    std::vector<std::unique_ptr<ui::View>> pages_;
    Model model_;
    uint32_t seen_ = 0;
    Repeater second_;  // seconds hand and countdown
    TimerId dotsTimer_ = 0;
    bool dots_ = false;

    Model build() const;
    void refresh();
    bool wantsSeconds() const;
    void showDots();
};

// --- Control Center ---------------------------------------------------------------
class ControlCenter : public ui::View {
public:
    ControlCenter();
    bool isOpen() const { return open_.target() > 0.5f || pulling_; }
    float openness() const { return open_.value(); }  // 0 = away, 1 = in place
    // `velocity`: the finger's release speed, in panel heights per second, down;
    // 0 keeps the speed the panel already has.
    void open(float velocity = 0);
    void close(float velocity = 0);
    // The interactive pull from the top edge: travel in px, then the release speed.
    void pull(int dy);
    void endPull(float vy);

    void tick(uint32_t nowMs) override;
    void layout() override;
    void draw(gfx::Canvas& c) override;
    ui::View* hitTest(core::Point local) override;
    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override;

private:
    enum Item : int { kNone = -1, kWifi, kDnd, kDark, kLowPower, kTimer, kAlarm, kPrevious, kPlay, kNext, kItemCount };
    ui::Animated open_;  // 0 = away above the screen, 1 = in place
    ui::LevelSlider volume_;
    ui::PressHighlight press_;
    int pressed_ = kNone;
    uint32_t seen_ = 0;
    bool pulling_ = false;
    bool playing_ = false;   // a tile for the player is shown
    bool swiping_ = false;   // the finger is pushing the panel back up
    float swipeBase_ = 1;    // openness the push-up counts its travel from
    std::string title_;
    bool isPlaying_ = false;

    core::Rect panelRect() const;   // at rest
    int panelShift() const;         // how far above its place the panel is now
    core::Rect itemRect(int item) const;  // in panel coordinates
    bool itemOn(int item) const;
    int itemAt(core::Point panelPoint) const;
    void activate(int item);
    void sync();
};

// --- Banner -----------------------------------------------------------------------
class BannerView : public ui::View {
public:
    BannerView();
    ~BannerView() override;
    bool showing() const { return showing_; }
    void show(svc::notify::Banner banner);
    void dismiss();
    // Called when a banner has left the screen: the next one may be shown.
    std::function<void()> onGone;

    void draw(gfx::Canvas& c) override;
    ui::View* hitTest(core::Point local) override;
    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override;

private:
    svc::notify::Banner banner_;
    ui::Animated drop_;  // 0 = above the screen, 1 = in place
    TimerId stay_ = 0;
    bool showing_ = false;

    core::Rect rect() const;
};

// --- Assistant --------------------------------------------------------------------
class AssistantOverlay : public ui::View {
public:
    AssistantOverlay();
    ~AssistantOverlay() override;
    bool visible() const { return shown_; }
    // The user asked for the assistant: show states that are not a conversation
    // (binding, no network, error) too.
    void summoned();
    void dismiss();
    // Catches up with the service. The shell calls it while the overlay is
    // hidden (and not ticked), so a conversation started by the wake word or
    // from Settings brings the plate up.
    void follow();

    void tick(uint32_t nowMs) override;
    void draw(gfx::Canvas& c) override;
    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override;

private:
    static constexpr int kBars = 21;
    svc::assistant::Snapshot snap_;
    ui::Animated rise_;  // 0 = below the screen, 1 = in place
    Repeater wave_;      // 20 fps while the waveform is live
    TimerId leave_ = 0;  // takes a failure notice away
    float bars_[kBars] = {};
    uint32_t seen_ = 0;
    uint32_t phase_ = 0;
    bool shown_ = false;
    bool summoned_ = false;

    core::Rect plateRect() const;
    void sync();
    void stepWave();
};

// --- Ringing alarm or timer -------------------------------------------------------
class RingingOverlay : public ui::View {
public:
    RingingOverlay();
    bool active() const { return !hidden; }
    void update(const svc::alarms::Ringing& ringing);
    void layout() override;
    void draw(gfx::Canvas& c) override;
    void drawOverlay(gfx::Canvas& c) override;
    // Swallows touches that miss the buttons: nothing below may be reached.
    bool wantsTouch() const override { return true; }

private:
    svc::alarms::Ringing ringing_;
    ui::Button snooze_;
    ui::Button stop_;
};

// --- First-boot setup -------------------------------------------------------------
std::unique_ptr<ui::View> makeSetupView();
// Title of the setup page showing, for the console's `state`.
std::string setupPageTitle(const ui::View& setupView);
// The stack the Back gesture works on, or null while something covers it (text entry).
ui::NavStack* setupBackStack(ui::View& setupView);

}  // namespace sys::shell
