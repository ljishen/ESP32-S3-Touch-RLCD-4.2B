#include "apps/settings/pages.h"

#include <algorithm>

#include "apps/settings/format.h"
#include "core/l10n.h"
#include "gfx/typography.h"
#include "svc/settings.h"
#include "ui/controls/button.h"
#include "ui/controls/label.h"
#include "ui/controls/time_picker.h"
#include "ui/controls/wheel_picker.h"
#include "ui/sheet.h"

namespace app::settings {

namespace {

namespace m = ui::metrics;

Page* gCurrent = nullptr;

class ChoicePage : public Page {
public:
    ChoicePage(std::string title, std::vector<Choice> options, std::function<int()> selected,
               std::function<void(int)> pick, std::string footer)
        : Page(std::move(title)),
          options_(std::move(options)),
          selected_(std::move(selected)),
          pick_(std::move(pick)),
          footer_(std::move(footer)) {}

    void build(ui::ListBuilder& b) override {
        b.section({}, footer_);
        int selected = selected_();
        for (int i = 0; i < static_cast<int>(options_.size()); ++i) {
            b.row({.title = options_[i].title,
                   .value = options_[i].value,
                   .accessory = ui::Accessory::checkmark(i == selected),
                   .onTap = [this, i] {
                       pick_(i);
                       reload();
                   }});
        }
    }

    void tick(uint32_t nowMs) override {
        Page::tick(nowMs);
        // A long list (time zones) opens with the selection in view. The rows exist
        // only after the first layout, so this cannot happen in onAppear.
        if (revealed_ || list().rowCount() == 0) return;
        revealed_ = true;
        int selected = selected_();
        if (selected < 0 || selected >= static_cast<int>(list().rowCount())) return;
        core::Rect row = list().rowFrame(static_cast<size_t>(selected));
        scroll().reveal(row.y - 2 * m::kRowHeight, row.h + 4 * m::kRowHeight, false);
    }

private:
    std::vector<Choice> options_;
    std::function<int()> selected_;
    std::function<void(int)> pick_;
    std::string footer_;
    bool revealed_ = false;
};

// The content of a picker sheet: a title, "Done" and the wheels below them.
class PickerPanel : public ui::View {
public:
    PickerPanel(std::string title, std::unique_ptr<ui::View> picker)
        : title_(std::move(title), gfx::type::headline, gfx::Align::Center),
          done_(L("完成", "Done"), ui::Button::Style::Plain) {
        add(&title_);
        add(&done_);
        picker_ = addOwned(std::move(picker));
    }

    static constexpr int kBarHeight = 32;
    static constexpr int kHeight = kBarHeight + 5 * m::kWheelRowHeight + 16;

    ui::Button& done() { return done_; }

    void layout() override {
        int width = done_.preferredWidth();
        // The label, not the button's padding, sits on the screen margin.
        done_.frame = {frame.w - width - m::kScreenMargin + m::kButtonPadding, (kBarHeight - done_.frame.h) / 2 - 2,
                       width, done_.frame.h};
        int side = frame.w - done_.frame.x;
        title_.frame = {side, -2, frame.w - 2 * side, kBarHeight};
        picker_->frame = {0, kBarHeight, frame.w, 5 * m::kWheelRowHeight};
    }

private:
    ui::Label title_;
    ui::Button done_;
    ui::View* picker_;
};

void presentPicker(std::string title, std::unique_ptr<ui::View> picker) {
    ui::ModalHost* host = ui::ModalHost::current();
    if (host == nullptr) return;
    auto panel = std::make_unique<PickerPanel>(std::move(title), std::move(picker));
    PickerPanel* raw = panel.get();
    ui::Sheet* sheet = host->presentSheet(std::move(panel), m::kSheetHeaderHeight + PickerPanel::kHeight);
    raw->done().onTap = [sheet] { sheet->dismiss(); };
}

// Year, month and day wheels under one band. The day wheel follows the length of
// the month.
class DatePicker : public ui::View {
public:
    static constexpr int kFirstYear = 2025;
    static constexpr int kYears = 40;

    explicit DatePicker(const core::DateTime& date) {
        for (ui::WheelPicker* wheel : {&year_, &month_, &day_}) {
            wheel->showsBand = false;
            wheel->onChange = [this](int) { wheelsChanged(); };
            add(wheel);
        }
        year_.setRange(kYears, [](int i) { return std::to_string(kFirstYear + i) + L("年", ""); });
        month_.setRange(12, [](int i) { return std::string(core::monthName(i + 1)); });
        month_.wraps = true;
        year_.select(std::clamp(date.year - kFirstYear, 0, kYears - 1));
        month_.select(date.month - 1);
        setDays();
        day_.select(clampDay(year(), month(), date.day) - 1);
    }

