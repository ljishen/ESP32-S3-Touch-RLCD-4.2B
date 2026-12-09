#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "apps/weather/weather.h"
#include "apps/weather/weather_model.h"
#include "core/datetime.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "sys/app.h"
#include "sys/console.h"
#include "ui/controls/chart.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/empty_state.h"
#include "ui/controls/label.h"
#include "ui/controls/progress.h"
#include "ui/metrics.h"
#include "ui/scroll_view.h"

namespace app::weather {

namespace {

namespace m = ui::metrics;
namespace type = gfx::type;
namespace icon = gfx::icon;
namespace key = svc::settings::key;
using gfx::Align;

constexpr int kInset = m::kRowInset;  // content to a card's outline, as in a list row
constexpr int kCardGap = 12;
// The refresh spinner stays at least this long, so a fast answer still reads as one.
constexpr uint32_t kRefreshShowMs = 600;

std::string percent(int value) {
    return std::to_string(value) + "%";
}

std::string rounded(float value) {
    return std::to_string(std::lround(value));
}

// Icon, condition, high and low on the left; the temperature on the right.
class Hero : public ui::View {
public:
    static constexpr int kHeight = 76;

    void set(const wx::Snapshot& snapshot, const std::string& notice) {
        const wx::Current& now = snapshot.forecast.current;
        const wx::Day& today = snapshot.forecast.days[wx::dayAt(snapshot.forecast, svc::clock::now())];
        icon_ = &conditionIcon(now.condition, now.isDay, 56);
        condition_ = wx::conditionName(now.condition);
        temperature_ = wx::formatTemperature(now.temperatureC);
        range_ = L("最高 ", "H ") + wx::formatTemperature(today.maxC) + L("  最低 ", "  L ") +
                 wx::formatTemperature(today.minC);
        note_ = notice.empty() ? L("体感 ", "Feels like ") + wx::formatTemperature(now.apparentC) : notice;
    }

    void draw(gfx::Canvas& c) override {
        if (icon_ == nullptr) return;
        c.drawBitmap(*icon_, kInset, 8);
        int width = type::numeral72.width(temperature_);
        c.drawText(temperature_, frame.w - kInset - width, 10, type::numeral72);
        int x = kInset + icon_->width + 12;
        int room = frame.w - kInset - width - 12 - x;
        // "Thunderstorm with Hail" needs the smaller bold face.
        const gfx::Font& font = type::title.width(condition_) <= room ? type::title : type::headline;
        ui::draw::text(c, {x, 8, room, 24}, condition_, font);
        ui::draw::text(c, {x, 34, room, 20}, range_, type::body);
        ui::draw::text(c, {x, 55, room, 17}, note_, type::footnote);
    }

private:
    const gfx::Bitmap* icon_ = nullptr;
    std::string condition_, temperature_, range_, note_;
};

// The content of the hourly strip's scroll view: one column per HourCell.
class HourStrip : public ui::View {
public:
    // Seven and a half columns show, so the strip is seen to continue.
    static constexpr int kCellWidth = 50;
    static constexpr int kHeight = 88;

    void set(std::vector<HourCell> cells) {
        cells_ = std::move(cells);
        frame.w = static_cast<int>(cells_.size()) * kCellWidth;
        frame.h = kHeight;
    }
    size_t count() const { return cells_.size(); }

    void draw(gfx::Canvas& c) override {
        core::Rect visible = c.clipBounds();
        for (size_t i = 0; i < cells_.size(); ++i) {
            int x = static_cast<int>(i) * kCellWidth;
            if (x + kCellWidth <= visible.x || x >= visible.right()) continue;
            const HourCell& cell = cells_[i];
            bool hour = cell.kind == HourCell::Kind::Hour;
            const gfx::Bitmap& glyph = hour ? conditionIcon(cell.condition, cell.isDay, 20)
                                       : cell.kind == HourCell::Kind::Sunrise ? icon::sunrise_fill_20
                                                                              : icon::sunset_fill_20;
            ui::draw::text(c, {x, 6, kCellWidth, 15}, cell.label, type::caption, Align::Center);
            c.drawBitmap(glyph, x + (kCellWidth - glyph.width) / 2, 24);
            if (cell.precipitationPercent > 0) {
                ui::draw::text(c, {x, 45, kCellWidth, 15}, percent(cell.precipitationPercent), type::caption,
                               Align::Center);
            }
            ui::draw::text(c, {x, 62, kCellWidth, 20}, cell.value, hour ? type::headline : type::footnote,
                           Align::Center);
        }
    }

private:
    std::vector<HourCell> cells_;
};

// An outlined card; children are placed inside the outline.
class Card : public ui::View {
public:
    void draw(gfx::Canvas& c) override { c.strokeRoundRect(bounds(), m::kSectionRadius); }
};

// Seven rows: day, icon, chance of rain, low, the range bar against the week, high.
class DailyList : public ui::View {
public:
    static constexpr int kRowHeight = 34;
    static constexpr int kHeight = static_cast<int>(wx::kDays) * kRowHeight;

