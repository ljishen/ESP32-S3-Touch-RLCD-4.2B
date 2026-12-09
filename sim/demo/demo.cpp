#include "demo.h"

#include "gallery/gallery.h"

#include <cmath>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "gfx/icons.h"
#include "gfx/typography.h"
#include "hal/hal.h"
#include "sys/console.h"
#include "sys/runtime.h"
#include "sys/ui_loop.h"
#include "ui/metrics.h"
#include "ui/motion.h"
#include "ui/nav_stack.h"
#include "ui/screen.h"
#include "ui/scroll_view.h"
#include "ui/sheet.h"

namespace demo {

namespace {

namespace m = ui::metrics;

ui::ModalHost* gModals = nullptr;
int gRefreshes = 0;

// --- Small views drawn directly; the real controls come from the toolkit later ---

class Text : public ui::View {
public:
    Text(std::string text, const gfx::Font& font, gfx::Align align = gfx::Align::Left)
        : text_(std::move(text)), font_(font), align_(align) {}

    int heightFor(int width) const { return gfx::Canvas::measureTextBox(width, text_, font_); }
    void draw(gfx::Canvas& c) override {
        c.drawTextBox(bounds(), text_, font_, align_, gfx::kInk, 0, false);
    }

private:
    std::string text_;
    const gfx::Font& font_;
    gfx::Align align_;
};

class PillButton : public ui::View {
public:
    PillButton(std::string label, std::function<void()> action)
        : label_(std::move(label)), action_(std::move(action)) {}

    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override {
        using Phase = ui::TouchEvent::Phase;
        if (e.phase == Phase::Down) {
            press_.press();
        } else if (e.phase == Phase::Cancel || !bounds().contains(e.pos)) {
            press_.cancel();
        } else if (e.phase == Phase::Up && press_.active()) {
            press_.release();
            auto action = action_;
            action();
        }
    }
    void draw(gfx::Canvas& c) override {
        // Filled: ink with paper text. Pressed it inverts to an outline.
        bool pressed = press_.active();
        if (pressed) {
            c.strokeRoundRect(bounds(), frame.h / 2, gfx::kInk, 1);
        } else {
            c.fillRoundRect(bounds(), frame.h / 2, gfx::kInk);
        }
        c.drawTextBox(bounds(), label_, gfx::type::headline, gfx::Align::Center,
                      pressed ? gfx::kInk : gfx::kPaper);
    }

private:
    std::string label_;
    std::function<void()> action_;
    ui::PressHighlight press_;
};

// One inset grouped card of rows.
class Rows : public ui::View {
public:
    struct Row {
        std::string title;
        std::string value;
        std::function<void()> action;
    };

    explicit Rows(std::vector<Row> rows) : rows_(std::move(rows)) {}
    int height() const { return static_cast<int>(rows_.size()) * m::kRowHeight; }

    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override {
        using Phase = ui::TouchEvent::Phase;
        int row = card().contains(e.pos) ? e.pos.y / m::kRowHeight : -1;
        if (e.phase == Phase::Down) {
            pressed_ = row;
            if (row >= 0) press_.press();
        } else if (e.phase == Phase::Cancel || row != pressed_) {
            press_.cancel();
            pressed_ = -1;
        } else if (e.phase == Phase::Up && pressed_ >= 0) {
            press_.release();
            auto action = rows_[static_cast<size_t>(pressed_)].action;
            if (action) action();
        }
    }

