#include "ui/controls/wheel_picker.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "gfx/typography.h"
#include "ui/controls/draw_util.h"
#include "ui/motion.h"

namespace ui {

namespace {

constexpr int kRow = metrics::kWheelRowHeight;
// The longest settle: a flick's spin, or a trip across many items from code.
constexpr uint32_t kMaxSettleMs = 1200;

long floorMod(long a, long n) {
    return ((a % n) + n) % n;
}

}  // namespace

WheelPicker::WheelPicker() {
    clips = true;
    frame.w = metrics::kWheelWidth;
    frame.h = 5 * kRow;
}

void WheelPicker::setItems(std::vector<std::string> items) {
    items_ = std::move(items);
    label_ = nullptr;
    count_ = static_cast<int>(items_.size());
    settleOn(std::clamp<long>(target_, 0, std::max(0, count_ - 1)), false);
}

void WheelPicker::setRange(int count, std::function<std::string(int)> label) {
    items_.clear();
    label_ = std::move(label);
    count_ = count;
    settleOn(std::clamp<long>(target_, 0, std::max(0, count_ - 1)), false);
}

std::string WheelPicker::labelAt(int index) const {
    return label_ ? label_(index) : items_[index];
}

int WheelPicker::selected() const {
    return count_ > 0 ? static_cast<int>(floorMod(target_, count_)) : 0;
}

long WheelPicker::turns() const {
    return count_ > 0 ? (target_ - floorMod(target_, count_)) / count_ : 0;
}

void WheelPicker::settleOn(long item, bool animated, float velocity) {
    target_ = item;
    float to = static_cast<float>(item * kRow);
    if (animated) {
        float distance = std::abs(to - pos_.value());
        // A released flick goes on at the finger's pace and slows to the item;
        // a tap, a slow release, or a flick held back by an end takes longer
        // the further it goes.
        float speed = to > pos_.value() ? velocity : -velocity;
        uint32_t ms = speed > motion::kScrollMinFlick
                          ? easeOutMs(distance, speed, motion::kSettleMinMs, kMaxSettleMs)
                          : static_cast<uint32_t>(std::min(180.0f + distance * 1.2f, 1.0f * kMaxSettleMs));
        pos_.animateTo(to, Curve::EaseOut, ms);
    } else {
        pos_.set(to);
        clickedItem_ = item;
    }
    invalidate();
}

void WheelPicker::select(int index, bool animated) {
    if (count_ == 0) return;
    clicks_ = false;  // set by code: silent
    index = std::clamp(index, 0, count_ - 1);
    long item = index;
    if (wraps) {
        // The copy of the item nearest to where the wheel is now.
        long here = std::lround(pos_.value() / kRow);
        long delta = floorMod(index - here, count_);
        if (delta > count_ / 2) delta -= count_;
        item = here + delta;
    }
    settleOn(item, animated);
}

void WheelPicker::released(long item, float velocity) {
    if (!wraps) item = std::clamp<long>(item, 0, count_ - 1);
    long before = target_;
    settleOn(item, true, velocity);
    if (target_ == before) return;
    if (auto changed = onChange) changed(selected());
}

void WheelPicker::touch(const TouchEvent& e) {
    using Phase = TouchEvent::Phase;
    if (count_ == 0) return;
    switch (e.phase) {
        case Phase::Down:
            touched_ = true;
            clicks_ = true;
            moved_ = pos_.running();  // catching a spinning wheel is not a tap
            pos_.stop();
            dragBase_ = pos_.value();
            break;
        case Phase::Move: {
            if (std::abs(e.delta().y) > motion::kTouchSlop) moved_ = true;
            float raw = dragBase_ - static_cast<float>(e.delta().y);
            if (!wraps) {
                // Past the first or last item the wheel resists.
                float last = static_cast<float>((count_ - 1) * kRow);
                if (raw < 0) raw *= motion::kRubberBand;
                if (raw > last) raw = last + (raw - last) * motion::kRubberBand;
            }
            pos_.set(raw);
            invalidate();
            break;
        }
        case Phase::Cancel:
            touched_ = false;
            released(std::lround(pos_.value() / kRow));
            break;
        case Phase::Up: {
            touched_ = false;
            if (!moved_) {
                // A tap on a row above or below brings it to the middle.
                int rowsOff = static_cast<int>(
                    std::floor((e.pos.y - frame.h / 2.0f) / kRow + 0.5f));
                released(std::lround(pos_.value() / kRow) + rowsOff);
                break;
            }
            float rest = pos_.value();
            if (std::abs(e.vy) > motion::kScrollMinFlick) {
                rest = Animated::decayRest(rest, -e.vy, motion::kScrollDecayPerMs);
            }
            released(std::lround(rest / kRow), -e.vy);
            break;
        }
    }
}

// A click for each item that passes the band while the user turns the wheel or it
// coasts from their flick; at most one a frame.
void WheelPicker::tick(uint32_t) {
    long item = std::lround(pos_.value() / kRow);
    if (!wraps) item = std::clamp<long>(item, 0, std::max(0, count_ - 1));  // no click in the rubber band
    if (item == clickedItem_) return;
    clickedItem_ = item;
    if (clicks_ && (touched_ || pos_.running())) feedback(Feedback::Tap);
}

void WheelPicker::draw(gfx::Canvas& c) {
    if (count_ == 0) return;
    int mid = frame.h / 2;
    float pos = pos_.value();
    long first = static_cast<long>(std::floor((pos - mid) / kRow));
    long last = static_cast<long>(std::ceil((pos + mid) / kRow));
    for (long item = first; item <= last; ++item) {
        if (!wraps && (item < 0 || item >= count_)) continue;
        float offset = static_cast<float>(item * kRow) - pos;
        float rows = std::abs(offset) / kRow;
        // Emphasis falls off with distance from the band by weight and size, since
        // there is no grey to fade into.
        const gfx::Font& font = rows < 0.5f   ? gfx::type::title
                                : rows < 1.5f ? gfx::type::body
                                              : gfx::type::footnote;
        int y = mid + static_cast<int>(std::lround(offset)) - kRow / 2;
        draw::text(c, {4, y, frame.w - 8, kRow}, labelAt(static_cast<int>(floorMod(item, count_))),
                   font, align);
    }
    if (showsBand) {
        c.strokeRoundRect({0, mid - kRow / 2, frame.w, kRow}, metrics::kWheelBandRadius, gfx::kInk);
    }
}

}  // namespace ui
