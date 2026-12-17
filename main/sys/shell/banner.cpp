// One notification banner at a time: drops in from the top, stays, lifts out.
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "gfx/icons.h"
#include "gfx/typography.h"
#include "sys/shell/parts.h"
#include "ui/controls/draw_util.h"
#include "ui/metrics.h"
#include "ui/motion.h"

namespace sys::shell {

namespace m = ui::metrics;

BannerView::BannerView() : ui::View({0, 0, m::kScreenWidth, m::kScreenHeight}) {
    hidden = true;
    drop_.onFinish = [this] {
        if (drop_.value() > 0.5f) return;
        hidden = true;
        showing_ = false;
        if (onGone) onGone();
    };
}

BannerView::~BannerView() {
    sys::cancel(stay_);
}

// From out of sight above the screen to its place.
constexpr int kTravel = m::kBannerY + m::kBannerHeight + 2;

core::Rect BannerView::rect() const {
    int y = m::kBannerY - kTravel + static_cast<int>(std::lround(kTravel * drop_.value()));
    return {(frame.w - m::kBannerWidth) / 2, y, m::kBannerWidth, m::kBannerHeight};
}

void BannerView::show(svc::notify::Banner banner) {
    banner_ = std::move(banner);
    showing_ = true;
    hidden = false;
    stayFor(banner_.durationMs);
}

void BannerView::stayFor(uint32_t ms) {
    drop_.animateTo(1, ui::Curve::EaseOut, ui::motion::kBannerMs);
    sys::cancel(stay_);
    stay_ = sys::after(ui::motion::kBannerMs + ms, [this] { dismiss(); });
}

void BannerView::dismiss() {
    sys::cancel(stay_);
    stay_ = 0;
    if (showing_) drop_.animateTo(0, ui::Curve::EaseIn, ui::motion::kBannerMs);
}

void BannerView::draw(gfx::Canvas& c) {
    core::Rect r = rect();
    int radius = r.h / 2;
    // A paper halo keeps the outline clear of whatever is underneath.
    c.fillRoundRect(r.inset(-2), radius + 2, gfx::kPaper);
    c.strokeRoundRect(r, radius);
    const gfx::Bitmap* icon = iconNamed(banner_.icon, 24);
    if (icon == nullptr) icon = &gfx::icon::bell_fill_24;
    int x = r.x + 16;
    c.drawBitmap(*icon, x, r.midY() - icon->height / 2);
    x += m::kBannerIcon + 10;
    int width = r.right() - 20 - x;
    if (banner_.message.empty()) {
        ui::draw::text(c, {x, r.y, width, r.h}, banner_.title, gfx::type::headline);
    } else {
        ui::draw::text(c, {x, r.y + 4, width, 19}, banner_.title, gfx::type::headline);
        ui::draw::text(c, {x, r.y + 23, width, 16}, banner_.message, gfx::type::caption);
    }
}

ui::View* BannerView::hitTest(core::Point local) {
    return !hidden && rect().inset(-4).contains(local) ? this : nullptr;
}

void BannerView::touch(const ui::TouchEvent& e) {
    using Phase = ui::TouchEvent::Phase;
    int dx = e.delta().x, dy = e.delta().y;
    switch (e.phase) {
        case Phase::Down:  // held, it stays as long as the finger does
            sys::cancel(stay_);
            stay_ = 0;
            drop_.stop();
            grabbed_ = drop_.value();
            break;
        case Phase::Move:
            drop_.set(std::clamp(grabbed_ + static_cast<float>(dy) / kTravel, 0.0f, 1.0f));
            break;
        case Phase::Up:
        case Phase::Cancel:
            if (dy < -ui::motion::kTouchSlop) {
                dismiss();
            } else if (e.phase == Phase::Up && std::abs(dx) <= ui::motion::kTouchSlop && dy <= ui::motion::kTouchSlop) {
                const char* app = appForIcon(banner_.icon);
                dismiss();
                if (app != nullptr) openApp(app);
            } else {
                stayFor(banner_.durationMs);
            }
            break;
    }
}

}  // namespace sys::shell
