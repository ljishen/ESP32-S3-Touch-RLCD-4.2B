#include "apps/calendar/calendar.h"

#include <cmath>
#include <cstdlib>
#include <functional>
#include <optional>

#include "core/datetime.h"
#include "core/l10n.h"
#include "core/lunar.h"
#include "gfx/typography.h"
#include "svc/clock.h"
#include "sys/app.h"
#include "sys/console.h"
#include "ui/animation.h"
#include "ui/controls/button.h"
#include "ui/controls/control.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/wheel_picker.h"
#include "ui/metrics.h"
#include "ui/motion.h"

namespace app::calendar {

namespace {

namespace m = ui::metrics;
namespace type = gfx::type;

// The screen has no navigation bar: every pixel row is needed for a six-week month.
// Header 31, weekdays 13, grid 204 (6 x 34 or 5 x 40), rule 3 below, detail line.
constexpr int kHeaderHeight = 31;
constexpr int kHeaderButton = m::kNavButtonSize;
constexpr int kWeekdayHeight = 13;
constexpr int kGridHeight = 204;
// Paper between the grid and the rule over the detail line. A six-week month has
// no slack in its rows: this is all that separates its last lunar line from the rule.
// The detail line cannot go lower: Latin descenders would meet the home indicator.
constexpr int kRuleGap = 3;
constexpr int kColumnWidth = 54;
constexpr int kGridX = (m::kScreenWidth - 7 * kColumnWidth) / 2;
// The caption face's ink: 11 rows starting 2 below the top of its line box.
constexpr int kCaptionInk = 11;
constexpr int kCaptionInkTop = 2;
// A drag past the first or last month follows the finger this much.
constexpr float kEndResistance = 0.3f;

constexpr int kJumpWheelRows = 5;
constexpr int kJumpSheetHeight =
    m::kSheetHeaderHeight + kJumpWheelRows * m::kWheelRowHeight + 10 + m::kButtonHeight + 18;

Day todayNow() {
    core::DateTime now = svc::clock::local();
    return {now.year, now.month, now.day};
}

int monthIndex(const MonthModel& model) {
    return model.year() * 12 + model.month();
}

// The grid of one month, and the slide between months. It owns the model: the
// screen reads the header and the detail line from it.
class MonthPager : public ui::View {
public:
    explicit MonthPager(Day today) : model_(today) {
        clips = true;
        offset_.onFinish = [this] {
            other_.reset();
            invalidate();
        };
    }

    const MonthModel& model() const { return model_; }
    bool sliding() const { return dragging_ || offset_.running(); }

    void setToday(Day today) {
        model_.setToday(today);
        invalidate();
    }
    void showToday() {
        MonthModel next = model_;
        next.goToday();
        slideTo(next);
    }
    void showMonth(int year, int month) {
        MonthModel next = model_;
        if (next.show(year, month)) slideTo(next);
    }

    bool wantsTouch() const override { return true; }
    bool locksTouch() const override { return dragging_; }

    void touch(const ui::TouchEvent& e) override {
        using Phase = ui::TouchEvent::Phase;
        core::Point d = e.delta();
        switch (e.phase) {
            case Phase::Down:
                // A slide to the next or previous month is caught in flight and
                // carries on from where it is, the month sliding out still beside
                // it. A jump of several months, or a page that looks landed (a tap
                // on a day), lands at once.
                if ((other_ && std::abs(monthIndex(*other_) - monthIndex(model_)) != 1) ||
                    std::fabs(offset_.value()) <= ui::motion::kTouchSlop) {
                    finishSlide();
                }
                offset_.stop();
                // In finger travel: past the first or last month the page shows
                // only kEndResistance of it, so the next move must not damp it again.
                dragBase_ = offset_.value();
                if (dragBase_ != 0 && !model_.canStep(dragBase_ < 0 ? 1 : -1)) dragBase_ /= kEndResistance;
                dragging_ = std::fabs(offset_.value()) > 0.5f;
                invalidate();
                break;
            case Phase::Move:
                if (!dragging_ && std::abs(d.x) > ui::motion::kTouchSlop && std::abs(d.x) > std::abs(d.y)) {
                    dragging_ = true;
                }
                if (dragging_) {
                    // At most a page off: only the month and one neighbour are drawn.
                    float raw = std::clamp(dragBase_ + static_cast<float>(d.x), -1.0f * frame.w, 1.0f * frame.w);
                    bool open = model_.canStep(raw < 0 ? 1 : -1);
                    offset_.set(open ? raw : raw * kEndResistance);
                    invalidate();
                }
                break;
            case Phase::Up:
                if (dragging_) {
                    dragging_ = false;
                    release(e.vx);
                } else if (std::abs(d.x) <= ui::motion::kTouchSlop && std::abs(d.y) <= ui::motion::kTouchSlop) {
                    tap(e.pos);
                }
                break;
            case Phase::Cancel:
                dragging_ = false;
                settle();
                break;
        }
    }