    void draw(gfx::Canvas& c) override {
        core::Rect box = card();
        c.strokeRoundRect(box, m::kSectionRadius, gfx::kInk, 1);
        for (size_t i = 0; i < rows_.size(); ++i) {
            core::Rect row{box.x, static_cast<int>(i) * m::kRowHeight, box.w, m::kRowHeight};
            if (row.intersect(c.clipBounds()).empty()) continue;
            bool on = press_.active() && pressed_ == static_cast<int>(i);
            gfx::Paint fg = on ? gfx::kPaper : gfx::kInk;
            if (on) {
                // The card's own shape, cut to this row, keeps the corners round.
                c.save();
                c.clip(row);
                c.fillRoundRect(box, m::kSectionRadius, gfx::kInk);
                c.restore();
            } else if (i > 0) {
                c.hline(box.x + m::kRowInset, row.y, box.w - m::kRowInset - 1,
                        gfx::Paint::tone(m::kHairlineTone));
            }
            const gfx::Bitmap& chevron = gfx::icon::chevron_right_12;
            int right = box.right() - m::kRowInset;
            c.drawBitmap(chevron, right - chevron.width + 2, row.midY() - chevron.height / 2, fg);
            right -= chevron.width + 4;
            int valueWidth = gfx::type::footnote.width(rows_[i].value);
            c.drawTextBox({right - valueWidth, row.y, valueWidth, row.h}, rows_[i].value,
                          gfx::type::footnote, gfx::Align::Right, fg);
            c.drawTextBox({box.x + m::kRowInset, row.y, right - valueWidth - 8 - box.x - m::kRowInset,
                           row.h},
                          rows_[i].title, gfx::type::body, gfx::Align::Left, fg);
        }
    }

private:
    std::vector<Row> rows_;
    int pressed_ = -1;
    ui::PressHighlight press_;

    core::Rect card() const { return bounds().inset(m::kSectionInset, 0); }
};

void showSheet();

// --- Screens ---

const char* const kArticle =
    "A reflective panel has no backlight and two colours, so depth has to come from "
    "shape and motion. A floating control is a capsule with a one pixel outline; a "
    "modal layer dims what is behind it with a checker tone; a pressed control "
    "inverts.\n\n"
    "灰色在这里是一种纹理。有序抖动的色调用于细线、滑块轨道、遮罩和禁用状态，"
    "但从不用于文字。深色外观就是同一帧画面取反。\n\n"
    "Everything moves. The panel shows about fifty frames a second, so transitions "
    "are real: screens slide, sheets rise, and content follows the finger and "
    "settles with a spring. Interaction never waits for animation: a new touch "
    "during a transition retargets it.\n\n"
    "Scroll this text to watch the large title collapse into the bar, fling it to "
    "see momentum, and pull past either end for the rubber band.";

class ArticleScreen : public ui::Screen {
public:
    explicit ArticleScreen(std::string name)
        : button_("Show Sheet", showSheet), text_(kArticle, gfx::type::body) {
        title = std::move(name);
        largeTitle = true;
        rightItems.push_back({&gfx::icon::ellipsis_16, "", showSheet, true});
        add(&scroll_);
        scroll_.content().add(&button_);
        scroll_.content().add(&text_);
    }

    void layout() override {
        scroll_.frame = contentRect();
        setNavScroll(&scroll_);
        int w = frame.w;
        button_.frame = {m::kScreenMargin, 6, w - 2 * m::kScreenMargin, m::kButtonHeight};
        int textWidth = w - 2 * m::kLargeTitleX;
        text_.frame = {m::kLargeTitleX, button_.frame.bottom() + 14, textWidth,
                       text_.heightFor(textWidth)};
        scroll_.setContentLength(text_.frame.bottom() + 24);
    }

private:
    ui::ScrollView scroll_;
    PillButton button_;
    Text text_;
};

class PagerScreen;
PagerScreen* gPager = nullptr;

class PagerScreen : public ui::Screen {
public:
    static constexpr int kPages = 3;

    PagerScreen() : pager(ui::ScrollView::Axis::Horizontal) {
        title = "Pages";
        pager.paging = true;
        pager.showsIndicator = false;
        pager.onPageChanged = [this](int) { invalidate(); };
        add(&pager);
        for (int i = 0; i < kPages; ++i) {
            pages_.push_back(std::make_unique<Text>(std::to_string(i + 1), gfx::type::numeral72,
                                                    gfx::Align::Center));
            pager.content().add(pages_.back().get());
        }
    }
    ~PagerScreen() override {
        if (gPager == this) gPager = nullptr;
    }

    void onAppear() override { gPager = this; }
    void onDisappear() override { gPager = nullptr; }

    void layout() override {
        core::Rect area = contentRect();
        pager.frame = area;
        for (int i = 0; i < kPages; ++i) {
            pages_[static_cast<size_t>(i)]->frame = {i * area.w, (area.h - 54) / 2 - 12, area.w, 54};
        }
        pager.setContentLength(kPages * area.w);
    }