    std::function<void(int year, int month, int day)> onChange;

    void layout() override {
        bool chinese = core::language() == core::Language::Chinese;
        // Chinese reads year, month, day; English month, day, year.
        ui::WheelPicker* order[3] = {&year_, &month_, &day_};
        if (!chinese) {
            order[0] = &month_;
            order[1] = &day_;
            order[2] = &year_;
        }
        year_.frame.w = chinese ? 92 : 76;  // "2026年" in the selected row's bold face
        month_.frame.w = chinese ? 60 : 108;
        day_.frame.w = 60;
        int width = year_.frame.w + month_.frame.w + day_.frame.w;
        int x = (frame.w - width) / 2;
        band_ = {x - 8, frame.h / 2 - m::kWheelRowHeight / 2, width + 16, m::kWheelRowHeight};
        for (ui::WheelPicker* wheel : order) {
            wheel->frame.x = x;
            wheel->frame.h = frame.h;
            x += wheel->frame.w;
        }
    }

    void draw(gfx::Canvas& c) override { c.strokeRoundRect(band_, m::kWheelBandRadius, gfx::kInk); }

private:
    ui::WheelPicker year_;
    ui::WheelPicker month_;
    ui::WheelPicker day_;
    core::Rect band_;

    int year() const { return kFirstYear + year_.selected(); }
    int month() const { return month_.selected() + 1; }

    void setDays() {
        int count = core::daysInMonth(year(), month());
        if (count == day_.count()) return;
        int day = std::min(day_.selected(), count - 1);
        day_.setRange(count, [](int i) { return std::to_string(i + 1) + L("日", ""); });
        day_.select(day);
    }

    void wheelsChanged() {
        setDays();
        if (auto fn = onChange) fn(year(), month(), day_.selected() + 1);
    }
};

}  // namespace

Page::Page(std::string title, bool largeTitle) : ui::ListScreen(std::move(title), largeTitle) {}

Page::~Page() {
    if (gCurrent == this) gCurrent = nullptr;
}

void Page::onAppear() {
    gCurrent = this;
    seen_ = stamp();
    ListScreen::onAppear();
}

void Page::onDisappear() {
    if (gCurrent == this) gCurrent = nullptr;
}

void Page::tick(uint32_t) {
    uint32_t now = stamp();
    if (now == seen_) return;
    seen_ = now;
    changed();
}

Page* Page::current() {
    return gCurrent;
}

uint32_t Page::stamp() const {
    return svc::settings::version();
}

ui::Row Page::link(const gfx::Bitmap* icon, std::string title, std::string value,
                   std::function<std::unique_ptr<ui::Screen>()> make) {
    return {.icon = icon,
            .title = std::move(title),
            .value = std::move(value),
            .accessory = ui::Accessory::chevron(),
            .onTap = [this, make = std::move(make)] { nav()->push(make()); }};
}

ui::Row Page::link(const gfx::Bitmap* icon, std::string title, std::string value, const char* route) {
    return link(icon, std::move(title), std::move(value), [route] { return makePage(route); });
}

std::unique_ptr<ui::Screen> makeChoices(std::string title, std::vector<Choice> options,
                                        std::function<int()> selected, std::function<void(int)> pick,
                                        std::string footer) {
    return std::make_unique<ChoicePage>(std::move(title), std::move(options), std::move(selected),
                                        std::move(pick), std::move(footer));
}

void presentTimeSheet(std::string title, int minutes, std::function<void(int minutes)> onChange) {
    auto picker = std::make_unique<ui::TimePicker>(use24h());
    picker->setTime(minutes / 60, minutes % 60);
    picker->onChange = [onChange = std::move(onChange)](int hour, int minute) { onChange(hour * 60 + minute); };
    presentPicker(std::move(title), std::move(picker));
}

void presentDateSheet(std::string title, const core::DateTime& date,
                      std::function<void(int year, int month, int day)> onChange) {
    auto picker = std::make_unique<DatePicker>(date);
    picker->onChange = std::move(onChange);
    presentPicker(std::move(title), std::move(picker));
}

const char* onOff(bool on) {
    return on ? L("开", "On") : L("关", "Off");
}

bool use24h() {
    return svc::settings::getBool(svc::settings::key::kTime24h);
}

}  // namespace app::settings