    void draw(gfx::Canvas& c) override {
        int x = static_cast<int>(std::lround(offset_.value()));
        drawMonth(c, model_, x);
        if (x == 0) return;
        // Beside it: the month sliding out, or under the finger the month the
        // drag is heading for.
        int delta = x < 0 ? 1 : -1;
        MonthModel neighbour = model_;
        if (other_ && otherSide_ == delta) {
            drawMonth(c, *other_, x + delta * frame.w);
        } else if (neighbour.step(delta)) {
            drawMonth(c, neighbour, x + delta * frame.w);
        }
    }

private:
    MonthModel model_;
    std::optional<MonthModel> other_;  // the month sliding out
    int otherSide_ = 0;                // -1: left of the shown month, 1: right
    ui::Animated offset_;              // x of the shown month's page
    bool dragging_ = false;
    float dragBase_ = 0;               // finger travel offset_ showed when the finger came down

    void finishSlide() {
        offset_.set(0);
        other_.reset();
        invalidate();
    }

    // Slides the page home. `velocityX`: a released drag's, so the page goes on
    // at the finger's pace.
    void settle(float velocityX = 0) {
        static_assert(ui::motion::kPushCurve == ui::Curve::EaseOut, "easeOutMs assumes it");
        float x = offset_.value();
        offset_.animateTo(0, ui::motion::kPushCurve,
                          ui::easeOutMs(x, x > 0 ? -velocityX : velocityX, ui::motion::kSettleMinMs,
                                        ui::motion::kPushMs));
    }

    // Makes `next` the shown month. A different month slides in from its side of
    // the calendar, starting `lead` pixels along (where a swipe left the pages).
    void slideTo(const MonthModel& next, float lead = 0, float velocityX = 0) {
        int direction = monthIndex(next) - monthIndex(model_);
        if (direction != 0) {
            int side = direction > 0 ? 1 : -1;
            other_ = model_;
            otherSide_ = -side;
            offset_.set(side * frame.w + lead);
            settle(velocityX);
        }
        model_ = next;
        invalidate();
    }

    void release(float velocityX) {
        float x = offset_.value();
        int delta = x < 0 ? 1 : -1;  // the side the neighbour shows on
        // A flick goes the way it was flicked. Otherwise a drag from rest turns
        // the page past a third, and a page caught in flight (a tap on it, too)
        // goes to whichever month shows more.
        bool turn = std::fabs(velocityX) > ui::motion::kBackSwipeFlick
                        ? (velocityX < 0) == (x < 0)
                        : std::fabs(x) > (std::fabs(dragBase_) > 0.5f ? frame.w / 2.0f : frame.w / 3.0f);
        // The month beside the page: the one sliding out keeps its selected day.
        bool beside = other_ && otherSide_ == delta;
        MonthModel next = beside ? *other_ : model_;
        if (turn && (beside || next.step(delta))) {
            slideTo(next, x, velocityX);
        } else {
            // Past the first or last month the page moved slower than the finger.
            settle(model_.canStep(delta) ? velocityX : velocityX * kEndResistance);
        }
    }

    void tap(core::Point p) {
        int rowHeight = frame.h / model_.weeks();
        if (p.x < kGridX || p.y < 0) return;
        int column = (p.x - kGridX) / kColumnWidth, row = p.y / rowHeight;
        if (column >= 7 || row >= model_.weeks()) return;
        int cell = row * 7 + column;
        MonthModel next = model_;
        if (int day = model_.dayAt(cell); day != 0) {
            next.select(day);
        } else if (!next.showDay(model_.dateAt(cell))) {
            return;
        }
        slideTo(next);
    }