    void drawOverlay(gfx::Canvas& c) override {
        // Page dots: the current one solid, the others outlined.
        constexpr int kPitch = 12;
        float y = frame.h - 28.0f;
        float x = frame.w / 2.0f - (kPages - 1) * kPitch / 2.0f;
        for (int i = 0; i < kPages; ++i) {
            if (i == pager.page()) {
                c.fillCircle(x + i * kPitch, y, 3, gfx::kInk);
            } else {
                c.strokeCircle(x + i * kPitch, y, 3, gfx::kInk, 1);
            }
        }
    }

    ui::ScrollView pager;

private:
    std::vector<std::unique_ptr<Text>> pages_;
};

class ListScreen : public ui::Screen {
public:
    ListScreen()
        : header_("TOOLKIT", gfx::type::footnote),
          first_({{"Article", "Large title", [this] { open("Article"); }},
                  {"Pages", "Paging", [this] { nav()->push(std::make_unique<PagerScreen>()); }},
                  {"Sheet", "Modal", showSheet}}),
          footer_("Pull down to refresh. Swipe from the left edge to go back.",
                  gfx::type::footnote),
          second_(fillerRows()) {
        title = "Toolkit";
        largeTitle = true;
        add(&scroll);
        for (ui::View* v : {static_cast<ui::View*>(&header_), static_cast<ui::View*>(&first_),
                            static_cast<ui::View*>(&footer_), static_cast<ui::View*>(&second_)}) {
            scroll.content().add(v);
        }
        scroll.onRefresh = [this] {
            ++gRefreshes;
            sys::after(1200, [this] { scroll.endRefreshing(); });
        };
    }

    void layout() override {
        scroll.frame = contentRect();
        setNavScroll(&scroll);
        int w = frame.w;
        int textX = m::kSectionInset + m::kRowInset;
        int textWidth = w - 2 * textX;
        header_.frame = {textX, 2, textWidth, gfx::type::footnote.lineHeight};
        first_.frame = {0, header_.frame.bottom() + 5, w, first_.height()};
        footer_.frame = {textX, first_.frame.bottom() + 6, textWidth, footer_.heightFor(textWidth)};
        second_.frame = {0, footer_.frame.bottom() + m::kSectionGap, w, second_.height()};
        // Room below the last card for the home indicator.
        scroll.setContentLength(second_.frame.bottom() + 24);
    }

    ui::ScrollView scroll;

private:
    Text header_;
    Rows first_;
    Text footer_;
    Rows second_;

    void open(const std::string& name) { nav()->push(std::make_unique<ArticleScreen>(name)); }

    std::vector<Rows::Row> fillerRows() {
        std::vector<Rows::Row> rows;
        for (int i = 1; i <= 12; ++i) {
            std::string name = "Row " + std::to_string(i);
            rows.push_back({name, std::to_string(i * 7) + " %", [this, name] { open(name); }});
        }
        return rows;
    }
};

class SheetContent : public ui::View {
public:
    SheetContent()
        : title_("Sheet", gfx::type::title, gfx::Align::Center),
          body_("Drag down past a third, flick, or tap the dimmed area to dismiss.",
                gfx::type::body, gfx::Align::Center),
          done_("Done", [] { gModals->dismissTop(); }) {
        add(&title_);
        add(&body_);
        add(&done_);
    }

    void layout() override {
        int w = frame.w;
        title_.frame = {m::kScreenMargin, 6, w - 2 * m::kScreenMargin, gfx::type::title.lineHeight};
        int bodyWidth = w - 2 * 24;
        body_.frame = {24, title_.frame.bottom() + 10, bodyWidth, body_.heightFor(bodyWidth)};
        done_.frame = {m::kScreenMargin, frame.h - m::kButtonHeight - 14, w - 2 * m::kScreenMargin,
                       m::kButtonHeight};
    }

private:
    Text title_;
    Text body_;
    PillButton done_;
};

void showSheet() {
    gModals->presentSheet(std::make_unique<SheetContent>(), 190);
}

// --- Root: the stack, the modal layer, and a stand-in for the shell's chrome ---

class Root : public ui::View {
public:
    Root() : View({0, 0, m::kScreenWidth, m::kScreenHeight}) {
        add(&nav);
        add(&modals);
        list = nav.push(std::make_unique<ListScreen>(), false);
        modals.makeCurrent();
    }

