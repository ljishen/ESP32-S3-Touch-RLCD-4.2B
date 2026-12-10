#include "apps/calculator/calculator_app.h"

#include <array>
#include <string>

#include "apps/calculator/engine.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "sys/console.h"
#include "ui/controls/control.h"
#include "ui/controls/draw_util.h"
#include "ui/metrics.h"

namespace app::calculator {

namespace {

namespace m = ui::metrics;

constexpr int kKey = m::kCircleButtonCalculator;
// Tight enough to leave the display a band the number does not fill.
constexpr int kGap = 6;
// The number stands this far above the keypad, away from the status bar.
constexpr int kDisplayBottomGap = 8;
constexpr int kColumns = 5;
constexpr int kRows = 4;
constexpr int kGridWidth = kColumns * kKey + (kColumns - 1) * kGap;
constexpr int kGridHeight = kRows * kKey + (kRows - 1) * kGap;
// The last row stops short of the home indicator's strip. Its lowest 16 px lie
// in the strip a home swipe may begin in, where a tap still reaches the key.
constexpr int kGridBottom = m::kScreenHeight - m::kBottomGestureZone;

enum class Glyph : uint8_t { Text, Divide, Multiply, Minus, Plus, Equals, Sign, Backspace };

// The numeral faces have no multiplication or division sign and the text faces
// draw the operators small, so they are built from bars on the key's centre.
void drawGlyph(gfx::Canvas& c, Glyph glyph, gfx::Paint p) {
    constexpr int kMid = kKey / 2, kArm = 9, kStroke = 2;
    auto bar = [&](int cy, int arm) { c.fillRect({kMid - arm, cy - kStroke / 2, 2 * arm, kStroke}, p); };
    auto post = [&](int cy, int arm) { c.fillRect({kMid - kStroke / 2, cy - arm, kStroke, 2 * arm}, p); };
    switch (glyph) {
        case Glyph::Divide:
            bar(kMid, kArm);
            c.fillCircle(kMid, kMid - 7, 2, p);
            c.fillCircle(kMid, kMid + 7, 2, p);
            break;
        case Glyph::Multiply:
            c.line(kMid - 6.5f, kMid - 6.5f, kMid + 6.5f, kMid + 6.5f, p, 2.4f, false);
            c.line(kMid + 6.5f, kMid - 6.5f, kMid - 6.5f, kMid + 6.5f, p, 2.4f, false);
            break;
        case Glyph::Minus: bar(kMid, kArm); break;
        case Glyph::Plus:
            bar(kMid, kArm);
            post(kMid, kArm);
            break;
        case Glyph::Equals:
            bar(kMid - 4, kArm);
            bar(kMid + 4, kArm);
            break;
        case Glyph::Sign:
            bar(kMid - 4, 6);
            post(kMid - 4, 6);
            bar(kMid + 7, 6);
            break;
        case Glyph::Backspace:
            ui::draw::bitmapCentered(c, gfx::icon::delete_left_20, {0, 0, kKey, kKey}, p);
            break;
        case Glyph::Text: break;
    }
}

// Digits and functions are outlined; operators are ink, the accent. The operator
// waiting for its second operand is shown inverted, inside a heavier ring.
class Key : public ui::Control {
public:
    Glyph glyph = Glyph::Text;
    std::string text;
    bool accent = false;
    bool lit = false;

    Key() { frame.w = frame.h = kKey; }