    DailyList() {
        for (ui::BarRange& bar : bars_) add(&bar);
    }

    void set(std::vector<DayRow> rows) {
        rows_ = std::move(rows);
        for (size_t i = 0; i < bars_.size() && i < rows_.size(); ++i) {
            bars_[i].set(rows_[i].lowAt, rows_[i].highAt);
            if (rows_[i].hasMarker) {
                bars_[i].setMarker(rows_[i].markerAt);
            } else {
                bars_[i].clearMarker();
            }
        }
    }

    void layout() override {
        int right = frame.w - kInset - kTemperatureWidth - 10;
        for (size_t i = 0; i < bars_.size(); ++i) {
            int height = bars_[i].frame.h;
            bars_[i].frame = {kBarX, static_cast<int>(i) * kRowHeight + (kRowHeight - height) / 2, right - kBarX,
                              height};
        }
    }

    void draw(gfx::Canvas& c) override {
        c.strokeRoundRect(bounds(), m::kSectionRadius);
        for (size_t i = 0; i < rows_.size(); ++i) {
            const DayRow& row = rows_[i];
            int y = static_cast<int>(i) * kRowHeight;
            if (i > 0) c.hline(kInset, y, frame.w - 2 * kInset, gfx::Paint::tone(m::kHairlineTone));
            ui::draw::text(c, {kInset, y, kIconX - kInset, kRowHeight}, row.name, type::body);
            const gfx::Bitmap& glyph = conditionIcon(row.condition, true, 20);
            c.drawBitmap(glyph, kIconX, y + (kRowHeight - glyph.height) / 2);
            if (row.precipitationPercent > 0) {
                ui::draw::text(c, {kIconX + glyph.width + 3, y, 36, kRowHeight}, percent(row.precipitationPercent),
                               type::caption);
            }
            ui::draw::text(c, {kBarX - 10 - kTemperatureWidth, y, kTemperatureWidth, kRowHeight}, row.low,
                           type::body, Align::Right);
            ui::draw::text(c, {frame.w - kInset - kTemperatureWidth, y, kTemperatureWidth, kRowHeight}, row.high,
                           type::headline, Align::Right);
        }
    }

private:
    static constexpr int kTemperatureWidth = 42;
    static constexpr int kIconX = 68;
    static constexpr int kBarX = 180;

    std::vector<DayRow> rows_;
    std::array<ui::BarRange, wx::kDays> bars_;
};

// Air quality across the width, then humidity, wind, UV and the sun in a 2 x 2 grid.
class DetailCards : public ui::View {
public:
    void set(const wx::Snapshot& snapshot, bool use24h) {
        const wx::Forecast& forecast = snapshot.forecast;
        const wx::Current& now = forecast.current;
        const wx::Day& today = forecast.days[wx::dayAt(forecast, svc::clock::now())];
        hasAir_ = snapshot.air.valid;
        aqi_ = std::to_string(snapshot.air.usAqi);
        aqiCategory_ = snapshot.air.category();
        aqiAt_ = aqiFraction(snapshot.air.usAqi);
        pm25_ = "PM2.5 " + rounded(snapshot.air.pm25) + " µg/m³";
        humidity_ = percent(now.humidityPercent);
        humidityNote_ = humidityNote(now.humidityPercent);
        char speed[16];
        std::snprintf(speed, sizeof speed, "%.1f", static_cast<double>(now.windSpeedMs));
        wind_ = speed;
        windNote_ = std::string(wx::windDirectionName(now.windDirectionDeg)) + L(" ", " · Force ") +
                    std::to_string(now.windBeaufort) + L(" 级", "");
        windFrom_ = now.windDirectionDeg;
        uv_ = rounded(now.uvIndex);
        uvNote_ = std::string(uvCategoryName(now.uvIndex)) + L(" · 今日最高 ", " · Max today ") +
                  rounded(today.uvIndexMax);
        sunrise_ = placeTimeOfDay(forecast, today.sunrise, use24h);
        sunset_ = placeTimeOfDay(forecast, today.sunset, use24h);
    }