    void layout() override {
        nav.frame = bounds();
        modals.frame = bounds();
    }

    void drawOverlay(gfx::Canvas& c) override {
        const gfx::Font& font = gfx::type::caption;
        int y = (m::kStatusBarHeight - font.lineHeight) / 2 + 1;
        c.drawText("9:41", m::kStatusBarTimeX, y, font);
        const char* level = "100%";
        c.drawText(level, frame.w - m::kStatusBarRightInset - font.width(level), y, font);
        core::Rect bar{(frame.w - m::kHomeIndicatorWidth) / 2,
                       frame.h - m::kHomeIndicatorBottomInset - m::kHomeIndicatorHeight,
                       m::kHomeIndicatorWidth, m::kHomeIndicatorHeight};
        c.fillRoundRect(bar.inset(-1), m::kHomeIndicatorHeight / 2 + 1, gfx::kPaper);
        c.fillRoundRect(bar, m::kHomeIndicatorHeight / 2, gfx::kInk);
    }

    ui::NavStack nav;
    ui::ModalHost modals;
    ListScreen* list = nullptr;
};

// The shell's Back gesture in miniature: a touch that starts in the left edge zone
// and moves right past the slop scrubs the pop. Taps in the zone still reach views.
class EdgeBack {
public:
    explicit EdgeBack(Root& root) : root_(root) {}

    bool filter(const hal::touch::Sample& s) {
        if (!s.down) {
            bool wasClaimed = claimed_;
            if (claimed_) root_.nav.endBackSwipe(vx_);
            tracking_ = claimed_ = false;
            return wasClaimed;
        }
        if (!tracking_ && !claimed_) {
            if (contact_) return false;  // this contact began elsewhere or was given up
            contact_ = true;
            tracking_ = s.x < m::kEdgeGestureZone && root_.modals.count() == 0;
            startX_ = lastX_ = s.x;
            startY_ = s.y;
            lastMs_ = s.timeMs;
            vx_ = 0;
            return false;
        }
        uint32_t dt = s.timeMs - lastMs_;
        if (dt > 0) {
            float blend = 1.0f - std::exp(-static_cast<float>(dt) / 30.0f);
            vx_ += blend * ((s.x - lastX_) * 1000.0f / dt - vx_);
            lastX_ = s.x;
            lastMs_ = s.timeMs;
        }
        if (!claimed_) {
            int dx = s.x - startX_, dy = std::abs(s.y - startY_);
            if (dy > ui::motion::kTouchSlop && dy > dx) tracking_ = false;
            if (!tracking_ || dx <= ui::motion::kTouchSlop) return false;
            claimed_ = root_.nav.beginBackSwipe();
            tracking_ = false;
            if (!claimed_) return false;
            base_ = s.x;
        }
        root_.nav.updateBackSwipe(s.x - base_);
        return true;
    }

    void lifted() { contact_ = false; }

private:
    Root& root_;
    bool contact_ = false;
    bool tracking_ = false;
    bool claimed_ = false;
    int startX_ = 0, startY_ = 0, lastX_ = 0, base_ = 0;
    uint32_t lastMs_ = 0;
    float vx_ = 0;
};

}  // namespace

void install() {
    gallery::install();  // console command `gallery`: the controls gallery
    static Root root;
    static EdgeBack edge(root);
    gModals = &root.modals;
    sys::setRoot(&root);
    sys::setTouchFilter([](const hal::touch::Sample& s) {
        bool consumed = edge.filter(s);
        if (!s.down) edge.lifted();
        return consumed;
    });
    sys::console::addStateHook([](sys::console::Fields& f) {
        ui::Screen* top = root.nav.top();
        f.number("depth", static_cast<long long>(root.nav.depth()));
        f.text("screen", top->title);
        f.flag("transitioning", root.nav.transitioning());
        f.number("scroll", top->scrollOffset());
        f.number("list_scroll", root.list->scroll.offset());
        f.number("modals", static_cast<long long>(root.modals.count()));
        f.number("refreshes", gRefreshes);
        f.flag("refreshing", root.list->scroll.refreshing());
        f.number("page", gPager != nullptr ? gPager->pager.page() : -1);
    });
}

}  // namespace demo
