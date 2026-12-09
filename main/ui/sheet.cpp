#include "ui/sheet.h"

#include <algorithm>
#include <cmath>

#include "ui/metrics.h"
#include "ui/motion.h"

namespace ui {

namespace {

ModalHost* gCurrentHost = nullptr;
bool gDimClears = false;

// 4x4 Bayer thresholds: a pixel is inked when its entry is below the level.
constexpr uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

}  // namespace

void setDimForDarkAppearance(bool dark) {
    gDimClears = dark;
}

void drawDim(gfx::Canvas& c, core::Rect area, int level) {
    level = std::clamp(level, 0, 16);
    area = area.intersect(c.clipBounds());
    if (level == 0 || area.empty()) return;
    // One masked row per scan line: the pattern is anchored to the device so it
    // does not crawl when the dimmed area moves.
    constexpr int kMaxWidth = 512;
    uint8_t rows[4][kMaxWidth / 8] = {};
    core::Point origin = c.origin();
    int width = std::min(area.w, kMaxWidth);
    for (int phase = 0; phase < 4; ++phase) {
        for (int x = 0; x < width; ++x) {
            int deviceX = origin.x + area.x + x;
            if (kBayer[phase][deviceX & 3] < level) rows[phase][x >> 3] |= static_cast<uint8_t>(0x80 >> (x & 7));
        }
    }
    for (int y = 0; y < area.h; ++y) {
        int deviceY = origin.y + area.y + y;
        gfx::Bitmap row{rows[deviceY & 3], static_cast<uint16_t>(width), 1};
        c.drawBitmap(row, area.x, area.y + y, gDimClears ? gfx::kPaper : gfx::kInk);
    }
}

// --- Modal ---

void Modal::dismiss() {
    if (dismissing_ || host_ == nullptr) return;
    dismissing_ = true;
    animateOut();
}

void Modal::finishDismiss() {
    if (host_ != nullptr) host_->finished(this);
}

void Modal::draw(gfx::Canvas& c) {
    drawDim(c, bounds(), static_cast<int>(std::lround(dimAmount() * metrics::kBackdropTone)));
}

View* Modal::hitTest(core::Point local) {
    if (hidden || !bounds().contains(local)) return nullptr;
    // A modal on its way out no longer reacts, but still shields what is below.
    if (dismissing_) return this;
    View* hit = View::hitTest(local);
    return hit != nullptr ? hit : this;
}

void Modal::touch(const TouchEvent& e) {
    if (e.phase != TouchEvent::Phase::Up || !dismissOnBackdropTap) return;
    // A tap: down and up on the backdrop without wandering.
    core::Point d = e.delta();
    bool still = std::abs(d.x) <= motion::kTouchSlop && std::abs(d.y) <= motion::kTouchSlop;
    if (still && !panelRect().contains(e.pos) && !panelRect().contains(e.start)) dismiss();
}

// --- Sheet ---

Sheet::Sheet(std::unique_ptr<View> content, int height) : content_(content.get()), height_(height) {
    content_->clips = true;
    addOwned(std::move(content));
    drop_.set(static_cast<float>(height));
}

core::Rect Sheet::panelRect() const {
    int drop = static_cast<int>(std::lround(drop_.value()));
    return {0, frame.h - height_ + drop, frame.w, height_};
}

float Sheet::dimAmount() const {
    return std::clamp(1.0f - drop_.value() / std::max(1, height_), 0.0f, 1.0f);
}

void Sheet::layout() {
    core::Rect panel = panelRect();
    int header = metrics::kSheetHeaderHeight;
    content_->frame = {panel.x, panel.y + header, panel.w, panel.h - header};
}

void Sheet::animateIn() {
    // No sheet reaches into the status bar, whatever height was asked for.
    height_ = std::min(height_, frame.h - host()->topInset - metrics::kSheetTopGap);
    drop_.onUpdate = [this](float) { setNeedsLayout(); };
    drop_.set(static_cast<float>(height_));
    drop_.springTo(0, motion::kSheetSpring, 0);
}

void Sheet::animateOut() {
    drop_.onFinish = [this] { finishDismiss(); };
    drop_.springTo(static_cast<float>(height_), motion::kSheetSpring, exitVelocity_);
}

void Sheet::draw(gfx::Canvas& c) {
    Modal::draw(c);
    core::Rect panel = panelRect();
    int r = metrics::kSheetRadius;
    // Only the top corners are round: the shape continues below the screen edge,
    // and during the spring's overshoot there is paper under the sheet, not a gap.
    core::Rect shape{panel.x - 1, panel.y, panel.w + 2, panel.h + 2 * r};
    c.save();
    c.clip({0, 0, frame.w, frame.h});
    c.fillRoundRect(shape, r, gfx::kPaper);
    c.strokeRoundRect(shape, r, gfx::kInk, 1);
    if (showsGrabber) {
        core::Rect grabber{panel.midX() - metrics::kGrabberWidth / 2, panel.y + metrics::kGrabberTop,
                           metrics::kGrabberWidth, metrics::kGrabberHeight};
        c.fillRoundRect(grabber, metrics::kGrabberHeight / 2, gfx::kInk);
    }
    c.restore();
}

void Sheet::touch(const TouchEvent& e) {
    bool onPanel = panelRect().contains(e.start) || dragging_;
    if (!draggable || !onPanel || dismissing()) {
        Modal::touch(e);
        return;
    }
    switch (e.phase) {
        case TouchEvent::Phase::Down:
            // Catching the sheet mid-flight stops it under the finger.
            drop_.stop();
            dragBase_ = drop_.value();
            dragging_ = true;
            break;
        case TouchEvent::Phase::Move: {
            if (!dragging_) break;
            float drop = dragBase_ + static_cast<float>(e.pos.y - e.start.y);
            // Upwards the sheet resists like a scroll view past its end: it has
            // nowhere further to go.
            if (drop < 0) {
                float dim = static_cast<float>(height_);
                drop = -(1.0f - 1.0f / (-drop * motion::kRubberBand / dim + 1.0f)) * dim;
            }
            drop_.set(drop);
            break;
        }
        case TouchEvent::Phase::Up:
        case TouchEvent::Phase::Cancel: {
            if (!dragging_) break;
            dragging_ = false;
            bool flick = e.phase == TouchEvent::Phase::Up && e.vy > motion::kSheetDismissFlick;
            bool far = drop_.value() > height_ * motion::kSheetDismissFraction;
            if (flick || (far && e.vy >= 0)) {
                exitVelocity_ = std::max(0.0f, e.vy);
                dismiss();
            } else {
                drop_.springTo(0, motion::kSheetSpring, e.vy);
            }
            break;
        }
    }
}

// --- ModalHost ---

ModalHost::~ModalHost() {
    if (gCurrentHost == this) gCurrentHost = nullptr;
    for (Modal* m : modals_) m->host_ = nullptr;
}

ModalHost* ModalHost::current() {
    return gCurrentHost;
}

void ModalHost::makeCurrent() {
    gCurrentHost = this;
}

Modal* ModalHost::present(std::unique_ptr<Modal> modal) {
    Modal* m = modal.get();
    if (m == nullptr) return nullptr;
    m->host_ = this;
    m->frame = bounds();
    modals_.push_back(m);
    addOwned(std::move(modal));
    m->layoutIfNeeded();
    m->animateIn();
    return m;
}

Sheet* ModalHost::presentSheet(std::unique_ptr<View> content, int height) {
    return present(std::make_unique<Sheet>(std::move(content), height));
}

bool ModalHost::dismissTop() {
    // Skip modals already on their way out, so repeated Back peels the stack.
    for (size_t i = modals_.size(); i-- > 0;) {
        if (modals_[i]->dismissing()) continue;
        modals_[i]->dismiss();
        return true;
    }
    return false;
}

void ModalHost::dismissAll() {
    for (size_t i = modals_.size(); i-- > 0;) modals_[i]->dismiss();
}

void ModalHost::finished(Modal* modal) {
    auto it = std::find(modals_.begin(), modals_.end(), modal);
    if (it == modals_.end()) return;
    modals_.erase(it);
    // The modal may be running one of its own callbacks right now (a button
    // inside it called dismiss()): keep it alive until the next tick.
    if (auto owned = release(modal)) trash_.push_back(std::move(owned));
    modal->host_ = nullptr;
    if (modal->onDismiss) {
        auto done = modal->onDismiss;
        done();
    }
}

void ModalHost::layout() {
    for (Modal* m : modals_) {
        m->frame = bounds();
        m->setNeedsLayout();
    }
}

void ModalHost::tick(uint32_t) {
    trash_.clear();
}

View* ModalHost::hitTest(core::Point local) {
    if (hidden || modals_.empty() || !bounds().contains(local)) return nullptr;
    return modals_.back()->hitTest(local);
}

}  // namespace ui
