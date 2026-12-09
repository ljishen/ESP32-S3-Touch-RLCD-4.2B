#include "ui/controls/text_field.h"

#include <algorithm>

#include "gfx/icons.h"
#include "gfx/typography.h"
#include "ui/controls/draw_util.h"

namespace ui {

namespace {
namespace m = metrics;
constexpr uint32_t kBlinkHalfMs = 500;  // 1 Hz
constexpr uint32_t kRevealMs = 1000;
constexpr int kClearZone = 32;
}  // namespace

TextField::TextField() {
    frame.h = m::kTextFieldHeight;
    clips = true;
    blink_.onTick = [this] {
        cursorOn_ = !cursorOn_;
        invalidate();
    };
    reveal_.onTick = [this] { invalidate(); };
}

void TextField::setText(std::string text) {
    text_ = std::move(text);
    reveal_.stop();
    invalidate();
}

void TextField::edited() {
    // The cursor stays solid while typing and resumes blinking from "on".
    cursorOn_ = true;
    blink_.stop();
    invalidate();
    if (auto changed = onChange) changed(text_);
}

void TextField::insert(std::string_view text) {
    if (text.empty() || draw::charCount(text_) + draw::charCount(text) > maxLength) return;
    text_.append(text);
    if (secure) reveal_.start(kRevealMs, false);
    edited();
}

void TextField::backspace() {
    if (text_.empty()) return;
    text_.resize(text_.size() - draw::lastCharLength(text_));
    reveal_.stop();
    edited();
}

void TextField::clear() {
    if (text_.empty()) return;
    text_.clear();
    reveal_.stop();
    edited();
}

void TextField::attach(Keyboard& keyboard) {
    keyboard.onChar = [this](char ch) { insert(std::string_view(&ch, 1)); };
    keyboard.onBackspace = [this] { backspace(); };
    keyboard.onReturn = [this] { submit(); };
}

core::Rect TextField::clearRect() const {
    return {frame.w - kClearZone, 0, kClearZone, frame.h};
}

void TextField::touch(const TouchEvent& e) {
    if (e.phase == TouchEvent::Phase::Up && !text_.empty() && clearRect().contains(e.pos)) clear();
}

void TextField::tick(uint32_t) {
    if (focused) blink_.runWhileTicked(kBlinkHalfMs);
}

void TextField::draw(gfx::Canvas& c) {
    core::Rect r = bounds();
    c.fillRoundRect(r, m::kTextFieldRadius, gfx::kPaper);
    c.strokeRoundRect(r, m::kTextFieldRadius, gfx::kInk);

    const gfx::Font& font = gfx::type::body;
    core::Rect area{m::kTextFieldInset, 0, r.w - 2 * m::kTextFieldInset, r.h};
    if (!text_.empty()) {
        area.w = r.w - m::kTextFieldInset - kClearZone;
        draw::bitmapCentered(c, gfx::icon::xmark_circle_fill_16, clearRect());
    }

    // What is shown: the text, or for a secure field dots and perhaps the last
    // character in clear.
    std::string_view clear = text_;
    int dots = 0;
    if (secure) {
        size_t tail = revealing() ? draw::lastCharLength(text_) : 0;
        clear = std::string_view(text_).substr(text_.size() - tail);
        dots = static_cast<int>(draw::charCount(text_)) - (tail > 0 ? 1 : 0);
    }
    int width = dots * m::kSecureDotPitch + font.width(clear);

    c.save();
    c.clip(area);
    // Longer than the field: scroll so that the end, where the cursor is, shows.
    int x = area.x + std::min(0, area.w - 3 - width);
    if (text_.empty()) {
        // The placeholder is a size smaller rather than grey.
        draw::text(c, area.inset(4, 0), placeholder, gfx::type::footnote);
    }
    for (int i = 0; i < dots; ++i, x += m::kSecureDotPitch) {
        c.fillRoundRect({x + 1, (r.h - m::kSecureDot) / 2, m::kSecureDot, m::kSecureDot},
                        m::kSecureDot / 2, gfx::kInk);
    }
    if (!clear.empty()) x += c.drawText(clear, x, draw::opticalTop(font, "H", 0, r.h), font);
    if (cursorVisible()) c.fillRect({x + 1, (r.h - 20) / 2, 2, 20}, gfx::kInk);
    c.restore();
}

}  // namespace ui
