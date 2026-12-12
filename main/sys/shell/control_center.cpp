// Control Center: a panel that comes down from the top right over a dimmed scene.
#include <algorithm>
#include <cmath>

#include "gfx/icons.h"
#include "gfx/typography.h"
#include "svc/audio.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "sys/shell/gestures.h"
#include "sys/shell/parts.h"
#include "sys/ui_loop.h"
#include "ui/controls/draw_util.h"
#include "ui/metrics.h"
#include "ui/motion.h"

namespace sys::shell {

namespace {

namespace m = ui::metrics;
namespace key = svc::settings::key;

constexpr int kPad = 12;
constexpr int kTile = 44;
constexpr int kPitch = kTile + kPad;
constexpr int kPanelWidth = 4 * kTile + 5 * kPad;
constexpr int kPanelTop = 8;
constexpr int kPanelRadius = 22;
constexpr int kPlayerHeight = 52;
constexpr int kTransport = 36;  // touch size of the player's buttons
constexpr core::Rect kVolumeRect{2 * kPitch + kPad, kPad, kTile, 2 * kTile + kPad};
constexpr core::Rect kPlayerRect{kPad, 2 * kPitch + kPad, kPanelWidth - 2 * kPad, kPlayerHeight};

}  // namespace

ControlCenter::ControlCenter()
    : ui::View({0, 0, m::kScreenWidth, m::kScreenHeight}), volume_(&gfx::icon::speaker_2_fill_20) {
    hidden = true;
    add(&volume_);
    volume_.onChange = [](float value) { svc::audio::adjustVolume(static_cast<int>(std::lround(value * 100))); };
    volume_.onRelease = [](bool) { svc::audio::setVolume(svc::audio::volume()); };
    open_.onFinish = [this] {
        if (open_.value() < 0.01f) hidden = true;
    };
}

core::Rect ControlCenter::panelRect() const {
    int height = 2 * kPitch + kPad + (playing_ ? kPlayerHeight + kPad : 0);
    return {frame.w - 8 - kPanelWidth, kPanelTop, kPanelWidth, height};
}

int ControlCenter::panelShift() const {
    core::Rect panel = panelRect();
    return static_cast<int>(std::lround((1 - open_.value()) * (panel.bottom() + 4)));
}

core::Rect ControlCenter::itemRect(int item) const {
    switch (item) {
        case kWifi: return {kPad, kPad, kTile, kTile};
        case kDnd: return {kPad + kPitch, kPad, kTile, kTile};
        case kDark: return {kPad, kPad + kPitch, kTile, kTile};
        case kLowPower: return {kPad + kPitch, kPad + kPitch, kTile, kTile};
        case kTimer: return {kPad + 3 * kPitch, kPad, kTile, kTile};
        case kAlarm: return {kPad + 3 * kPitch, kPad + kPitch, kTile, kTile};
        default: break;
    }
    if (!playing_ || item < kPrevious || item > kNext) return {};
    int right = kPlayerRect.right() - 6 - (kNext - item) * kTransport;
    return {right - kTransport, kPlayerRect.midY() - kTransport / 2, kTransport, kTransport};
}

bool ControlCenter::itemOn(int item) const {
    switch (item) {
        case kWifi: return svc::settings::getBool(key::kWifiEnabled);
        case kDnd: return svc::settings::getBool(key::kDoNotDisturb);
        case kDark: return sys::darkMode();
        case kLowPower: return svc::settings::getBool(key::kLowPower);
        default: return false;
    }
}

int ControlCenter::itemAt(core::Point p) const {
    for (int item = 0; item < kItemCount; ++item) {
        if (itemRect(item).contains(p)) return item;
    }
    return kNone;
}

void ControlCenter::activate(int item) {
    switch (item) {
        case kWifi: svc::network::setEnabled(!itemOn(kWifi)); break;
        case kDnd: svc::settings::setBool(key::kDoNotDisturb, !itemOn(kDnd)); break;
        // Leaves "automatic": the user has just said what they want now.
        case kDark: svc::settings::setInt(key::kAppearance, itemOn(kDark) ? 0 : 1); break;
        case kLowPower: svc::settings::setBool(key::kLowPower, !itemOn(kLowPower)); break;
        case kTimer:
            close();
            openApp("clock", "timer");
            break;
        case kAlarm:
            close();
            openApp("clock", "alarm");
            break;
        case kPrevious: svc::audio::previous(); break;
        case kPlay: svc::audio::toggle(); break;
        case kNext: svc::audio::next(); break;
        default: break;
    }
}

void ControlCenter::open(float velocity) {
    pulling_ = false;
    hidden = false;
    sync();
    if (velocity != 0) {
        open_.springTo(1, ui::motion::kControlCenterSpring, velocity);
    } else {
        open_.springTo(1, ui::motion::kControlCenterSpring);  // a retarget keeps its speed
    }
}

void ControlCenter::close(float velocity) {
    pulling_ = false;
    if (hidden) return;
    if (open_.value() < 0.01f) {
        open_.set(0);
        hidden = true;
        return;
    }
    if (velocity != 0) {
        open_.springTo(0, ui::motion::kControlCenterSpring, velocity);
    } else {
        open_.springTo(0, ui::motion::kControlCenterSpring);
    }
}

void ControlCenter::pull(int dy) {
    if (hidden) sync();
    pulling_ = true;
    hidden = false;
    open_.set(std::clamp(static_cast<float>(dy) / panelRect().bottom(), 0.0f, 1.0f));
    invalidate();
}

void ControlCenter::endPull(float vy) {
    float distance = static_cast<float>(panelRect().bottom());
    if (panCompletes(open_.value() * distance, vy, distance)) {
        open(vy / distance);
    } else {
        close(vy / distance);
    }
}

void ControlCenter::sync() {
    auto playing = svc::audio::snapshot();
    playing_ = playing.source != svc::audio::Source::None;
    title_ = playing.title;
    isPlaying_ = playing.state == svc::audio::PlayState::Playing || playing.state == svc::audio::PlayState::Loading;
    if (!volume_.locksTouch()) volume_.setValue(svc::audio::volume() / 100.0f);
    invalidate();
}

void ControlCenter::tick(uint32_t) {
    uint32_t seen = svc::settings::version() + svc::audio::version() + svc::network::version() +
                    (sys::darkMode() ? 1u : 0u);
    if (seen == seen_) return;
    seen_ = seen;
    sync();
}

void ControlCenter::layout() {
    volume_.frame = kVolumeRect.offset(panelRect().x, panelRect().y - panelShift());
}

void ControlCenter::draw(gfx::Canvas& c) {
    ui::drawDim(c, bounds(), static_cast<int>(std::lround(std::min(open_.value(), 1.0f) * m::kBackdropTone)));
    core::Rect panel = panelRect().offset(0, -panelShift());
    // The slider is a child: it follows the panel, and is drawn after this.
    volume_.frame = kVolumeRect.offset(panel.x, panel.y);
    c.fillRoundRect(panel, kPanelRadius, gfx::kPaper);
    c.strokeRoundRect(panel, kPanelRadius);

    c.save();
    c.translate(panel.x, panel.y);
    static constexpr const gfx::Bitmap* kIcons[] = {
        &gfx::icon::wifi_24, &gfx::icon::moon_fill_24, &gfx::icon::circle_lefthalf_fill_24, &gfx::icon::battery_25_24,
        &gfx::icon::timer_24, &gfx::icon::alarm_fill_24,
        &gfx::icon::backward_fill_24, &gfx::icon::play_fill_24, &gfx::icon::forward_fill_24};
    for (int item = 0; item < kItemCount; ++item) {
        core::Rect r = itemRect(item);
        if (r.empty()) continue;
        // A press shows the state the control is about to take.
        bool pressed = press_.active() && pressed_ == item;
        bool filled = itemOn(item) != pressed;
        const gfx::Bitmap* icon = item == kPlay && isPlaying_ ? &gfx::icon::pause_fill_24 : kIcons[item];
        if (item <= kLowPower) {
            float cx = r.x + r.w / 2.0f, cy = r.y + r.h / 2.0f;
            if (filled) {
                c.fillCircle(cx, cy, r.w / 2.0f);
            } else {
                c.strokeCircle(cx, cy, r.w / 2.0f);
            }
        } else if (item <= kAlarm) {
            // Shortcuts are rounded squares, so they do not read as toggles.
            if (filled) {
                c.fillRoundRect(r, 14);
            } else {
                c.strokeRoundRect(r, 14);
            }
        } else if (filled) {
            c.fillCircle(r.x + r.w / 2.0f, r.y + r.h / 2.0f, r.w / 2.0f - 1);
        }
        ui::draw::bitmapCentered(c, *icon, r, filled ? gfx::kPaper : gfx::kInk);
    }
    if (playing_) {
        c.strokeRoundRect(kPlayerRect, 16);
        int left = kPlayerRect.x + 14;
        ui::draw::text(c, {left, kPlayerRect.y, itemRect(kPrevious).x - 6 - left, kPlayerRect.h}, title_,
                       gfx::type::headline);
    }
    c.restore();
}

ui::View* ControlCenter::hitTest(core::Point local) {
    // While it is on screen at all, nothing below it may be touched.
    if (hidden) return nullptr;
    ui::View* hit = ui::View::hitTest(local);
    return hit != nullptr ? hit : this;
}

void ControlCenter::touch(const ui::TouchEvent& e) {
    using Phase = ui::TouchEvent::Phase;
    core::Rect panel = panelRect();
    core::Point inPanel = e.pos - panel.origin();
    if (e.phase == Phase::Down) {
        swiping_ = false;
        pressed_ = panel.contains(e.pos) ? itemAt(inPanel) : kNone;
        if (pressed_ != kNone) press_.press();
    } else if (e.phase == Phase::Cancel) {
        press_.cancel();
        pressed_ = kNone;
        if (swiping_) open();
        swiping_ = false;
    } else if (swiping_ || e.delta().y < -ui::motion::kTouchSlop) {
        // Pushing up anywhere takes the panel with the finger. At rest it moves
        // from the first move; a spring still running is caught where it is
        // now, so it neither jumps to rest nor back to where the finger landed.
        if (!swiping_) {
            float dy = static_cast<float>(e.delta().y) / panel.bottom();
            swipeBase_ = open_.running() ? open_.value() - dy : open_.value();
        }
        swiping_ = true;
        press_.cancel();
        pressed_ = kNone;
        if (e.phase == Phase::Move) {
            open_.set(std::clamp(swipeBase_ + static_cast<float>(e.delta().y) / panel.bottom(), 0.0f, 1.0f));
        } else {
            swiping_ = false;
            float distance = static_cast<float>(panel.bottom());
            if (panCompletes((1 - open_.value()) * distance, -e.vy, distance)) {
                close(e.vy / distance);
            } else {
                open(e.vy / distance);
            }
        }
    } else if (e.phase == Phase::Move) {
        if (pressed_ != kNone && itemAt(inPanel) != pressed_) {
            press_.cancel();
            pressed_ = kNone;
        }
    } else if (!panel.contains(e.pos) && !panel.contains(e.start)) {
        close();
    } else if (pressed_ != kNone) {
        // No lingering highlight: the control shows its new state at once.
        int item = pressed_;
        pressed_ = kNone;
        press_.cancel();
        ui::feedback(ui::Feedback::Toggle);
        activate(item);
    }
    invalidate();
}

}  // namespace sys::shell