    void draw(gfx::Canvas& c) override {
        core::Rect r = bounds();
        bool solid = accent && !lit;
        if (solid) {
            c.fillRoundRect(r, kKey / 2);
        } else {
            c.strokeRoundRect(r, kKey / 2, gfx::kInk, lit ? 3 : 1);
        }
        gfx::Paint ink = solid ? gfx::kPaper : gfx::kInk;
        if (glyph == Glyph::Text) {
            ui::draw::text(c, r, text, gfx::type::title, gfx::Align::Center, ink);
        } else {
            drawGlyph(c, glyph, ink);
        }
        if (pressed()) c.fillRoundRect(r.inset(1), kKey / 2 - 1, gfx::Paint::invert());
    }
};

const char* opName(Op op) {
    switch (op) {
        case Op::Add: return "+";
        case Op::Subtract: return "-";
        case Op::Multiply: return "*";
        case Op::Divide: return "/";
        case Op::None: break;
    }
    return "";
}

class CalculatorScreen;
CalculatorScreen* gScreen = nullptr;  // for the console's `state`

class CalculatorScreen : public ui::Screen {
public:
    CalculatorScreen() {
        title = L("计算器", "Calculator");
        navBarHidden = true;
        // Rows top to bottom: digits on the left, operators, then functions.
        struct Spec {
            const char* text;
            Glyph glyph;
            void (CalculatorScreen::*action)(int);
            int argument;
        };
        using S = CalculatorScreen;
        const Spec specs[kRows * kColumns] = {
            {"7", Glyph::Text, &S::digit, 7},  {"8", Glyph::Text, &S::digit, 8},
            {"9", Glyph::Text, &S::digit, 9},  {"", Glyph::Divide, &S::operation, int(Op::Divide)},
            {"AC", Glyph::Text, &S::clear, 0},
            {"4", Glyph::Text, &S::digit, 4},  {"5", Glyph::Text, &S::digit, 5},
            {"6", Glyph::Text, &S::digit, 6},  {"", Glyph::Multiply, &S::operation, int(Op::Multiply)},
            {"", Glyph::Sign, &S::negate, 0},
            {"1", Glyph::Text, &S::digit, 1},  {"2", Glyph::Text, &S::digit, 2},
            {"3", Glyph::Text, &S::digit, 3},  {"", Glyph::Minus, &S::operation, int(Op::Subtract)},
            {"%", Glyph::Text, &S::percent, 0},
            {"0", Glyph::Text, &S::digit, 0},  {".", Glyph::Text, &S::point, 0},
            {"", Glyph::Backspace, &S::backspace, 0},
            {"", Glyph::Plus, &S::operation, int(Op::Add)},
            {"", Glyph::Equals, &S::equals, 0},
        };
        for (size_t i = 0; i < keys_.size(); ++i) {
            const Spec& spec = specs[i];
            Key& key = keys_[i];
            key.text = spec.text;
            key.glyph = spec.glyph;
            key.accent = spec.action == &S::operation || spec.action == &S::equals;
            key.onTap = [this, spec] {
                (this->*spec.action)(spec.argument);
                sync();
            };
            if (spec.action == &S::operation) operators_[spec.argument] = &key;
            if (spec.action == &S::clear) clear_ = &key;
            add(&key);
        }
        gScreen = this;
        static bool hooked = false;
        if (!hooked) {
            hooked = true;
            sys::console::addStateHook([](sys::console::Fields& f) {
                if (gScreen == nullptr) return;
                const Engine& e = gScreen->engine_;
                f.text("calc_display", e.display());
                f.flag("calc_error", e.error());
                f.text("calc_op", opName(e.highlighted()));
                f.text("calc_clear", gScreen->clear_->text);
            });
        }
    }
    ~CalculatorScreen() override {
        if (gScreen == this) gScreen = nullptr;
    }

    void layout() override {
        int x0 = (frame.w - kGridWidth) / 2, y0 = kGridBottom - kGridHeight;
        for (size_t i = 0; i < keys_.size(); ++i) {
            int column = static_cast<int>(i) % kColumns, row = static_cast<int>(i) / kColumns;
            keys_[i].frame = {x0 + column * (kKey + kGap), y0 + row * (kKey + kGap), kKey, kKey};
        }
    }

    void draw(gfx::Canvas& c) override {
        Screen::draw(c);
        // The number ends on the keypad's right edge and may run out past its left.
        int top = contentRect().y, right = (frame.w + kGridWidth) / 2;
        core::Rect box{m::kScreenMargin, top, right - m::kScreenMargin, kGridBottom - kGridHeight - top};
        if (engine_.error()) {
            box.y = box.bottom() - kDisplayBottomGap - gfx::type::numeral48.lineHeight;
            box.h = gfx::type::numeral48.lineHeight;
            ui::draw::text(c, box, L("错误", "Error"), gfx::type::largeTitle, gfx::Align::Right);
            return;
        }
        std::string text = engine_.display();
        if (text.starts_with('-')) text.replace(0, 1, "−");
        const gfx::Font* font = &gfx::type::numeral48;
        if (font->width(text) > box.w) font = &gfx::type::numeral34;
        // Both faces stand on the same line: the smaller one does not jump up.
        int baseline = box.bottom() - kDisplayBottomGap;
        c.drawText(text, box.right() - font->width(text), baseline - font->lineHeight, *font);
    }

private:
    Engine engine_;
    std::array<Key, kRows * kColumns> keys_;
    Key* operators_[5] = {};  // by Op
    Key* clear_ = nullptr;

    void digit(int d) { engine_.digit(d); }
    void point(int) { engine_.point(); }
    void operation(int op) { engine_.op(static_cast<Op>(op)); }
    void equals(int) { engine_.equals(); }
    void percent(int) { engine_.percent(); }
    void negate(int) { engine_.negate(); }
    void clear(int) { engine_.clear(); }
    void backspace(int) { engine_.backspace(); }

    void sync() {
        clear_->text = engine_.clearsEntry() ? "C" : "AC";
        for (int op = 1; op < 5; ++op) operators_[op]->lit = engine_.highlighted() == static_cast<Op>(op);
        invalidate();
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeRoot() {
    return std::make_unique<CalculatorScreen>();
}

}  // namespace app::calculator