    void drawMonth(gfx::Canvas& c, const MonthModel& model, int x) {
        int rowHeight = frame.h / model.weeks();
        // Six rows leave room for a 22 px circle only.
        int diameter = rowHeight >= 37 ? 24 : 22;
        int pad = (rowHeight - (diameter + 1 + kCaptionInk)) / 2;
        for (int cell = 0; cell < model.weeks() * 7; ++cell) {
            Day date = model.dateAt(cell);
            int cx = x + kGridX + (cell % 7) * kColumnWidth + kColumnWidth / 2;
            int top = (cell / 7) * rowHeight + pad;
            core::Rect box{cx - diameter / 2, top, diameter, diameter};
            std::string number = std::to_string(date.day);
            if (model.dayAt(cell) == 0) {
                // A neighbouring month's day: smaller and bare, never toned.
                ui::draw::text(c, box, number, type::caption, gfx::Align::Center);
                continue;
            }
            bool today = date == model.today();
            float cy = top + diameter / 2.0f;
            if (today) {
                c.fillCircle(static_cast<float>(cx), cy, diameter / 2.0f);
            } else if (date == model.selected()) {
                c.strokeCircle(static_cast<float>(cx), cy, diameter / 2.0f);
            }
            ui::draw::text(c, box, number, type::headline, gfx::Align::Center, today ? gfx::kPaper : gfx::kInk);

            const char* label = core::lunar::fromGregorian(date.year, date.month, date.day).cellLabel;
            int width = type::caption.width(label);
            int inkTop = top + diameter + 1;
            if (width <= kColumnWidth - 2) {
                c.drawText(label, cx - width / 2, inkTop - kCaptionInkTop, type::caption);
            } else if (label[0] != '\0') {
                // An English festival name does not fit a column; the detail line spells it out.
                c.fillCircle(static_cast<float>(cx), inkTop + kCaptionInk / 2.0f, 2);
            }
        }
    }
};

// The month and year in the header. Tapping it opens the year and month wheels;
// the chevron says so.
class TitleButton : public ui::Control {
public:
    std::string text;

    int preferredWidth() const { return 2 * kInset + type::title.width(text) + kChevronGap + m::kChevronSize; }

    void draw(gfx::Canvas& c) override {
        core::Rect r = bounds();
        bool on = pressed();
        if (on) c.fillRoundRect(r, r.h / 2);
        gfx::Paint ink = on ? gfx::kPaper : gfx::kInk;
        int width = ui::draw::text(c, {kInset, 0, r.w - 2 * kInset, r.h}, text, type::title, gfx::Align::Left, ink);
        ui::draw::chevron(c, kInset + width + kChevronGap + m::kChevronSize / 2, r.h / 2 + 1, m::kChevronSize,
                          ui::draw::Direction::Down, ink);
    }

    static constexpr int kInset = 8;

private:
    static constexpr int kChevronGap = 6;
};

// Sheet content: year and month wheels under one band, and the button that goes there.
class JumpPanel : public ui::View {
public:
    JumpPanel(int year, int month, std::function<void(int, int)> onGo)
        : go_(L("前往", "Go")), onGo_(std::move(onGo)) {
        years_.setRange(kLastYear - kFirstYear + 1,
                        [](int index) { return std::to_string(kFirstYear + index) + L("年", ""); });
        months_.setRange(12, [](int index) { return std::string(core::monthName(index + 1)); });
        years_.select(year - kFirstYear);
        months_.select(month - 1);
        years_.frame.w = 96;
        // "September" needs more room than "12月".
        months_.frame.w = core::language() == core::Language::Chinese ? 72 : 120;
        for (ui::WheelPicker* wheel : {&years_, &months_}) {
            wheel->showsBand = false;
            add(wheel);
        }
        go_.onTap = [this] {
            auto done = onGo_;
            int y = kFirstYear + years_.selected(), mo = months_.selected() + 1;
            if (sheet != nullptr) sheet->dismiss();
            done(y, mo);
        };
        add(&go_);
    }

    ui::Sheet* sheet = nullptr;  // set by the presenter

    void layout() override {
        int width = years_.frame.w + months_.frame.w;
        int x = (frame.w - width) / 2;
        years_.frame = {x, 0, years_.frame.w, years_.frame.h};
        months_.frame = {years_.frame.right(), 0, months_.frame.w, months_.frame.h};
        band_ = {x - 8, years_.frame.midY() - m::kWheelRowHeight / 2, width + 16, m::kWheelRowHeight};
        go_.frame = {m::kScreenMargin, years_.frame.bottom() + 10, frame.w - 2 * m::kScreenMargin, m::kButtonHeight};
    }

    void draw(gfx::Canvas& c) override { c.strokeRoundRect(band_, m::kWheelBandRadius); }

private:
    ui::WheelPicker years_;
    ui::WheelPicker months_;
    ui::Button go_;
    std::function<void(int, int)> onGo_;
    core::Rect band_;
};

class CalendarScreen;
CalendarScreen* gScreen = nullptr;  // for the console's `state`

class CalendarScreen : public ui::Screen {
public:
    CalendarScreen() : pager_(todayNow()), today_(L("今天", "Today"), ui::Button::Style::Outlined) {
        navBarHidden = true;
        minute_ = svc::clock::minuteTick();
        add(&pager_);
        add(&month_);
        add(&today_);
        month_.onTap = [this] { presentJump(); };
        today_.onTap = [this] { pager_.showToday(); };
        syncHeader();
        gScreen = this;
    }
    ~CalendarScreen() override {
        if (gScreen == this) gScreen = nullptr;
    }