    int height() const { return (hasAir_ ? kAirHeight + kCardGap : 0) + 2 * kCardHeight + kCardGap; }

    void draw(gfx::Canvas& c) override {
        int y = 0;
        if (hasAir_) {
            drawAir(c, {0, y, frame.w, kAirHeight});
            y += kAirHeight + kCardGap;
        }
        int width = (frame.w - kCardGap) / 2;
        core::Rect left{0, y, width, kCardHeight}, right{width + kCardGap, y, width, kCardHeight};

        drawValueCard(c, left, L("湿度", "Humidity"), humidity_, "", humidityNote_, &icon::drop_fill_20);
        drawValueCard(c, right, L("风", "Wind"), wind_, "m/s", windNote_, nullptr);
        drawCompass(c, static_cast<float>(right.right() - kInset - kCompassRadius), right.y + 36.0f);

        left.y = right.y = y + kCardHeight + kCardGap;
        drawValueCard(c, left, L("紫外线指数", "UV Index"), uv_, "", uvNote_, &icon::sun_max_fill_20);
        header(c, right, L("日出日落", "Sunrise & Sunset"), nullptr);
        const gfx::Bitmap* glyphs[] = {&icon::sunrise_fill_20, &icon::sunset_fill_20};
        const std::string* times[] = {&sunrise_, &sunset_};
        for (int i = 0; i < 2; ++i) {
            int rowY = right.y + 28 + i * 26;
            c.drawBitmap(*glyphs[i], right.x + kInset, rowY + 2);
            ui::draw::text(c, {right.x + kInset + 28, rowY, right.w - 2 * kInset - 28, 24}, *times[i], type::title);
        }
    }

private:
    static constexpr int kAirHeight = 80;
    static constexpr int kCardHeight = 84;
    static constexpr int kCompassRadius = 19;
    static constexpr int kScaleHeight = 6;

    bool hasAir_ = false;
    float aqiAt_ = 0;
    int windFrom_ = 0;
    std::string aqi_, aqiCategory_, pm25_, humidity_, humidityNote_, wind_, windNote_, uv_, uvNote_, sunrise_,
        sunset_;

    static void header(gfx::Canvas& c, core::Rect r, const char* label, const gfx::Bitmap* glyph) {
        c.strokeRoundRect(r, m::kSectionRadius);
        ui::draw::text(c, {r.x + kInset, r.y + 8, r.w - 2 * kInset - 24, 17}, label, type::footnote);
        if (glyph != nullptr) c.drawBitmap(*glyph, r.right() - kInset - glyph->width, r.y + 8);
    }

    // A figure in the numeral face with its unit, and a line of explanation.
    static void drawValueCard(gfx::Canvas& c, core::Rect r, const char* label, const std::string& value,
                              const char* unit, const std::string& note, const gfx::Bitmap* glyph) {
        header(c, r, label, glyph);
        int advance = c.drawText(value, r.x + kInset, r.y + 31, type::numeral34);
        // The unit stands on the digits' baseline.
        c.drawText(unit, r.x + kInset + advance + 4, r.y + 31 + type::numeral34.lineHeight - type::footnote.ascent,
                   type::footnote);
        ui::draw::text(c, {r.x + kInset, r.y + 61, r.w - 2 * kInset, 17}, note, type::footnote);
    }

    void drawAir(gfx::Canvas& c, core::Rect r) {
        header(c, r, L("空气质量", "Air Quality"), nullptr);
        ui::draw::text(c, {r.midX(), r.y + 8, r.w / 2 - kInset, 17}, pm25_, type::footnote, Align::Right);
        int advance = c.drawText(aqi_, r.x + kInset, r.y + 31, type::numeral34);
        int x = r.x + kInset + advance + 10;
        c.drawText(ui::draw::ellipsize(aqiCategory_, type::headline, r.right() - kInset - x), x,
                   r.y + 31 + type::numeral34.lineHeight - type::headline.ascent, type::headline);

        // The scale: six categories of equal width, and a ring where the index sits.
        core::Rect track{r.x + kInset, r.y + 64, r.w - 2 * kInset, kScaleHeight};
        c.fillRoundRect(track, kScaleHeight / 2, gfx::Paint::tone(m::kSliderTrackTone));
        for (int i = 1; i < 6; ++i) c.fillRect({track.x + track.w * i / 6 - 1, track.y, 2, track.h}, gfx::kPaper);
        float cx = std::clamp(track.x + aqiAt_ * track.w, track.x + 6.0f, track.right() - 6.0f);
        float cy = track.y + kScaleHeight / 2.0f;
        c.fillCircle(std::round(cx), cy, 6, gfx::kPaper);
        c.strokeCircle(std::round(cx), cy, 6, gfx::kInk, 2);
    }

