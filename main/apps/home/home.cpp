#include "apps/home/home.h"

#include <string>

#include "apps/home/model.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "svc/climate.h"
#include "svc/clock.h"
#include "svc/settings.h"
#include "sys/app.h"
#include "sys/console.h"
#include "ui/controls/chart.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/segmented_control.h"
#include "ui/scroll_view.h"

namespace app::home {

namespace {

namespace icon = gfx::icon;
namespace type = gfx::type;
namespace climate = svc::climate;
namespace m = ui::metrics;

// The scroll content, top to bottom. The reading and the range control fill the
// first screen, and exactly the first card's title line (with the lowest and
// highest) shows under them: 188 + 30 + 12 + 38 is the 268 px of the screen.
constexpr int kLabelY = 14;
constexpr int kNumeralY = 46;        // top of the temperature
constexpr int kComfortY = 138;
constexpr int kBadgeHeight = 28;
constexpr int kHeroHeight = 188;
constexpr int kCardGap = 12;
constexpr int kCardHeight = 162;
constexpr int kCardHeader = 38;      // title line above the chart
constexpr int kRight = m::kScreenWidth - m::kRowInset;  // text aligns with the cards' insides

// The reading: temperature in the largest numerals that fit, humidity beside it
// on the same baseline, and the comfort note under both.
class Hero : public ui::View {
public:
    Reading reading;
    bool fahrenheit = false;

    void draw(gfx::Canvas& c) override {
        const gfx::Font& label = type::footnote;
        std::string name = std::string(L("温度", "Temperature")) + (fahrenheit ? " °F" : " °C");
        c.drawBitmap(icon::thermometer_20, m::kScreenMargin, kLabelY);
        ui::draw::text(c, {m::kScreenMargin + 24, kLabelY, 200, 20}, name, label);

        int bottom = kNumeralY + type::numeral96.lineHeight;
        const gfx::Font& small = type::numeral48;
        int humidityX = kRight - small.width(reading.humidity);
        // Three digits and a decimal (a hot day in Fahrenheit never has one) need the smaller face.
        int room = humidityX - 16 - m::kRowInset;
        const gfx::Font& big = type::numeral96.width(reading.temperature) <= room ? type::numeral96 : type::numeral72;
        c.drawText(reading.temperature, m::kRowInset, bottom - big.lineHeight, big);
        c.drawText(reading.humidity, humidityX, bottom - small.lineHeight, small);

        const char* humidity = L("湿度", "Humidity");
        int nameX = kRight - label.width(humidity);
        int nameY = bottom - small.lineHeight - 10 - 20;
        ui::draw::text(c, {nameX, nameY, kRight - nameX, 20}, humidity, label);
        c.drawBitmap(icon::drop_fill_20, nameX - 24, nameY);

        int x = m::kRowInset;
        core::Rect row{x, kComfortY, kRight - x, kBadgeHeight};
        if (!reading.comfort.empty()) {
            // Ink is the accent: the one word to catch from across the room.
            core::Rect badge{x, kComfortY, type::headline.width(reading.comfort) + 2 * m::kRowInset, kBadgeHeight};
            c.fillRoundRect(badge, badge.h / 2);
            ui::draw::text(c, badge, reading.comfort, type::headline, gfx::Align::Center, gfx::kPaper);
            row.x = badge.right() + 10;
            row.w = kRight - row.x;
        }
        ui::draw::text(c, row, reading.note, label);
    }
};

// One quantity over the chosen range: title, lowest and highest, and the curve,
// or a plain statement of why there is no curve yet.
class ChartCard : public ui::View {
public:
    explicit ChartCard(std::string (*format)(float)) {
        chart_.format = format;
        add(&chart_);
    }

    void set(std::string title, const History& history, const std::vector<float>& values, std::string range,
             climate::Range span) {
        title_ = std::move(title);
        range_ = std::move(range);
        state_ = history.state;
        span_ = span;
        chart_.hidden = state_ != History::State::Chart;
        chart_.xLabels.clear();
        for (const AxisLabel& label : history.labels) chart_.xLabels.push_back({label.index, label.text});
        chart_.setValues(chart_.hidden ? std::vector<float>{} : values);
    }

    void layout() override {
        chart_.frame = {m::kRowInset, kCardHeader, frame.w - 2 * m::kRowInset, frame.h - kCardHeader - 10};
    }

