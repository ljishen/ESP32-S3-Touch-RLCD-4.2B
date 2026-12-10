#include "ui/controls/keyboard.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>

#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "ui/controls/draw_util.h"
#include "ui/motion.h"

namespace ui {

namespace {

namespace m = metrics;
using Kind = Keyboard::Key::Kind;

constexpr int kMargin = 2;
constexpr int kSideKey = 52;      // shift, backspace, plane switch beside the third row
constexpr int kWideKey = 48;      // the five punctuation keys of the third row
constexpr int kPlaneKey = 76;
constexpr int kReturnKey = 96;
constexpr uint32_t kRepeatDelayMs = 400;
constexpr uint32_t kRepeatMs = 80;
constexpr uint32_t kDoubleTapMs = 350;

int rowY(int row) {
    return m::kKeyboardTopPadding + row * (m::kKeyHeight + m::kKeyGapY);
}

}  // namespace

Keyboard::Keyboard() : returnLabel(L("完成", "Done")) {
    frame.w = m::kScreenWidth;
    frame.h = m::kKeyboardHeight;
    repeat_.onTick = [this] {
        repeat_.start(kRepeatMs);
        if (onBackspace) onBackspace();
    };
}

void Keyboard::setReturnEnabled(bool enabled) {
    if (enabled == returnEnabled_) return;
    returnEnabled_ = enabled;
    invalidate();
}

void Keyboard::setPlane(Plane plane) {
    plane_ = plane;
    build();
}

void Keyboard::layout() {
    build();
}

void Keyboard::build() {
    keys_.clear();
    active_ = -1;
    int width = frame.w;
    // A centred row of equal character keys.
    auto chars = [&](int row, std::string_view text, int keyWidth, int gap) {
        int n = static_cast<int>(text.size());
        int x = (width - (n * keyWidth + (n - 1) * gap)) / 2;
        for (char ch : text) {
            keys_.push_back({Kind::Char, ch, plane_, {x, rowY(row), keyWidth, m::kKeyHeight}});
            x += keyWidth + gap;
        }
    };
    auto special = [&](Kind kind, int row, int x, int keyWidth, Plane to) {
        keys_.push_back({kind, 0, to, {x, rowY(row), keyWidth, m::kKeyHeight}});
    };
    auto punctuationRow = [&](Plane other) {
        special(Kind::Plane, 2, kMargin, kSideKey, other);
        chars(2, ".,?!'", kWideKey, 6);
    };

    if (plane_ == Plane::Letters) {
        chars(0, "qwertyuiop", m::kKeyWidth, m::kKeyGapX);
        chars(1, "asdfghjkl", m::kKeyWidth, m::kKeyGapX);
        special(Kind::Shift, 2, kMargin, kSideKey, plane_);
        chars(2, "zxcvbnm", m::kKeyWidth, m::kKeyGapX);
    } else if (plane_ == Plane::Numbers) {
        chars(0, "1234567890", m::kKeyWidth, m::kKeyGapX);
        chars(1, "-/:;()$&@\"", m::kKeyWidth, m::kKeyGapX);
        punctuationRow(Plane::Symbols);
    } else {
        chars(0, "[]{}#%^*+=", m::kKeyWidth, m::kKeyGapX);
        chars(1, "_\\|~<>`", m::kKeyWidth, m::kKeyGapX);
        punctuationRow(Plane::Numbers);
    }
    special(Kind::Backspace, 2, width - kMargin - kSideKey, kSideKey, plane_);

    Plane toggle = plane_ == Plane::Letters ? Plane::Numbers : Plane::Letters;
    special(Kind::Plane, 3, kMargin, kPlaneKey, toggle);
    int spaceX = kMargin + kPlaneKey + m::kKeyGapX;
    int returnX = width - kMargin - kReturnKey;
    special(Kind::Space, 3, spaceX, returnX - m::kKeyGapX - spaceX, plane_);
    special(Kind::Return, 3, returnX, kReturnKey, plane_);
    invalidate();
}

int Keyboard::keyAt(core::Point p) const {
    int best = -1;
    long bestDistance = 0;
    for (size_t i = 0; i < keys_.size(); ++i) {
        const core::Rect& r = keys_[i].rect;
        // Distance from the point to the key's rectangle; 0 inside it.
        long dx = std::max({r.x - p.x, p.x - (r.right() - 1), 0});
        long dy = std::max({r.y - p.y, p.y - (r.bottom() - 1), 0});
        long distance = dx * dx + dy * dy;
        if (best < 0 || distance < bestDistance) {
            best = static_cast<int>(i);
            bestDistance = distance;
        }
    }
    return best;
}

char Keyboard::charFor(const Key& key) const {
    if (key.kind == Kind::Space) return ' ';
    bool upper = shift_ != Shift::Off && key.ch >= 'a' && key.ch <= 'z';
    return upper ? static_cast<char>(key.ch - 'a' + 'A') : key.ch;
}

void Keyboard::fire(const Key& key) {
    if (key.kind == Kind::Return) {
        if (!returnEnabled_) return;
        if (auto done = onReturn) done();
        return;
    }
    char ch = charFor(key);
    if (shift_ == Shift::Once) shift_ = Shift::Off;
    if (auto typed = onChar) typed(ch);
}

void Keyboard::touch(const TouchEvent& e) {
    using Phase = TouchEvent::Phase;
    switch (e.phase) {
        case Phase::Down: {
            touched_ = true;
            int index = keyAt(e.pos);
            if (index < 0) return;
            feedback(Feedback::Tap);
            Key key = keys_[index];
            bool doubleTap = shiftTapped_ && e.timeMs - shiftTapMs_ <= kDoubleTapMs;
            shiftTapped_ = false;
            if (key.kind == Kind::Shift) {
                shift_ = doubleTap ? Shift::Locked : shift_ == Shift::Off ? Shift::Once : Shift::Off;
                shiftTapped_ = true;
                shiftTapMs_ = e.timeMs;
            } else if (key.kind == Kind::Backspace) {
                repeat_.start(kRepeatDelayMs);
                if (onBackspace) onBackspace();
            }
            active_ = index;
            press_.press();
            break;
        }
        case Phase::Move: {
            // Sliding to a neighbour before lifting types the neighbour, but a
            // finger never slides onto or off a key that acted on touch-down.
            if (active_ < 0) return;
            Kind kind = keys_[active_].kind;
            if (kind == Kind::Shift || kind == Kind::Backspace || kind == Kind::Plane) return;
            int index = keyAt(e.pos);
            Kind over = keys_[index].kind;
            if (index == active_ || over == Kind::Shift || over == Kind::Backspace ||
                over == Kind::Plane) {
                return;
            }
            active_ = index;
            break;
        }
        case Phase::Up:
        case Phase::Cancel: {
            touched_ = false;
            repeat_.stop();
            if (active_ < 0) return;
            Key key = keys_[active_];
            press_.release();
            invalidate();
            if (e.phase != Phase::Up) return;
            // The plane key also waits for the lift: it sits in the bottom row,
            // where a home swipe begins, and the swipe cancels the touch.
            if (key.kind == Kind::Plane) {
                setPlane(key.to);
                return;
            }
            bool types = key.kind == Kind::Char || key.kind == Kind::Space || key.kind == Kind::Return;
            if (types) fire(key);
            return;
        }
    }
    invalidate();
}

void Keyboard::drawKey(gfx::Canvas& c, const Key& key) {
    const core::Rect& r = key.rect;
    switch (key.kind) {
        case Kind::Char: {
            char text[2] = {charFor(key), 0};
            c.strokeRoundRect(r, m::kKeyRadius, gfx::kInk);
            draw::text(c, r, text, gfx::type::title, gfx::Align::Center);
            break;
        }
        case Kind::Space:
            c.strokeRoundRect(r, m::kKeyRadius, gfx::kInk);
            break;
        case Kind::Plane: {
            const char* label = key.to == Plane::Letters   ? "ABC"
                                : key.to == Plane::Numbers ? "123"
                                                           : "#+=";
            c.strokeRoundRect(r, m::kKeyRadius, gfx::kInk);
            draw::text(c, r, label, gfx::type::headline, gfx::Align::Center);
            break;
        }
        case Kind::Shift: {
            c.strokeRoundRect(r, m::kKeyRadius, gfx::kInk);
            const gfx::Bitmap& icon =
                shift_ == Shift::Off ? gfx::icon::shift_20 : gfx::icon::shift_fill_20;
            // Caps lock adds a bar under the arrow, as on a physical key's legend.
            bool locked = shift_ == Shift::Locked;
            draw::bitmapCentered(c, icon, r.offset(0, locked ? -3 : 0));
            if (locked) c.fillRect({r.midX() - 6, r.midY() + 9, 12, 2}, gfx::kInk);
            break;
        }
        case Kind::Backspace:
            c.strokeRoundRect(r, m::kKeyRadius, gfx::kInk);
            draw::bitmapCentered(c, gfx::icon::delete_left_20, r);
            break;
        case Kind::Return:
            // The primary action: ink, like a filled button.
            if (returnEnabled_) {
                c.fillRoundRect(r, m::kKeyRadius, gfx::kInk);
            } else {
                c.strokeRoundRect(r, m::kKeyRadius, gfx::Paint::tone(m::kDisabledTone));
            }
            draw::text(c, r.inset(4, 0), returnLabel, gfx::type::headline, gfx::Align::Center,
                       returnEnabled_ ? gfx::kPaper : gfx::kInk);
            break;
    }
}

void Keyboard::draw(gfx::Canvas& c) {
    c.fillRect(bounds(), gfx::kPaper);
    c.hline(0, 0, frame.w, gfx::kInk);
    for (const Key& key : keys_) drawKey(c, key);
    if (active_ < 0 || !press_.active()) return;
    const Key& key = keys_[active_];
    if (key.kind == Kind::Return && !returnEnabled_) return;
    c.fillRoundRect(key.rect.inset(1), m::kKeyRadius - 1, gfx::Paint::invert());
}

void Keyboard::drawOverlay(gfx::Canvas& c) {
    // The pressed key is under the finger, so a character key also shows what it
    // types in a bubble above itself.
    if (active_ < 0 || !press_.active() || keys_[active_].kind != Kind::Char) return;
    const Key& key = keys_[active_];
    int size = m::kKeyPopupSize;
    int x = std::clamp(key.rect.midX() - size / 2, 0, frame.w - size);
    core::Rect bubble{x, key.rect.y - size - 3, size, size};
    c.fillRoundRect(bubble.inset(-1), m::kKeyRadius + 3, gfx::kPaper);
    c.fillRoundRect(bubble, m::kKeyRadius + 2, gfx::kInk);
    char text[2] = {charFor(key), 0};
    draw::text(c, bubble, text, gfx::type::largeTitle, gfx::Align::Center, gfx::kPaper);
}

}  // namespace ui