    // A dial with north marked and an arrow flying the way the wind blows.
    void drawCompass(gfx::Canvas& c, float cx, float cy) const {
        const float r = kCompassRadius;
        c.strokeCircle(cx, cy, r);
        for (int quarter = 0; quarter < 4; ++quarter) {
            float a = quarter * 1.5707963f;
            float inner = quarter == 0 ? r - 6 : r - 3;
            c.line(cx + std::sin(a) * inner, cy - std::cos(a) * inner, cx + std::sin(a) * (r - 1),
                   cy - std::cos(a) * (r - 1), gfx::kInk, quarter == 0 ? 2.0f : 1.0f, false);
        }
        float a = (windFrom_ + 180) * 0.017453293f;
        float dx = std::sin(a), dy = -std::cos(a);
        const float reach = r - 8, head = 7, half = 4;
        float tipX = cx + dx * reach, tipY = cy + dy * reach;
        float baseX = tipX - dx * head, baseY = tipY - dy * head;
        c.line(cx - dx * reach, cy - dy * reach, baseX, baseY, gfx::kInk, 2);
        auto point = [](float x, float y) {
            return core::Point{static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y))};
        };
        c.fillTriangle(point(tipX, tipY), point(baseX - dy * half, baseY + dx * half),
                       point(baseX + dy * half, baseY - dx * half));
    }
};

class WeatherScreen;
WeatherScreen* gScreen = nullptr;  // for the console's `state`

class WeatherScreen : public ui::Screen {
public:
    WeatherScreen()
        : loadingLabel_(L("正在获取天气…", "Getting the weather…"), type::footnote, Align::Center),
          empty_(&icon::wifi_slash_56, ""),
          dailyHeader_(L("7 日预报", "7-Day Forecast"), type::footnote),
          footer_("", type::footnote, Align::Center) {
        rightItems.push_back({&icon::search_16, {}, [this] { nav()->push(makeCities()); }, true});

        hours_.showsIndicator = false;
        hours_.setContentInsets(4, 4);
        hours_.content().add(&strip_);
        hourCard_.add(&hours_);
        for (ui::View* v : std::initializer_list<ui::View*>{&hero_, &hourCard_, &dailyHeader_, &daily_, &details_,
                                                            &footer_}) {
            scroll_.content().add(v);
        }
        scroll_.onRefresh = [this] {
            refreshStartedMs_ = nowMs_;
            wx::refresh();
        };
        for (ui::View* v : std::initializer_list<ui::View*>{&scroll_, &spinner_, &loadingLabel_, &empty_}) add(v);
        reload();
        gScreen = this;
    }
    ~WeatherScreen() override {
        if (gScreen == this) gScreen = nullptr;
    }

    void describe(sys::console::Fields& f) {
        f.text("wx_mode", modeName(mode_));
        f.text("wx_place", title);
        f.text("wx_notice", notice_);
        f.number("wx_scroll", scroll_.offset());
        f.number("wx_hour_scroll", hours_.offset());
        f.number("wx_hour_cells", static_cast<long long>(strip_.count()));
        f.flag("wx_refreshing", scroll_.refreshing());
        wx::Snapshot snapshot = wx::snapshot();
        f.flag("wx_auto", snapshot.automatic);
        f.text("wx_temp", snapshot.hasData ? wx::formatTemperature(snapshot.forecast.current.temperatureC) : "");
    }