    void draw(gfx::Canvas& c) override {
        c.strokeRoundRect(bounds(), m::kSectionRadius);
        core::Rect header{m::kRowInset, 10, frame.w - 2 * m::kRowInset, 20};
        int used = ui::draw::text(c, header, title_, type::headline);
        if (state_ == History::State::Chart) {
            ui::draw::text(c, {header.x + used + 8, header.y, header.w - used - 8, header.h}, range_, type::footnote,
                           gfx::Align::Right);
            return;
        }
        const char* why = state_ == History::State::NoClock
                              ? L("设置时间后才能记录历史。", "History needs the clock to be set.")
                          : span_ == climate::Range::Day
                              ? L("记录满 30 分钟后显示曲线。", "The curve appears after 30 minutes of readings.")
                              : L("记录满 3 小时后显示曲线。", "The curve appears after 3 hours of readings.");
        int y = kCardHeader + (frame.h - kCardHeader - 10 - 44) / 2;
        ui::draw::text(c, {header.x, y, header.w, 20}, L("正在收集数据", "Collecting Data"), type::headline,
                       gfx::Align::Center);
        ui::draw::text(c, {header.x, y + 26, header.w, 18}, why, type::footnote, gfx::Align::Center);
    }

private:
    ui::LineChart chart_;
    std::string title_;
    std::string range_;
    History::State state_ = History::State::Collecting;
    climate::Range span_ = climate::Range::Day;
};

class HomeScreen;
HomeScreen* gScreen = nullptr;

class HomeScreen : public ui::Screen {
public:
    HomeScreen() {
        title = L("家居", "Home");
        // No bar: the reading is the title, and the height goes to the numerals.
        navBarHidden = true;
        add(&scroll_);
        scroll_.content().add(&hero_);
        scroll_.content().add(&range_);
        scroll_.content().add(&temperature_);
        scroll_.content().add(&humidity_);
        range_.onChange = [this](int) { refresh(); };
        gScreen = this;
    }

    ~HomeScreen() override {
        if (gScreen == this) gScreen = nullptr;
    }

    void onAppear() override { refresh(); }

    void layout() override {
        scroll_.frame = contentRect();
        int w = frame.w, inner = w - 2 * m::kScreenMargin;
        hero_.frame = {0, 0, w, kHeroHeight};
        range_.frame = {m::kScreenMargin, kHeroHeight, inner, m::kSegmentedHeight};
        int y = range_.frame.bottom() + kCardGap;
        temperature_.frame = {m::kScreenMargin, y, inner, kCardHeight};
        y += kCardHeight + kCardGap;
        humidity_.frame = {m::kScreenMargin, y, inner, kCardHeight};
        scroll_.setContentLength(y + kCardHeight + kCardGap);
    }

    // A reading arrives every minute; the screen changes only when what it shows does.
    void tick(uint32_t) override {
        uint32_t stamp = climate::version() + svc::settings::version();
        if (stamp != stamp_) refresh();
    }

    void describe(sys::console::Fields& f) const {
        f.text("home_temperature", hero_.reading.temperature);
        f.text("home_humidity", hero_.reading.humidity);
        f.text("home_comfort", hero_.reading.comfort);
        f.text("home_note", hero_.reading.note);
        f.text("home_range", span() == climate::Range::Day ? "day" : "week");
        f.text("home_history", history_.state == History::State::Chart        ? "chart"
                               : history_.state == History::State::Collecting ? "collecting"
                                                                              : "noclock");
        f.number("home_samples", history_.samples);
        f.text("home_temperature_range", history_.temperatureRange);
        f.text("home_humidity_range", history_.humidityRange);
        f.number("home_scroll", scroll_.offset());
    }

private:
    ui::ScrollView scroll_;
    Hero hero_;
    ui::SegmentedControl range_{{L("日", "Day"), L("周", "Week")}};
    ChartCard temperature_{degrees};
    ChartCard humidity_{percent};
    History history_;
    climate::Range shown_ = climate::Range::Day;
    uint32_t stamp_ = 0;
    bool drawn_ = false;

    climate::Range span() const { return range_.selected() == 0 ? climate::Range::Day : climate::Range::Week; }

    void refresh() {
        stamp_ = climate::version() + svc::settings::version();
        bool fahrenheit = svc::settings::getBool(svc::settings::key::kFahrenheit);
        Reading reading = describeReading(climate::snapshot(), fahrenheit);
        History history = describeHistory(climate::history(span()), span(), fahrenheit, svc::clock::utcOffsetSeconds());
        if (drawn_ && reading == hero_.reading && fahrenheit == hero_.fahrenheit && span() == shown_ &&
            history == history_) {
            return;
        }
        drawn_ = true;
        shown_ = span();
        hero_.reading = std::move(reading);
        hero_.fahrenheit = fahrenheit;
        history_ = std::move(history);
        temperature_.set(L("温度", "Temperature"), history_, history_.temperature, history_.temperatureRange, shown_);
        humidity_.set(L("湿度", "Humidity"), history_, history_.humidity, history_.humidityRange, shown_);
        invalidate();
    }
};

void describe(sys::console::Fields& f) {
    if (gScreen != nullptr) gScreen->describe(f);
}

}  // namespace

std::unique_ptr<ui::Screen> makeRoot() {
    static const bool hooked = (sys::console::addStateHook(describe), true);
    (void)hooked;
    return std::make_unique<HomeScreen>();
}

}  // namespace app::home