    void describe(sys::console::Fields& f) const {
        const MonthModel& model = pager_.model();
        auto iso = [](Day d) {
            core::DateTime t;
            t.year = d.year, t.month = d.month, t.day = d.day;
            return core::isoDate(t);
        };
        f.number("cal_year", model.year());
        f.number("cal_month", model.month());
        f.number("cal_weeks", model.weeks());
        f.text("cal_selected", iso(model.selected()));
        f.text("cal_today", iso(model.today()));
        f.text("cal_detail", lunarDetail(model.selected()));
        f.flag("cal_sliding", pager_.sliding());
    }

    void layout() override {
        core::Rect area = contentRect();
        int y = area.y + (kHeaderHeight - kHeaderButton) / 2;
        // The title's text, not its press capsule, sits on the large-title margin.
        month_.frame = {m::kLargeTitleX - TitleButton::kInset, y, month_.preferredWidth(), kHeaderButton};
        int width = today_.preferredWidth();
        today_.frame = {area.right() - m::kScreenMargin - width, y, width, kHeaderButton};
        pager_.frame = {0, area.y + kHeaderHeight + kWeekdayHeight, area.w, kGridHeight};
    }

    void tick(uint32_t) override {
        // The date changes on a minute boundary (midnight, or the clock being set).
        if (uint32_t minute = svc::clock::minuteTick(); minute != minute_) {
            minute_ = minute;
            if (Day today = todayNow(); today != pager_.model().today()) pager_.setToday(today);
        }
        syncHeader();
    }

    void draw(gfx::Canvas& c) override {
        Screen::draw(c);
        int y = contentRect().y + kHeaderHeight;
        for (int column = 0; column < 7; ++column) {
            ui::draw::text(c, {kGridX + column * kColumnWidth, y, kColumnWidth, kWeekdayHeight},
                           core::weekdayShortName((column + 1) % 7), type::caption, gfx::Align::Center);
        }

        const MonthModel& model = pager_.model();
        int top = pager_.frame.bottom() + kRuleGap;
        c.hline(m::kScreenMargin, top, frame.w - 2 * m::kScreenMargin, gfx::Paint::tone(m::kHairlineTone));
        core::Rect line{m::kLargeTitleX, top + 2, frame.w - 2 * m::kLargeTitleX, type::footnote.lineHeight};
        int used = ui::draw::text(c, line, relativeDay(model.today(), model.selected()), type::footnote,
                                  gfx::Align::Right);
        line.w -= used + 12;
        ui::draw::text(c, line, lunarDetail(model.selected()), type::footnote);
    }

private:
    MonthPager pager_;
    TitleButton month_;
    ui::Button today_;
    uint32_t minute_ = 0;

    // The header follows the model (and the language). `title` is not drawn, the
    // bar being hidden; it names the screen in the console's `state`.
    void syncHeader() {
        std::string text = core::formatMonthYear(pager_.model().year(), pager_.model().month());
        if (text == month_.text) return;
        month_.text = title = text;
        today_.title = L("今天", "Today");
        setNeedsLayout();
        invalidate();
    }

    void presentJump() {
        const MonthModel& model = pager_.model();
        auto panel = std::make_unique<JumpPanel>(model.year(), model.month(),
                                                 [this](int year, int month) { pager_.showMonth(year, month); });
        JumpPanel* raw = panel.get();
        raw->sheet = sys::modals().presentSheet(std::move(panel), kJumpSheetHeight);
    }
};

}  // namespace

std::string lunarDetail(Day day) {
    core::lunar::Date lunar = core::lunar::fromGregorian(day.year, day.month, day.day);
    if (!lunar.valid) return {};
    bool chinese = core::language() == core::Language::Chinese;
    std::string year = lunar.yearName + L("", " ") + lunar.zodiac + L("年", "");
    std::string text = (chinese ? year + " " : std::string()) + lunar.monthName + L("", " Day ") + lunar.dayName;
    for (const char* extra : {lunar.solarTerm, lunar.festival}) {
        if (extra[0] != '\0') text += std::string(" · ") + extra;
    }
    // English names are long: the year goes last, where the line is cut if it must be.
    return chinese ? text : text + " · " + year;
}

std::string relativeDay(Day today, Day day) {
    int64_t days = daysBetween(today, day);
    if (days == 0) return L("今天", "Today");
    if (days == 1) return L("明天", "Tomorrow");
    if (days == -1) return L("昨天", "Yesterday");
    std::string count = std::to_string(std::llabs(days));
    if (days > 0) return L("", "in ") + count + L(" 天后", " days");
    return count + L(" 天前", " days ago");
}

std::unique_ptr<ui::Screen> makeRoot() {
    static bool hooked = false;
    if (!hooked) {
        hooked = true;
        sys::console::addStateHook([](sys::console::Fields& f) {
            if (gScreen != nullptr) gScreen->describe(f);
        });
    }
    return std::make_unique<CalendarScreen>();
}

}  // namespace app::calendar