    void layout() override {
        core::Rect area = contentRect();
        scroll_.frame = area;
        setNavScroll(&scroll_);
        spinner_.frame = {area.midX() - spinner_.frame.w / 2, area.midY() - 24, spinner_.frame.w, spinner_.frame.h};
        loadingLabel_.frame = {area.x, spinner_.frame.bottom() + 8, area.w, 17};
        empty_.frame = area;

        int width = area.w, cardWidth = width - 2 * m::kScreenMargin, y = 0;
        hero_.frame = {0, y, width, Hero::kHeight};
        y += Hero::kHeight + 6;
        // The strip scrolls inside the card's outline.
        hourCard_.frame = {m::kScreenMargin, y, cardWidth, HourStrip::kHeight + 2};
        hours_.frame = hourCard_.bounds().inset(1);
        hours_.setContentLength(strip_.frame.w);
        y += hourCard_.frame.h + m::kSectionGap;
        dailyHeader_.frame = {m::kScreenMargin + kInset, y, cardWidth - 2 * kInset, 17};
        y += 17 + m::kSectionHeaderGap;
        daily_.frame = {m::kScreenMargin, y, cardWidth, DailyList::kHeight};
        y += DailyList::kHeight + m::kSectionGap;
        details_.frame = {m::kScreenMargin, y, cardWidth, details_.height()};
        y += details_.frame.h + kCardGap;
        footer_.frame = {m::kScreenMargin, y, cardWidth, 17};
        scroll_.setContentLength(y + 17 + m::kListBottomPadding);
    }

    void tick(uint32_t nowMs) override {
        nowMs_ = nowMs;
        uint32_t seen = wx::version() + svc::network::version() + svc::settings::version();
        uint32_t minute = svc::clock::minuteTick();
        // The age in the notice counts minutes; nothing else here follows the clock.
        if (seen != seen_ || (!notice_.empty() && minute != minute_)) reload();
        if (scroll_.refreshing() && nowMs - refreshStartedMs_ >= kRefreshShowMs &&
            wx::snapshot().state != wx::State::Loading) {
            scroll_.endRefreshing();
        }
    }

private:
    ui::ScrollView scroll_;
    ui::Spinner spinner_;
    ui::Label loadingLabel_;
    ui::EmptyState empty_;
    Hero hero_;
    Card hourCard_;
    ui::ScrollView hours_{ui::ScrollView::Axis::Horizontal};
    HourStrip strip_;
    ui::Label dailyHeader_;
    DailyList daily_;
    DetailCards details_;
    ui::Label footer_;

    Mode mode_ = Mode::Loading;
    std::string notice_;
    uint32_t seen_ = 0;
    uint32_t minute_ = 0;
    uint32_t nowMs_ = 0;  // of the latest tick
    uint32_t refreshStartedMs_ = 0;

    void reload() {
        seen_ = wx::version() + svc::network::version() + svc::settings::version();
        minute_ = svc::clock::minuteTick();
        wx::Snapshot snapshot = wx::snapshot();
        bool connected = svc::network::connected();
        mode_ = modeFor(snapshot, connected);
        title = snapshot.hasData ? snapshot.place : L("天气", "Weather");
        notice_ = noticeText(snapshot, connected, svc::clock::now());

        scroll_.hidden = mode_ != Mode::Content;
        spinner_.hidden = loadingLabel_.hidden = mode_ != Mode::Loading;
        empty_.hidden = mode_ != Mode::Offline && mode_ != Mode::Failed;
        if (mode_ == Mode::Offline) {
            empty_.icon = &icon::wifi_slash_56;
            empty_.title = L("未连接网络", "No Network");
            empty_.message = L("连接 Wi-Fi 后即可获取天气。", "Connect to Wi-Fi to get the weather.");
            empty_.setAction(L("无线局域网设置", "Wi-Fi Settings"), [] { sys::openApp("settings", "wifi"); });
        } else if (mode_ == Mode::Failed) {
            empty_.icon = &icon::cloud_fill_56;
            empty_.title = L("无法获取天气", "Weather Unavailable");
            empty_.message = L("天气服务暂时没有响应。", "The weather service did not respond.");
            empty_.setAction(L("重试", "Try Again"), [] { wx::refresh(); });
        } else if (mode_ == Mode::Content) {
            bool use24h = svc::settings::getBool(key::kTime24h);
            hero_.set(snapshot, notice_);
            const int64_t now = svc::clock::now();
            strip_.set(hourCells(snapshot.forecast, use24h, now));
            daily_.set(dayRows(snapshot.forecast, now));
            details_.set(snapshot, use24h);
            footer_.setText(std::string("Open-Meteo · ") + L("更新于 ", "Updated ") +
                            core::formatTimeOfDay(svc::clock::toLocal(snapshot.updatedAt), use24h));
        }
        empty_.setNeedsLayout();
        setNeedsLayout();
        invalidate();
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeRoot() {
    static bool hooked = false;
    if (!hooked) {
        hooked = true;
        sys::console::addStateHook([](sys::console::Fields& f) {
            if (gScreen != nullptr) gScreen->describe(f);
        });
    }
    return std::make_unique<WeatherScreen>();
}

}  // namespace app::weather
