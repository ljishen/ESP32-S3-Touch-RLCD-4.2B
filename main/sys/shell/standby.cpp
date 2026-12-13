// StandBy: the resting face. Three pages side by side (widgets, clock faces,
// photo); the clock page holds its faces one above the other.
#include <algorithm>
#include <cmath>

#include "core/datetime.h"
#include "core/l10n.h"
#include "core/lunar.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "hal/hal.h"
#include "svc/alarms.h"
#include "svc/audio.h"
#include "svc/battery.h"
#include "svc/climate.h"
#include "svc/clock.h"
#include "svc/photos.h"
#include "svc/settings.h"
#include "svc/weather.h"
#include "sys/shell/parts.h"
#include "sys/ui_loop.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"
#include "ui/metrics.h"
#include "ui/motion.h"

namespace sys::shell {

namespace {

namespace m = ui::metrics;
namespace type = gfx::type;
using Model = StandByView::Model;

constexpr core::Rect kScreen{0, 0, m::kScreenWidth, m::kScreenHeight};
constexpr uint32_t kDotsMs = 2000;
// The seconds hand runs this long after the last touch, then the panel may idle.
constexpr uint32_t kAwakeMs = 30000;
// The next alarm takes the date line when it is this close.
constexpr int64_t kAlarmSoonSeconds = 12 * 3600;

// --- Widgets ------------------------------------------------------------------------

constexpr int kLeftX = 16;
constexpr int kDateY = 86;
constexpr int kTimeY = 118;
constexpr core::Rect kClockArea{0, kDateY - 10, 292, 130};
constexpr core::Rect kWeatherCard{300, 28, 88, 132};
constexpr core::Rect kIndoorCard{300, 172, 88, 100};
constexpr int kCardRadius = 16;

class WidgetsPage : public ui::View {
public:
    explicit WidgetsPage(const StandByView& owner) : ui::View(kScreen), owner_(owner) {}

    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override {
        using Phase = ui::TouchEvent::Phase;
        if (e.phase == Phase::Down) {
            pressed_ = targetAt(e.pos);
            if (pressed_ != nullptr) press_.press();
        } else if (pressed_ == nullptr) {
            return;
        } else if (e.phase == Phase::Cancel || targetAt(e.pos) != pressed_) {
            press_.cancel();
            pressed_ = nullptr;
        } else if (e.phase == Phase::Up) {
            press_.release();
            openApp(pressed_);
        }
        invalidate();
    }

    void draw(gfx::Canvas& c) override {
        const Model& model = owner_.model();
        // The line above the time: what is running now, else the date.
        int x = kLeftX;
        core::Rect line{x, kDateY, kClockArea.w - x, type::headline.lineHeight};
        if (!model.status.empty()) {
            if (const gfx::Bitmap* icon = iconNamed(model.statusIcon, 24)) {
                c.drawBitmap(*icon, x, line.midY() - icon->height / 2);
                line.x += icon->width + 6;
                line.w -= icon->width + 6;
            }
            ui::draw::text(c, line, model.status, type::headline);
        } else {
            int used = ui::draw::text(c, line, model.date, type::headline);
            if (!model.lunar.empty()) {
                ui::draw::text(c, {line.x + used + 10, line.y, line.w - used - 10, line.h}, model.lunar, type::body);
            }
        }
        c.drawText(model.time, x, kTimeY, type::numeral96);

        drawWeather(c, model);
        drawIndoor(c, model);
        if (press_.active() && pressed_ != nullptr && pressed_ != kClockApp) {
            c.fillRoundRect(pressed_ == kWeatherApp ? kWeatherCard : kIndoorCard, kCardRadius, gfx::Paint::invert());
        }
    }

private:
    static constexpr const char* kClockApp = "clock";
    static constexpr const char* kWeatherApp = "weather";
    static constexpr const char* kIndoorApp = "home";

    const StandByView& owner_;
    const char* pressed_ = nullptr;  // id of the app the pressed widget opens
    ui::PressHighlight press_;

    static const char* targetAt(core::Point p) {
        if (kWeatherCard.contains(p)) return kWeatherApp;
        if (kIndoorCard.contains(p)) return kIndoorApp;
        if (kClockArea.contains(p)) return kClockApp;
        return nullptr;
    }

