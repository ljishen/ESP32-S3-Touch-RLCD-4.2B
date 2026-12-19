// Home: pages of grid icons, the page dots under them and the dock.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>

#include "core/collation.h"
#include "gfx/typography.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "svc/clock.h"
#include "svc/files.h"
#include "svc/store.h"
#include "sys/runtime.h"
#include "sys/shell/parts.h"
#include "sys/ui_loop.h"
#include "ui/controls/alert.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"
#include "ui/metrics.h"
#include "ui/motion.h"
#include "ui/sheet.h"

namespace sys {

void drawAppIcon(gfx::Canvas& c, core::Rect rect, const gfx::Bitmap& glyph) {
    c.fillSquircle(rect);
    ui::draw::bitmapCentered(c, glyph, rect, gfx::kPaper);
}

void drawAppIcon(gfx::Canvas& c, core::Rect rect, const AppInfo& app) {
    if (app.drawIcon != nullptr) {
        app.drawIcon(c, rect);
    } else {
        drawAppIcon(c, rect, *app.glyph);
    }
}

}  // namespace sys

namespace sys::shell {

namespace {

namespace m = ui::metrics;

constexpr const char* kLayoutFile = "/data/home.json";
// A save writes here first: power lost mid-write leaves the old home.json whole.
constexpr const char* kLayoutNewFile = "/data/home.json.new";
// Bounds what home.json can make us hold. /data's 4 KB clusters fit at most about
// 166 packages (a directory, manifest.json and icon.pbm each), and their ids (32
// bytes at most) take under 6 KB in home.json.
constexpr size_t kMaxLayoutBytes = 8 * 1024;

// Editing.
constexpr uint32_t kJiggleMs = 125;   // a step of the icons' wobble
// Editing ends after this long without a touch or a button, as soon as the
// shortest auto-lock would end it: with auto-lock off (0) the wobble would
// otherwise draw 8 frames a second until someone came back. Not while a
// question is open; the icons then hold still.
constexpr uint32_t kEditIdleMs = 30'000;
constexpr int kDoneY = 4;             // Done, in the status bar's place
constexpr int kEdgeTurnPx = 24;       // a dragged icon this near a side turns the page
constexpr uint32_t kEdgeTurnMs = 600; // after waiting there this long
constexpr int kBadgeInset = 4;        // a removable icon's badge: its centre, in from the corner
constexpr float kBadgeRadius = 9;     // its size

// A checker in the icon's shape: OR-ed over a pressed icon it greys the glyph and
// leaves the paper around the squircle alone.
const gfx::Canvas& pressMask() {
    static gfx::Canvas mask(m::kAppIconSize, m::kAppIconSize);
    static bool made = false;
    if (!made) {
        made = true;
        mask.fillSquircle({0, 0, m::kAppIconSize, m::kAppIconSize}, gfx::Paint::tone(8));
    }
    return mask;
}

core::Rect dockRect() {
    return {(m::kScreenWidth - m::kDockWidth) / 2, m::kDockY, m::kDockWidth, m::kDockHeight};
}

core::Rect slotRect(int slot) {
    int column = slot % HomeLayout::kColumns, row = slot / HomeLayout::kColumns;
    return {m::kHomeFirstX + column * m::kHomeColumnPitch, m::kHomeFirstY + row * m::kHomeRowPitch, m::kAppIconSize,
            m::kAppIconSize};
}

// In the dock's own coordinates: it is a strip from kDockY.
core::Rect dockSlotRect(int slot) {
    return {m::kHomeFirstX + slot * m::kHomeColumnPitch, (m::kDockHeight - m::kAppIconSize) / 2, m::kAppIconSize,
            m::kAppIconSize};
}

std::string readLayout() {
    std::string text;
    if (svc::files::read(kLayoutFile, kMaxLayoutBytes, text)) return text;
    // Missing between a save's remove and its rename: the new file is whole (unless
    // no save ever finished; parse then rejects it). It becomes home.json now, so
    // the next save again has an old file to keep.
    std::rename(hal::fs::path(kLayoutNewFile).c_str(), hal::fs::path(kLayoutFile).c_str());
    return svc::files::read(kLayoutFile, kMaxLayoutBytes, text) ? text : std::string();
}

// On a worker: /data is flash, and a write must not hold the frame. One save
// job at a time writes the newest layout; a save asked for meanwhile is picked
// up by that job before it ends. The UI thread holds gSaveMutex only to hand
// over the text, never while a file is written.
std::mutex gSaveMutex;
std::string gSaveText;
bool gSaveDirty = false;    // gSaveText has not been written yet
bool gSaveRunning = false;  // a save job is queued or writing

void writeLayout(const std::string& text) {
    if (!svc::files::write(kLayoutNewFile, text)) return;
    // FAT's rename does not replace a file.
    const std::string path = hal::fs::path(kLayoutFile);
    std::remove(path.c_str());
    std::rename(hal::fs::path(kLayoutNewFile).c_str(), path.c_str());
}

void saveLayout(std::string text) {
    {
        std::lock_guard lock(gSaveMutex);
        gSaveText = std::move(text);
        gSaveDirty = true;
        if (gSaveRunning) return;
        gSaveRunning = true;
    }
    sys::async([] {
        for (;;) {
            std::string text;
            {
                std::lock_guard lock(gSaveMutex);
                if (!gSaveDirty) {
                    gSaveRunning = false;
                    return;
                }
                text = gSaveText;
                gSaveDirty = false;
            }
            writeLayout(text);
        }
    });
}

}  // namespace

// --- Icons ---------------------------------------------------------------------------

HomeIcons::~HomeIcons() {
    sys::cancel(hold_);
}

void HomeIcons::set(std::vector<Placed> icons) {
    if (dragging_) {
        // Home places the icons around the drag; the touch goes on.
        icons_ = std::move(icons);
        invalidate();
        return;
    }
    const AppInfo* pressed = pressed_ >= 0 ? icons_[pressed_].app : nullptr;
    icons_ = std::move(icons);
    invalidate();
    if (held_) {
        // Editing began under the touch, which goes on: it stays on its icon.
        auto at = std::find_if(icons_.begin(), icons_.end(), [&](const Placed& p) { return p.app == pressed; });
        pressed_ = at != icons_.end() ? static_cast<int>(at - icons_.begin()) : -1;
        return;
    }
    pressed_ = -1;
    press_.cancel();
    cancelHold();
}

void HomeIcons::setEditing(bool editing) {
    editing_ = editing;
    press_.cancel();
    if (!editing) forgetTouch();
    invalidate();
}

void HomeIcons::forgetTouch() {
    held_ = dragging_ = false;
    pressed_ = -1;
    press_.cancel();
    cancelHold();
    invalidate();
}

void HomeIcons::cancelHold() {
    sys::cancel(hold_);
    hold_ = 0;
}

void HomeIcons::draw(gfx::Canvas& c) {
    // A pixel's wobble, round a small square.
    static constexpr core::Point kWobble[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    for (size_t i = 0; i < icons_.size(); ++i) {
        const Placed& icon = icons_[i];
        core::Rect rect = icon.rect;
        if (editing_ && movable_) {
            core::Point d = kWobble[(static_cast<size_t>(jiggle_) + i) % 4];
            rect = rect.offset(d.x, d.y);
        }
        drawAppIcon(c, rect, *icon.app);
        if (static_cast<int>(i) == pressed_ && press_.active()) c.drawBitmap(pressMask().asBitmap(), rect.x, rect.y);
        if (editing_ && icon.removable) {
            // Paper with an ink ring: it reads on the ink icon and on the paper round it.
            float cx = static_cast<float>(rect.x + kBadgeInset), cy = static_cast<float>(rect.y + kBadgeInset);
            c.fillCircle(cx, cy, kBadgeRadius, gfx::kPaper);
            c.strokeCircle(cx, cy, kBadgeRadius, gfx::kInk, 2);
            c.fillRect({rect.x + kBadgeInset - 4, rect.y + kBadgeInset - 1, 8, 2});
        }
        if (!labels_) continue;
        int slack = (m::kHomeColumnPitch - rect.w) / 2;
        c.drawTextBox({rect.x - slack, rect.bottom() + m::kAppLabelGap, m::kHomeColumnPitch,
                       gfx::type::caption.lineHeight},
                      icon.app->name(), gfx::type::caption, gfx::Align::Center);
    }
}

// What a touch on icon i hits: the label belongs to the icon; the gaps between icons do not.
core::Rect HomeIcons::target(size_t i) const {
    core::Rect target = icons_[i].rect.inset(-6);
    if (labels_) target.h += m::kAppLabelGap + gfx::type::caption.lineHeight;
    return target;
}

// A badge is smaller than a finger: its target is a whole touch target round it,
// and comes before the icons' (it reaches a little into the label above).
core::Rect HomeIcons::badgeTarget(size_t i) const {
    const core::Rect& rect = icons_[i].rect;
    int half = m::kMinTouchTarget / 2;
    return {rect.x + kBadgeInset - half, rect.y + kBadgeInset - half, m::kMinTouchTarget, m::kMinTouchTarget};
}

void HomeIcons::touch(const ui::TouchEvent& e) {
    using Phase = ui::TouchEvent::Phase;
    if (e.phase == Phase::Down) {
        pressed_ = -1;
        held_ = dragging_ = badgeDown_ = false;
        for (size_t i = 0; i < icons_.size(); ++i) {
            if (target(i).contains(e.pos)) pressed_ = static_cast<int>(i);
        }
        for (size_t i = 0; editing_ && i < icons_.size(); ++i) {
            if (icons_[i].removable && badgeTarget(i).contains(e.pos)) {
                pressed_ = static_cast<int>(i);
                badgeDown_ = true;
            }
        }
        emptyDown_ = editing_ && pressed_ < 0;
        if (pressed_ >= 0 && !editing_) {
            press_.press();
            hold_ = sys::after(ui::motion::kLongPressMs, [this] {
                hold_ = 0;
                held_ = true;
                press_.cancel();
                invalidate();
                owner_.held();  // editing from now on: setEditing has been called
            });
        }
        invalidate();
        return;
    }
    if (emptyDown_) {
        // A tap off the icons ends editing; a slide there is the pager's.
        if (e.phase == Phase::Up && std::abs(e.delta().x) < ui::motion::kTouchSlop &&
            std::abs(e.delta().y) < ui::motion::kTouchSlop) {
            emptyDown_ = false;
            owner_.tappedEmpty();  // may delete this page (the one editing added)
            return;
        }
        if (e.phase != Phase::Move) emptyDown_ = false;
        return;
    }
    if (dragging_) {
        if (e.phase != Phase::Move) {
            dragging_ = held_ = false;
            pressed_ = -1;
        }
        owner_.drag(e.phase, toScreen(e.pos));
        return;
    }
    if (pressed_ < 0) return;
    if (editing_) {
        bool moved = std::abs(e.delta().x) >= ui::motion::kTouchSlop || std::abs(e.delta().y) >= ui::motion::kTouchSlop;
        if (e.phase == Phase::Move && moved && movable_) {
            dragging_ = true;
            core::Rect rect = icons_[pressed_].rect;
            core::Point origin = toScreen({rect.x, rect.y});
            owner_.pickUp(*icons_[pressed_].app, {origin.x, origin.y, rect.w, rect.h}, toScreen(e.start));
            owner_.drag(Phase::Move, toScreen(e.pos));
        } else if (e.phase != Phase::Move) {
            // A tap on an icon while editing does nothing; on its badge, it asks to remove the app.
            const AppInfo* app = icons_[pressed_].app;
            bool badge = badgeDown_ && e.phase == Phase::Up;
            pressed_ = -1;
            held_ = badgeDown_ = false;
            if (badge) owner_.tappedBadge(*app);
        }
        return;
    }
    if (e.phase == Phase::Cancel || !target(static_cast<size_t>(pressed_)).inset(-m::kPressSlop).contains(e.pos)) {
        press_.cancel();
        cancelHold();
        pressed_ = -1;
    } else if (e.phase == Phase::Up) {
        press_.release();
        cancelHold();
        ui::feedback(ui::Feedback::Tap);
        // Copied: opening the app may rebuild the icons.
        std::string id = icons_[pressed_].app->id;
        pressed_ = -1;
        openApp(id.c_str());
    } else if (e.phase == Phase::Move && (std::abs(e.delta().x) >= ui::motion::kTouchSlop ||
                                          std::abs(e.delta().y) >= ui::motion::kTouchSlop)) {
        cancelHold();  // moving on is not a long press
    }
    invalidate();
}

// --- All Apps ------------------------------------------------------------------------

struct HomeAllApps::List {
    ui::ScrollView scroll;
    ui::ListView list;
    Title title;
};

HomeAllApps::HomeAllApps() = default;
HomeAllApps::~HomeAllApps() = default;

void HomeAllApps::setLive(bool live) {
    if (live == (list_ != nullptr)) return;
    if (!live) {
        // A list gone before its first layout never had offset_ applied.
        if (!restore_) offset_ = std::max(0, list_->scroll.offset());
        list_.reset();
        return;
    }
    list_ = std::make_unique<List>();
    restore_ = true;
    add(&list_->scroll);
    ui::ListView& list = list_->list;
    list.attach(list_->scroll);
    // Clear of the home indicator at the end of the list.
    list.setBottomPadding(m::kListBottomPadding + kAppInsetBottom);
    list.setHeader(&list_->title, [](int) { return m::kLargeTitleHeight; });
    list.builder = [](ui::ListBuilder& b) {
        struct Named {
            const AppInfo* app;
            std::vector<uint32_t> key;
        };
        std::vector<Named> named;
        for (const AppInfo& app : apps()) named.push_back({&app, core::collation::key(app.name())});
        // Two apps of one name keep the table's order.
        std::stable_sort(named.begin(), named.end(), [](const Named& a, const Named& b) { return a.key < b.key; });
        b.section();
        for (const Named& n : named) {
            b.row({.icon = n.app->glyph,
                   .appIcon = true,
                   .title = n.app->name(),
                   // Copied: opening the app may rebuild the list.
                   .onTap = [id = std::string(n.app->id)] { openApp(id.c_str()); }});
        }
    };
    setNeedsLayout();
}

void HomeAllApps::Title::draw(gfx::Canvas& c) {
    c.drawTextBox({m::kLargeTitleX, m::kLargeTitleTop, frame.w - 2 * m::kLargeTitleX, gfx::type::largeTitle.lineHeight},
                  L("全部应用", "All Apps"), gfx::type::largeTitle);
}

void HomeAllApps::reload() {
    if (list_ != nullptr) list_->list.reload();
}

void HomeAllApps::layout() {
    if (list_ == nullptr) return;
    list_->scroll.frame = {0, m::kStatusBarHeight, frame.w, frame.h - m::kStatusBarHeight};
    if (restore_) {
        restore_ = false;
        // scrollTo clamps to the content's length, which the list sets as it is laid out.
        list_->scroll.layoutIfNeeded();
        list_->scroll.scrollTo(offset_);
    }
}

void HomeAllApps::tick(uint32_t) {
    if (core::Language language = core::language(); language != language_) {
        language_ = language;
        reload();
    }
}

// --- Home ----------------------------------------------------------------------------

HomeView::HomeView() : ui::View({0, 0, m::kScreenWidth, m::kScreenHeight}), done_(L("完成", "Done")) {
    // The full height, for All Apps; the grid pages end at the dock, which is above them.
    pager_.frame = bounds();
    pager_.paging = true;
    pager_.showsIndicator = false;
    pager_.onPageChanged = [this](int page) {
        dots_.setCurrent(page);
        if (dragged_ != nullptr) aim();
    };
    pager_.onScroll = [this](int offset) { slide(offset); };
    pager_.content().add(&allApps_);
    dots_.frame = {0, m::kHomeDotsY, m::kScreenWidth, m::kPageDot + 4};
    dock_.frame = {0, m::kDockY, m::kScreenWidth, m::kDockHeight};
    dock_.showsLabels(false);
    done_.hidden = true;
    done_.onTap = [this] { endEditing(); };
    add(&pager_);
    add(&dots_);
    add(&dock_);
    add(&done_);
    layout_.parse(readLayout());
    reload();
}

void HomeView::reload() {
    bool onAllApps = !pages_.empty() && showsAllApps();
    int shown = pager_.page();
    if (layout_.reconcile(apps())) saveLayout(layout_.json());
    removable_.clear();
    for (const svc::store::Installed& app : svc::store::installed()) removable_.push_back(app.id);
    if (dragged_ != nullptr) {
        // The table may have been rebuilt under the drag (an install or an update in
        // the background): the drag goes on with the app's new row, unless it went.
        dragged_ = findApp(dragged_->id);
        if (dragged_ == nullptr) sys::cancelTouch();
    }
    int grid = std::max(1, layout_.pageCount());
    // Editing adds an empty page to drag an icon to.
    int count = grid + (editing_ ? 1 : 0);
    while (static_cast<int>(pages_.size()) < count) {
        pages_.push_back(std::make_unique<HomeIcons>(static_cast<HomeIcons::Owner&>(*this), true));
        pages_.back()->setEditing(editing_);
        pager_.content().add(pages_.back().get());
    }
    while (static_cast<int>(pages_.size()) > count) {
        pages_.back()->removeFromParent();
        pages_.pop_back();
    }
    for (int p = 0; p < count; ++p) pages_[p]->frame = {p * m::kScreenWidth, 0, m::kScreenWidth, m::kDockY};
    place();
    allApps_.hidden = editing_;
    allApps_.frame = {count * m::kScreenWidth, 0, m::kScreenWidth, m::kScreenHeight};
    allApps_.reload();
    std::vector<HomeIcons::Placed> docked;
    for (const AppInfo& app : apps()) {
        if (app.dock) docked.push_back({&app, dockSlotRect(static_cast<int>(docked.size()))});
    }
    dock_.set(std::move(docked));
    int pages = count + (editing_ ? 0 : 1);
    pager_.setContentLength(pages * m::kScreenWidth);
    dots_.setCount(pages);
    // All Apps stays the last page when grid pages come or go; from a grid page
    // that went, Home shows the last one left.
    if (onAllApps) {
        pager_.setPage(grid, false);
    } else if (shown >= count) {
        pager_.setPage(count - 1, false);
    }
    if (dragged_ == nullptr) {
        dots_.setCurrent(pager_.page());
    } else {
        // The dots hold the page a turn at the edge is heading for; the pager's
        // offset may still be short of it. Pages may have come or gone: the drop
        // is aimed anew, for a finger that lifts without moving again.
        dots_.setCurrent(std::min(dots_.current(), count - 1));
        aim();
    }
    slide(pager_.offset());
    invalidate();
}

// Each page's icons as the layout has them; while an icon is dragged, without it,
// and with a gap where it would drop (a full page's last icon is then off it).
void HomeView::place() {
    for (size_t p = 0; p < pages_.size(); ++p) {
        std::vector<const AppInfo*> ids;
        if (p < layout_.pages().size()) {
            for (const std::string& id : layout_.pages()[p]) {
                const AppInfo* app = findApp(id.c_str());
                if (app != nullptr && app != dragged_) ids.push_back(app);
            }
        }
        if (dragged_ != nullptr && static_cast<int>(p) == dropPage_) {
            ids.insert(ids.begin() + std::min(static_cast<size_t>(dropSlot_), ids.size()), nullptr);
        }
        std::vector<HomeIcons::Placed> icons;
        for (size_t slot = 0; slot < ids.size() && static_cast<int>(slot) < HomeLayout::kSlots; ++slot) {
            if (ids[slot] == nullptr) continue;
            bool removable = std::find(removable_.begin(), removable_.end(), ids[slot]->id) != removable_.end();
            icons.push_back({ids[slot], slotRect(static_cast<int>(slot)), removable});
        }
        pages_[p]->set(std::move(icons));
    }
}

int HomeView::page() const {
    return pager_.page();
}

int HomeView::pageCount() const {
    return std::max(1, layout_.pageCount());
}

// From the last grid page to All Apps, the dock and the dots go down off the screen
// with the page.
void HomeView::slide(int offset) {
    int from = (pageCount() - 1) * m::kScreenWidth;
    float t = editing_ ? 0 : std::clamp(static_cast<float>(offset - from) / m::kScreenWidth, 0.0f, 1.0f);
    allApps_.setLive(t > 0 && !hidden);
    slide_ = static_cast<int>(std::lround(t * (m::kScreenHeight - m::kHomeDotsY)));
    dots_.frame.y = m::kHomeDotsY + slide_;
    dock_.frame.y = m::kDockY + slide_;
    invalidate();
}

// --- Editing -------------------------------------------------------------------------

void HomeView::beginEditing() {
    if (editing_) return;
    editing_ = true;
    done_.title = L("完成", "Done");
    done_.frame.w = done_.preferredWidth();
    done_.frame.h = m::kRowButtonHeight;
    done_.frame.x = m::kScreenWidth - m::kScreenMargin - done_.frame.w;
    done_.frame.y = kDoneY;
    done_.hidden = false;
    for (auto& page : pages_) page->setEditing(true);
    dock_.setEditing(true);
    jiggle_ = 0;
    jiggleTimer_ = sys::every(kJiggleMs, [this] {
        // Under a question (Remove?) the icons hold still, and editing waits for
        // the answer: ending it would dismiss the question unanswered.
        ui::ModalHost* modals = ui::ModalHost::current();
        if (modals != nullptr && modals->count() > 0) return;
        if (hal::millis() - lastInputMs() >= kEditIdleMs && !sys::touching()) return endEditing();
        ++jiggle_;
        for (auto& page : pages_) page->setJiggle(jiggle_);
        invalidate();
    });
    reload();
    if (onEditingChanged) onEditingChanged();
}

void HomeView::endEditing() {
    if (!editing_) {
        // Its hold timer would start editing under what covers Home.
        for (auto& page : pages_) page->forgetTouch();
        dock_.forgetTouch();
        return;
    }
    if (dragged_ != nullptr) sys::cancelTouch();  // the icon goes back to its place
    dragged_ = nullptr;
    // From the empty page editing added, to the last grid page (not All Apps after it).
    if (pager_.page() >= pageCount()) pager_.setPage(pageCount() - 1, false);
    editing_ = false;
    done_.hidden = true;
    sys::cancel(jiggleTimer_);
    sys::cancel(edgeTimer_);
    jiggleTimer_ = edgeTimer_ = 0;
    edge_ = 0;
    for (auto& page : pages_) page->setEditing(false);
    dock_.setEditing(false);
    reload();
    if (onEditingChanged) onEditingChanged();
}

void HomeView::held() {
    ui::feedback(ui::Feedback::Toggle);
    beginEditing();
}

void HomeView::tappedEmpty() {
    endEditing();
}

void HomeView::tappedBadge(const AppInfo& app) {
    ui::Alert::show(std::string(L("删除“", "Remove \"")) + app.name() + L("”？", "\"?"),
                    L("应用和它保存的数据都会被删除。", "The app and the data it saved are deleted."),
                    {{.label = L("取消", "Cancel"), .role = ui::AlertButton::Role::Cancel},
                     {.label = L("删除", "Remove"),
                      .role = ui::AlertButton::Role::Destructive,
                      .action = [id = std::string(app.id), name = std::string(app.name())] {
                          // NotListed: removed meanwhile (by the assistant), so gone all the same.
                          auto done = [name](svc::store::Failure failure) {
                              if (failure != svc::store::Failure::Storage) return;
                              ui::Alert::show(std::string(L("无法删除“", "Cannot Remove \"")) + name +
                                                  L("”", "\""),
                                              L("无法写入存储。", "Storage cannot be written."));
                          };
                          // The store does one thing at a time: an install, an update or a check may be on.
                          if (!svc::store::remove(id, done)) {
                              ui::Alert::show(L("商店正忙", "The Store Is Busy"),
                                              L("等它做完手上的事再删除。", "Remove the app when it has finished."));
                          }
                      }}});
}

void HomeView::pickUp(const AppInfo& app, core::Rect icon, core::Point finger) {
    if (!editing_) return;
    finger_ = finger;
    grab_ = {finger.x - icon.x, finger.y - icon.y};
    dragged_ = layout_.find(app.id, dropPage_, dropSlot_) ? &app : nullptr;
    place();
    invalidate();
}

void HomeView::drag(ui::TouchEvent::Phase phase, core::Point finger) {
    using Phase = ui::TouchEvent::Phase;
    if (!editing_) return;
    finger_ = finger;
    switch (phase) {
        case Phase::Down:
            break;
        case Phase::Move:
            if (dragged_ == nullptr) return;
            aim();
            break;
        case Phase::Up:
            if (dragged_ == nullptr) break;
            {
                std::string id = dragged_->id;
                // Dropped where it was, nothing is written: home.json is on flash.
                bool changed = layout_.move(id, dropPage_, dropSlot_);
                dragged_ = nullptr;
                if (changed) {
                    saveLayout(layout_.json());
                    reload();
                }
                // Pages left empty went, or the icon went back to its page from
                // the one editing adds: show the page it is on now.
                int page = 0, slot = 0;
                if (layout_.find(id, page, slot)) {
                    pager_.setPage(page, false);
                    dots_.setCurrent(page);
                }
                if (changed && onLayoutChanged) onLayoutChanged();
            }
            [[fallthrough]];
        case Phase::Cancel:
            dragged_ = nullptr;
            sys::cancel(edgeTimer_);
            edgeTimer_ = 0;
            edge_ = 0;
            place();
            break;
    }
    invalidate();
}

// The slot under the finger, on the page showing (or turning to: the dots have
// it), among the icons there.
void HomeView::aim() {
    int page = dots_.current();
    int column = std::clamp((finger_.x - (m::kHomeFirstX - (m::kHomeColumnPitch - m::kAppIconSize) / 2)) /
                                m::kHomeColumnPitch,
                            0, HomeLayout::kColumns - 1);
    int row = std::clamp((finger_.y - (m::kHomeFirstY - (m::kHomeRowPitch - m::kAppIconSize) / 2)) / m::kHomeRowPitch,
                         0, HomeLayout::kRows - 1);
    int others = 0;
    if (page < layout_.pageCount()) {
        for (const std::string& id : layout_.pages()[page]) others += id != dragged_->id ? 1 : 0;
    }
    int slot = std::min(row * HomeLayout::kColumns + column, std::min(others, HomeLayout::kSlots - 1));
    if (page != dropPage_ || slot != dropSlot_) {
        dropPage_ = page;
        dropSlot_ = slot;
        place();
    }
    // Held at a side, the pages turn that way.
    int edge = finger_.x < kEdgeTurnPx ? -1 : finger_.x >= m::kScreenWidth - kEdgeTurnPx ? 1 : 0;
    if (edge != edge_) {
        edge_ = edge;
        sys::cancel(edgeTimer_);
        edgeTimer_ = edge != 0 ? sys::after(kEdgeTurnMs, [this] { turnAtEdge(); }) : 0;
    }
}

void HomeView::turnAtEdge() {
    edgeTimer_ = 0;
    int next = std::clamp(dots_.current() + edge_, 0, static_cast<int>(pages_.size()) - 1);
    if (dragged_ == nullptr || next == dots_.current()) return;
    pager_.setPage(next);
    dots_.setCurrent(next);
    aim();
    // Still there, it turns again.
    edgeTimer_ = sys::after(kEdgeTurnMs, [this] { turnAtEdge(); });
}

void HomeView::drawOverlay(gfx::Canvas& c) {
    if (dragged_ == nullptr) return;
    core::Rect rect{finger_.x - grab_.x, finger_.y - grab_.y, m::kAppIconSize, m::kAppIconSize};
    drawAppIcon(c, rect, *dragged_);
}

void HomeView::setHidden(bool hide) {
    if (hide == hidden) return;
    hidden = hide;
    slide(pager_.offset());
}

core::Rect HomeView::iconRect(const AppInfo& app) const {
    // On All Apps the dock has slid away: the zoom comes from the middle, as below.
    if (app.dock && !showsAllApps()) {
        int slot = 0;
        for (const AppInfo& other : apps()) {
            if (&other == &app) break;
            if (other.dock) ++slot;
        }
        return dockSlotRect(slot).offset(0, m::kDockY);
    }
    int page = 0, slot = 0;
    if (layout_.find(app.id, page, slot) && page == pager_.page()) return slotRect(slot);
    // On another page: the zoom comes from or goes to the middle of the screen.
    core::Rect icon = slotRect(0);
    return {(m::kScreenWidth - icon.w) / 2, (m::kScreenHeight - icon.h) / 2, icon.w, icon.h};
}

void HomeView::tick(uint32_t) {
    // The live icons show the date and the time.
    if (uint32_t minute = svc::clock::minuteTick(); minute != minute_) {
        minute_ = minute;
        invalidate();
    }
}

void HomeView::draw(gfx::Canvas& c) {
    c.strokeRoundRect(dockRect().offset(0, slide_), m::kDockRadius);
}

}  // namespace sys::shell
