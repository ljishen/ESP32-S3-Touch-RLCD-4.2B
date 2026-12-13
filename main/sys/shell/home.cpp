// Home: pages of grid icons, the page dots under them and the dock.
#include <algorithm>
#include <cstdio>
#include <mutex>

#include "gfx/typography.h"
#include "hal/storage.h"
#include "svc/clock.h"
#include "sys/runtime.h"
#include "sys/shell/parts.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"
#include "ui/metrics.h"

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
    std::string text, path = hal::fs::path(kLayoutFile);
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        // Missing between a save's remove and its rename: the new file is whole (unless
        // no save ever finished; parse then rejects it). It becomes home.json now, so
        // the next save again has an old file to keep.
        std::rename(hal::fs::path(kLayoutNewFile).c_str(), path.c_str());
        file = std::fopen(path.c_str(), "rb");
    }
    if (file == nullptr) return text;
    char chunk[512];
    size_t got = 0;
    while ((got = std::fread(chunk, 1, sizeof chunk, file)) > 0 && text.size() + got <= kMaxLayoutBytes) {
        text.append(chunk, got);
    }
    std::fclose(file);
    return text;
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
    std::string fresh = hal::fs::path(kLayoutNewFile), path = hal::fs::path(kLayoutFile);
    std::FILE* file = std::fopen(fresh.c_str(), "wb");
    if (file == nullptr) return;
    bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    if (std::fclose(file) != 0 || !written) return;
    // FAT's rename does not replace a file.
    std::remove(path.c_str());
    std::rename(fresh.c_str(), path.c_str());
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

void HomeIcons::set(std::vector<Placed> icons) {
    icons_ = std::move(icons);
    pressed_ = -1;
    press_.cancel();
    invalidate();
}

void HomeIcons::draw(gfx::Canvas& c) {
    for (size_t i = 0; i < icons_.size(); ++i) {
        const Placed& icon = icons_[i];
        drawAppIcon(c, icon.rect, *icon.app);
        if (static_cast<int>(i) == pressed_ && press_.active()) c.drawBitmap(pressMask().asBitmap(), icon.rect.x, icon.rect.y);
        if (!labels_) continue;
        int slack = (m::kHomeColumnPitch - icon.rect.w) / 2;
        c.drawTextBox({icon.rect.x - slack, icon.rect.bottom() + m::kAppLabelGap, m::kHomeColumnPitch,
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

void HomeIcons::touch(const ui::TouchEvent& e) {
    using Phase = ui::TouchEvent::Phase;
    if (e.phase == Phase::Down) {
        pressed_ = -1;
        for (size_t i = 0; i < icons_.size(); ++i) {
            if (target(i).contains(e.pos)) pressed_ = static_cast<int>(i);
        }
        if (pressed_ >= 0) press_.press();
    } else if (pressed_ < 0) {
        return;
    } else if (e.phase == Phase::Cancel || !target(static_cast<size_t>(pressed_)).inset(-m::kPressSlop).contains(e.pos)) {
        press_.cancel();
        pressed_ = -1;
    } else if (e.phase == Phase::Up) {
        press_.release();
        ui::feedback(ui::Feedback::Tap);
        // Copied: opening the app may rebuild the icons.
        std::string id = icons_[pressed_].app->id;
        pressed_ = -1;
        openApp(id.c_str());
    }
    invalidate();
}

// --- Home ----------------------------------------------------------------------------

HomeView::HomeView() : ui::View({0, 0, m::kScreenWidth, m::kScreenHeight}) {
    // Down to the dock, under the dots: a second-row label's touch target reaches past them.
    pager_.frame = {0, 0, m::kScreenWidth, m::kDockY};
    pager_.paging = true;
    pager_.showsIndicator = false;
    pager_.onPageChanged = [this](int page) { dots_.setCurrent(page); };
    dots_.frame = {0, m::kHomeDotsY, m::kScreenWidth, m::kPageDot + 4};
    dock_.frame = {0, m::kDockY, m::kScreenWidth, m::kDockHeight};
    dock_.showsLabels(false);
    add(&pager_);
    add(&dots_);
    add(&dock_);
    layout_.parse(readLayout());
    reload();
}

void HomeView::reload() {
    if (layout_.reconcile(apps())) saveLayout(layout_.json());
    int count = std::max(1, layout_.pageCount());
    while (static_cast<int>(pages_.size()) < count) {
        pages_.push_back(std::make_unique<HomeIcons>());
        pager_.content().add(pages_.back().get());
    }
    while (static_cast<int>(pages_.size()) > count) {
        pages_.back()->removeFromParent();
        pages_.pop_back();
    }
    for (int p = 0; p < count; ++p) {
        std::vector<HomeIcons::Placed> icons;
        if (p < layout_.pageCount()) {
            const HomeLayout::Page& ids = layout_.pages()[p];
            for (size_t slot = 0; slot < ids.size(); ++slot) {
                if (const AppInfo* app = findApp(ids[slot].c_str())) icons.push_back({app, slotRect(static_cast<int>(slot))});
            }
        }
        pages_[p]->frame = {p * m::kScreenWidth, 0, m::kScreenWidth, m::kDockY};
        pages_[p]->set(std::move(icons));
    }
    std::vector<HomeIcons::Placed> docked;
    for (const AppInfo& app : apps()) {
        if (app.dock) docked.push_back({&app, dockSlotRect(static_cast<int>(docked.size()))});
    }
    dock_.set(std::move(docked));
    pager_.setContentLength(count * m::kScreenWidth);
    dots_.setCount(count);
    dots_.hidden = count < 2;
    if (pager_.page() >= count) pager_.setPage(count - 1, false);
    dots_.setCurrent(pager_.page());
    invalidate();
}

int HomeView::page() const {
    return pager_.page();
}

int HomeView::pageCount() const {
    return pager_.pageCount();
}

core::Rect HomeView::iconRect(const AppInfo& app) const {
    if (app.dock) {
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
    c.strokeRoundRect(dockRect(), m::kDockRadius);
}

}  // namespace sys::shell