    static void drawWeather(gfx::Canvas& c, const Model& model) {
        const core::Rect card = kWeatherCard;
        c.strokeRoundRect(card, kCardRadius);
        const gfx::Bitmap* icon = iconNamed(model.weatherIcon, 32);
        if (icon == nullptr) icon = &gfx::icon::cloud_fill_32;
        c.drawBitmap(*icon, card.midX() - icon->width / 2, card.y + 12);
        // The degree sign hangs to the right of the digits: centre the digits.
        const gfx::Font& numerals = type::numeral34;
        int width = numerals.width(model.temperature);
        int degree = model.temperature.ends_with("°") ? numerals.width("°") : 0;
        c.drawText(model.temperature, card.midX() - (width - degree) / 2, card.y + 52, numerals);
        ui::draw::text(c, {card.x + 6, card.y + 84, card.w - 12, 18}, model.condition, type::footnote,
                       gfx::Align::Center);
        ui::draw::text(c, {card.x + 6, card.y + 104, card.w - 12, 16}, model.highLow, type::caption,
                       gfx::Align::Center);
    }

    static void drawIndoor(gfx::Canvas& c, const Model& model) {
        const core::Rect card = kIndoorCard;
        c.strokeRoundRect(card, kCardRadius);
        ui::draw::text(c, {card.x + 14, card.y + 10, card.w - 28, 16}, L("室内", "Indoor"), type::caption);
        auto row = [&](const gfx::Bitmap& icon, const std::string& value, int y) {
            c.drawBitmap(icon, card.x + 10, y + 2);
            ui::draw::text(c, {card.x + 34, y, card.w - 40, 24}, value, type::title);
        };
        row(gfx::icon::thermometer_20, model.indoorTemperature, card.y + 32);
        row(gfx::icon::drop_fill_20, model.indoorHumidity, card.y + 62);
    }
};

// --- Clock faces --------------------------------------------------------------------

class DigitalFace : public ui::View {
public:
    explicit DigitalFace(const StandByView& owner) : owner_(owner) {}
    void draw(gfx::Canvas& c) override {
        const Model& model = owner_.model();
        const gfx::Font& numerals = type::numeral120;
        int top = (frame.h - numerals.lineHeight - 18 - type::title.lineHeight) / 2;
        c.drawText(model.time, (frame.w - numerals.width(model.time)) / 2, top, numerals);
        std::string date = model.lunar.empty() ? model.date : model.date + "  " + model.lunar;
        ui::draw::text(c, {m::kScreenMargin, top + numerals.lineHeight + 18, frame.w - 2 * m::kScreenMargin, type::title.lineHeight},
                       date, type::title, gfx::Align::Center);
    }

private:
    const StandByView& owner_;
};

class AnalogFace : public ui::View {
public:
    explicit AnalogFace(const StandByView& owner) : owner_(owner) {}
    void draw(gfx::Canvas& c) override {
        const Model& model = owner_.model();
        const float cx = frame.w / 2.0f, cy = frame.h / 2.0f;
        constexpr float kRadius = 131;
        auto point = [&](float turns, float radius, float& x, float& y) {
            float angle = turns * 6.2831853f;
            x = cx + std::sin(angle) * radius;
            y = cy - std::cos(angle) * radius;
        };
        auto segment = [&](float turns, float from, float to, float thickness) {
            float x0, y0, x1, y1;
            point(turns, from, x0, y0);
            point(turns, to, x1, y1);
            c.line(x0, y0, x1, y1, gfx::kInk, thickness);
        };
        static constexpr const char* kNumerals[] = {"12", "3", "6", "9"};
        for (int hour = 0; hour < 12; ++hour) {
            if (hour % 3 != 0) {
                segment(hour / 12.0f, kRadius - 11, kRadius - 1, 3);
                continue;
            }
            float x, y;
            point(hour / 12.0f, kRadius - 13, x, y);
            const char* text = kNumerals[hour / 3];
            int width = type::title.width(text);
            int left = static_cast<int>(std::lround(x)) - width / 2;
            ui::draw::text(c, {left, static_cast<int>(std::lround(y)) - 12, width, 24}, text, type::title);
        }
        // Tapered hands: a thin stem at the hub that widens into the blade.
        auto hand = [&](float turns, float length, float blade) {
            segment(turns, 0, 20, 3);
            segment(turns, 20, length, blade);
        };
        hand((model.hour % 12 + model.minute / 60.0f) / 12.0f, 70, 9);
        hand(model.minute / 60.0f, 108, 6);
        if (model.second >= 0) segment(model.second / 60.0f, -22, 116, 1.5f);
        c.fillCircle(cx, cy, 6);
        c.fillCircle(cx, cy, 2, gfx::kPaper);
    }

private:
    const StandByView& owner_;
};

class WorldFace : public ui::View {
public:
    explicit WorldFace(const StandByView& owner) : owner_(owner) {}
    void draw(gfx::Canvas& c) override {
        const Model& model = owner_.model();
        const gfx::Font& numerals = type::numeral72;
        auto centred = [&](const std::string& text, const gfx::Font& font, int y) {
            ui::draw::text(c, {m::kScreenMargin, y, frame.w - 2 * m::kScreenMargin, font.lineHeight}, text, font,
                           gfx::Align::Center);
        };
        c.drawText(model.time, (frame.w - numerals.width(model.time)) / 2, 52, numerals);
        centred(model.date, type::title, 124);
        centred(model.lunarLong, type::body, 154);
        c.hline(frame.w / 2 - 60, 190, 120, gfx::Paint::tone(m::kHairlineTone));
        centred(model.worldTime, type::headline, 206);
    }

private:
    const StandByView& owner_;
};

// --- Photo --------------------------------------------------------------------------

class PhotoPage : public ui::View {
public:
    explicit PhotoPage(const StandByView& owner) : owner_(owner) {}
    void draw(gfx::Canvas& c) override {
        const Model& model = owner_.model();
        if (model.photo != nullptr) {
            // Dark appearance inverts the frame; drawn inverted here, the picture stays positive.
            c.drawBitmapOpaque(model.photo->bitmap(), 0, 0, model.dark);
        } else {
            c.drawBitmap(gfx::icon::photo_56, frame.w / 2 - 28, frame.h / 2 - 44);
            ui::draw::text(c, {0, frame.h / 2 + 20, frame.w, 20}, L("没有照片", "No Photo"), type::headline,
                           gfx::Align::Center);
        }
        // The plate: time and date in paper on ink.
        // Two short lines keep it clear of the page dots at the bottom centre.
        constexpr int kHeight = 52, kPad = 12, kRadius = 14;
        int width = std::max(type::title.width(model.time), type::footnote.width(model.date));
        core::Rect plate{m::kScreenMargin, frame.h - m::kScreenMargin - kHeight, width + 2 * kPad, kHeight};
        c.fillRoundRect(plate.inset(-1), kRadius + 1, gfx::kPaper);
        c.fillRoundRect(plate, kRadius);
        ui::draw::text(c, {plate.x + kPad, plate.y + 7, width, 22}, model.time, type::title, gfx::Align::Left,
                       gfx::kPaper);
        ui::draw::text(c, {plate.x + kPad, plate.y + 29, width, 16}, model.date, type::footnote, gfx::Align::Left,
                       gfx::kPaper);
    }

private:
    const StandByView& owner_;
};

}  // namespace

StandByView::StandByView() : ui::View(kScreen) {
    pager_.frame = kScreen;
    pager_.paging = true;
    pager_.showsIndicator = false;
    pager_.setContentLength(kPageCount * frame.w);
    faces_.frame = {kClock * frame.w, 0, frame.w, frame.h};
    faces_.paging = true;
    faces_.showsIndicator = false;
    faces_.setContentLength(kFaceCount * frame.h);

    pages_.push_back(std::make_unique<WidgetsPage>(*this));
    pages_.push_back(std::make_unique<DigitalFace>(*this));
    pages_.push_back(std::make_unique<AnalogFace>(*this));
    pages_.push_back(std::make_unique<WorldFace>(*this));
    pages_.push_back(std::make_unique<PhotoPage>(*this));
    pages_[0]->frame = kScreen;
    for (int face = 0; face < kFaceCount; ++face) {
        pages_[1 + face]->frame = {0, face * frame.h, frame.w, frame.h};
        faces_.content().add(pages_[1 + face].get());
    }
    pages_[4]->frame = {kPhoto * frame.w, 0, frame.w, frame.h};
    pager_.content().add(pages_[0].get());
    pager_.content().add(&faces_);
    pager_.content().add(pages_[4].get());
    add(&pager_);
    layoutIfNeeded();

    setPage(svc::settings::getInt(svc::settings::key::kStandbyPage), false);
    setFace(svc::settings::getInt(svc::settings::key::kStandbyFace), false);
    pager_.onPageChanged = [this](int page) {
        svc::settings::setInt(svc::settings::key::kStandbyPage, page);
    };
    pager_.onScroll = [this](int) { showDots(); };
    faces_.onPageChanged = [](int face) { svc::settings::setInt(svc::settings::key::kStandbyFace, face); };
    model_ = build();
}

StandByView::~StandByView() {
    sys::cancel(dotsTimer_);
}

int StandByView::page() const {
    return pager_.page();
}

int StandByView::face() const {
    return faces_.page();
}

void StandByView::setPage(int page, bool animated) {
    pager_.setPage(page, animated);
    if (pager_.onPageChanged) pager_.onPageChanged(pager_.page());
}

void StandByView::setFace(int face, bool animated) {
    faces_.setPage(face, animated);
    if (faces_.onPageChanged) faces_.onPageChanged(faces_.page());
}

void StandByView::wake() {
    refresh();
    showDots();
}

void StandByView::showDots() {
    if (!dots_) invalidate();
    dots_ = true;
    sys::cancel(dotsTimer_);
    dotsTimer_ = sys::after(kDotsMs, [this] {
        dots_ = false;
        invalidate();
    });
}

bool StandByView::wantsSeconds() const {
    return !hidden && page() == kClock && face() == kAnalog && !svc::battery::lowPowerMode() &&
           hal::millis() - lastInputMs() < kAwakeMs;
}

Model StandByView::build() const {
    namespace key = svc::settings::key;
    Model model;
    model.english = core::language() == core::Language::English;
    model.dark = sys::darkMode();
    bool use24h = svc::settings::getBool(key::kTime24h);
    int64_t now = svc::clock::now();
    core::DateTime local = svc::clock::local();
    model.time = svc::clock::valid() ? svc::clock::timeText() : "--:--";
    model.date = svc::clock::dateText();
    model.hour = local.hour;
    model.minute = local.minute;
    model.worldTime = "UTC  " + core::formatTimeOfDay(core::toCivil(now), use24h);

    if (auto lunar = core::lunar::fromGregorian(local.year, local.month, local.day); lunar.valid) {
        const char* occasion = *lunar.festival != '\0' ? lunar.festival : lunar.solarTerm;
        if (model.english) {
            model.lunarLong = std::string(lunar.monthName) + ", Day " + lunar.dayName;
        } else {
            model.lunar = std::string(lunar.monthName) + lunar.dayName;
            model.lunarLong = lunar.yearName + "年" + model.lunar;
        }
        if (*occasion != '\0') model.lunarLong += std::string(" · ") + occasion;
    }

    auto alarms = svc::alarms::snapshot();
    bool countdown = alarms.timer.state == svc::alarms::TimerState::Running;
    if (countdown || alarms.timer.state == svc::alarms::TimerState::Paused) {
        model.statusIcon = "timer";
        model.status = core::formatDuration((alarms.timer.remainingMs + 999) / 1000);
    } else if (auto playing = svc::audio::snapshot(); playing.state == svc::audio::PlayState::Playing) {
        model.statusIcon = "music_note";
        model.status = playing.title;
    } else {
        int64_t soonest = kAlarmSoonSeconds + 1;
        for (const auto& alarm : alarms.alarms) {
            if (!alarm.enabled) continue;
            core::DateTime next = svc::alarms::nextFire(alarm, local);
            int64_t wait = core::fromCivil(next) - core::fromCivil(local);
            if (wait < soonest) {
                soonest = wait;
                model.statusIcon = "alarm";
                model.status = core::formatTimeOfDay(next, use24h);
                if (!alarm.label.empty()) model.status += "  " + alarm.label;
            }
        }
    }
    if (wantsSeconds()) model.second = local.second;

    if (auto weather = svc::weather::snapshot(); weather.hasData) {
        const auto& current = weather.forecast.current;
        model.hasWeather = true;
        model.weatherIcon = svc::weather::conditionIconName(current.condition, current.isDay);
        model.temperature = svc::weather::formatTemperature(current.temperatureC);
        model.condition = svc::weather::conditionName(current.condition);
        const auto& today = weather.forecast.days[svc::weather::dayAt(weather.forecast, now)];
        model.highLow = svc::weather::formatTemperature(today.maxC) + " / " +
                        svc::weather::formatTemperature(today.minC);
    } else {
        model.temperature = "--";
        model.condition = L("暂无天气", "No Data");
    }
    if (auto climate = svc::climate::snapshot(); climate.valid) {
        model.hasIndoor = true;
        model.indoorTemperature = svc::weather::formatTemperature(climate.temperatureC);
        model.indoorHumidity = std::to_string(static_cast<int>(std::lround(climate.humidityPercent))) + "%";
    } else {
        model.indoorTemperature = model.indoorHumidity = "--";
    }
    if (auto battery = svc::battery::snapshot(); battery.valid && battery.low) model.batteryLow = battery.percent;
    if (svc::photos::count() > 0) model.photo = svc::photos::full(svc::photos::standbyIndex());
    return model;
}

void StandByView::refresh() {
    Model model = build();
    if (model != model_) {
        model_ = std::move(model);
        invalidate();
    }
    // Only a seconds hand or a countdown needs a clock faster than the minute.
    bool countdown = model_.statusIcon == "timer" &&
                     svc::alarms::snapshot().timer.state == svc::alarms::TimerState::Running;
    if (hidden || !(countdown || model_.second >= 0)) {
        second_.stop();
    } else if (!second_.running()) {
        second_.start(1000, [this] { refresh(); });
    }
}

void StandByView::tick(uint32_t) {
    // The minute is scaled so that setting the clock back cannot cancel a version bump.
    uint32_t seen = svc::settings::version() + svc::clock::version() + svc::clock::minuteTick() * 2654435761u +
                    svc::weather::version() + svc::climate::version() + svc::alarms::version() +
                    svc::audio::version() + svc::battery::version() + svc::photos::version() +
                    (sys::darkMode() ? 1u : 0u);
    // A touch restarts the seconds hand without any service changing.
    bool secondsDue = !second_.running() && wantsSeconds();
    if (seen == seen_ && !secondsDue) return;
    seen_ = seen;
    refresh();
}

// StandBy is a sheet of its own: lifted by the home gesture, it must hide what it
// still covers.
void StandByView::draw(gfx::Canvas& c) {
    c.fillRect(bounds(), gfx::kPaper);
}

void StandByView::drawOverlay(gfx::Canvas& c) {
    // The edge Home shows beyond: the lower one lifted away, the upper one rising.
    if (frame.y < 0) c.hline(0, frame.h - 1, frame.w, gfx::kInk);
    if (frame.y > 0) c.hline(0, 0, frame.w, gfx::kInk);
    // Both sit on paper plates so they read over a photograph too.
    if (model_.batteryLow >= 0) {
        std::string percent = std::to_string(model_.batteryLow) + "%";
        int text = type::caption.width(percent);
        int width = kBatteryWidth + 5 + text;
        core::Rect plate{(frame.w - width) / 2 - 8, frame.h - 44, width + 16, 20};
        c.fillRoundRect(plate, plate.h / 2, gfx::kPaper);
        drawBattery(c, plate.x + 8, plate.y + (plate.h - kBatteryHeight) / 2, model_.batteryLow);
        ui::draw::text(c, {plate.x + 8 + kBatteryWidth + 5, plate.y, text, plate.h}, percent, type::caption);
    }
    if (!dots_) return;
    int d = m::kPageDot, pitch = m::kPageDotPitch;
    int width = (kPageCount - 1) * pitch + d;
    core::Rect plate{(frame.w - width) / 2 - 7, frame.h - 20, width + 14, d + 8};
    c.fillRoundRect(plate, plate.h / 2, gfx::kPaper);
    for (int i = 0, x = plate.x + 7; i < kPageCount; ++i, x += pitch) {
        core::Rect dot{x, plate.y + 4, d, d};
        if (i == page()) {
            c.fillRoundRect(dot, d / 2);
        } else {
            c.strokeRoundRect(dot, d / 2);
        }
    }
}

}  // namespace sys::shell
