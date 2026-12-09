#include "gallery.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "sys/console.h"
#include "sys/ui_loop.h"
#include "ui/controls/alert.h"
#include "ui/controls/button.h"
#include "ui/controls/chart.h"
#include "ui/controls/empty_state.h"
#include "ui/controls/label.h"
#include "ui/controls/list_screen.h"
#include "ui/controls/progress.h"
#include "ui/controls/segmented_control.h"
#include "ui/controls/slider.h"
#include "ui/controls/stepper.h"
#include "ui/controls/switch.h"
#include "ui/controls/tab_bar.h"
#include "ui/controls/text_entry.h"
#include "ui/controls/time_picker.h"
#include "ui/nav_stack.h"
#include "ui/sheet.h"

namespace {

namespace m = ui::metrics;
namespace icon = gfx::icon;

// What the scenario test reads back through the console's `state`.
struct State {
    int taps = 0;
    bool switchOn = false;
    int slider = 0;  // percent
    int level = 60;
    int stepper = 3;
    int segment = 0;
    int wheel = 0;
    int hour = 7, minute = 30;
    int duration = 0;
    std::string text;
    std::string alert;
    int tab = 0;
    int items = 4;
    bool wifi = true;
    int checked = 0;
};
State g;

struct Root : ui::View {
    ui::NavStack nav;
    ui::ModalHost modals;
    Root() {
        frame = {0, 0, m::kScreenWidth, m::kScreenHeight};
        add(&nav);
        add(&modals);
        modals.makeCurrent();
    }
    void layout() override { nav.frame = modals.frame = bounds(); }
    void draw(gfx::Canvas& c) override { c.fillRect(bounds(), gfx::kPaper); }
};
Root* gRoot = nullptr;

// A screen whose controls are members placed by hand below the navigation bar.
class Page : public ui::Screen {
protected:
    explicit Page(const char* name) { title = name; }
    // Column layout helper: the next `height` pixels of the content area.
    core::Rect take(int height, int gap = 10) {
        core::Rect r{m::kScreenMargin, y_, frame.w - 2 * m::kScreenMargin, height};
        y_ += height + gap;
        return r;
    }
    void begin() { y_ = contentRect().y + 8; }

private:
    int y_ = 0;
};

class ButtonsPage : public Page {
public:
    ButtonsPage() : Page("Buttons") {
        for (ui::Control* b : std::initializer_list<ui::Control*>{
                 &filled_, &outlined_, &plain_, &disabledFilled_, &disabledOutlined_, &withIcon_,
                 &bar_, &barFilled_, &transport_, &transportFilled_, &key_, &disabledIcon_}) {
            add(b);
            b->onTap = [this] {
                ++g.taps;
                count_.setText("taps " + std::to_string(g.taps));
            };
        }
        disabledFilled_.enabled = disabledOutlined_.enabled = disabledIcon_.enabled = false;
        withIcon_.icon = &icon::plus_16;
        key_.text = "7";
        add(&count_);
    }
    void layout() override {
        begin();
        core::Rect row = take(m::kButtonHeight);
        filled_.frame = {row.x, row.y, 120, row.h};
        outlined_.frame = {row.x + 128, row.y, 120, row.h};
        plain_.frame = {row.x + 256, row.y, 120, row.h};
        row = take(m::kButtonHeight);
        disabledFilled_.frame = {row.x, row.y, 120, row.h};
        disabledOutlined_.frame = {row.x + 128, row.y, 120, row.h};
        withIcon_.frame = {row.x + 256, row.y, 120, row.h};
        row = take(48);
        int x = row.x;
        for (ui::IconButton* b :
             {&bar_, &barFilled_, &transport_, &transportFilled_, &key_, &disabledIcon_}) {
            b->frame.x = x;
            b->frame.y = row.y + (row.h - b->frame.h) / 2;
            x += b->frame.w + 16;
        }
        count_.frame = take(20);
    }

private:
    ui::Button filled_{"Filled"};
    ui::Button outlined_{"Outlined", ui::Button::Style::Outlined};
    ui::Button plain_{"Plain", ui::Button::Style::Plain};
    ui::Button disabledFilled_{L("加入", "Join")};
    ui::Button disabledOutlined_{"Disabled", ui::Button::Style::Outlined};
    ui::Button withIcon_{L("添加", "Add"), ui::Button::Style::Outlined};
    ui::IconButton bar_{&icon::plus_16};
    ui::IconButton barFilled_{&icon::checkmark_16, m::kCircleButtonBar, true};
    ui::IconButton transport_{&icon::backward_fill_24, m::kCircleButtonLarge};
    ui::IconButton transportFilled_{&icon::play_fill_24, m::kCircleButtonLarge, true};
    ui::IconButton key_{nullptr, m::kCircleButtonCalculator};
    ui::IconButton disabledIcon_{&icon::forward_fill_24, m::kCircleButtonLarge, true};
    ui::Label count_{"taps 0", gfx::type::footnote};
};

class TogglesPage : public Page {
public:
    TogglesPage() : Page("Toggles") {
        for (ui::View* v : std::initializer_list<ui::View*>{
                 &switch_, &switchOn_, &switchOff_, &slider_, &stepper_, &segments_, &dots_, &bar_,
                 &ring_, &spinner_, &level_, &value_}) {
            add(v);
        }
        switchOff_.enabled = false;
        switch_.setOn(g.switchOn);
        switch_.onChange = [](bool on) { g.switchOn = on; };
        slider_.setValue(g.slider / 100.0f);
        slider_.onChange = [this](float v) {
            g.slider = static_cast<int>(std::lround(v * 100));
            bar_.setValue(v);
            ring_.setValue(v);
            ring_.setText(std::to_string(g.slider));
        };
        stepper_.setValue(g.stepper);
        stepper_.onChange = [this](int v) {
            g.stepper = v;
            dots_.setCurrent(v % dots_.count());
            value_.setText(std::to_string(v));
        };
        segments_.select(g.segment);
        segments_.onChange = [](int i) { g.segment = i; };
        level_.setValue(g.level / 100.0f);
        level_.onChange = [](float v) { g.level = static_cast<int>(std::lround(v * 100)); };
        bar_.setValue(0.4f);
        ring_.setValue(0.4f);
        ring_.setText("40");
        dots_.setCurrent(g.stepper % 5);
    }
    void layout() override {
        begin();
        int right = frame.w - m::kScreenMargin - 56;  // the level slider's column
        core::Rect row = take(m::kMinTouchTarget, 6);
        switch_.frame.x = row.x;
        switchOn_.frame.x = row.x + 60;
        switchOff_.frame.x = row.x + 120;
        for (ui::Switch* s : {&switch_, &switchOn_, &switchOff_}) s->frame.y = row.y + 6;
        stepper_.frame.x = row.x + 190;
        stepper_.frame.y = row.y + 3;
        value_.frame = {row.x + 282, row.y, 30, row.h};
        row = take(m::kMinTouchTarget, 6);
        slider_.frame = {row.x, row.y, right - 16 - row.x, row.h};
        row = take(m::kSegmentedHeight, 12);
        segments_.frame = {row.x, row.y, right - 16 - row.x, row.h};
        row = take(64);
        ring_.frame = {row.x, row.y, 64, 64};
        spinner_.frame.x = row.x + 84;
        spinner_.frame.y = row.y + 22;
        bar_.frame = {row.x + 130, row.y + 14, 170, m::kSliderTrack};
        dots_.frame = {row.x + 130, row.y + 40, 170, m::kPageDot};
        level_.frame = {right, contentRect().y + 10, 56, 150};
    }

private:
    ui::Switch switch_;
    ui::Switch switchOn_{true};
    ui::Switch switchOff_;
    ui::Slider slider_;
    ui::Stepper stepper_;
    ui::SegmentedControl segments_{{L("日", "Day"), L("周", "Week"), L("月", "Month")}};
    ui::PageDots dots_{5};
    ui::ProgressBar bar_;
    ui::ProgressRing ring_;
    ui::Spinner spinner_;
    ui::LevelSlider level_{&icon::speaker_3_fill_24};
    ui::Label value_{std::to_string(g.stepper), gfx::type::headline};
};

class ListPage : public ui::ListScreen {
public:
    ListPage() : ListScreen("List") {
        for (int i = 0; i < g.items; ++i) names_.push_back("Network " + std::to_string(i + 1));
    }
    void build(ui::ListBuilder& b) override {
        b.section("", L("开启后自动加入已知网络。", "Known networks are joined automatically."));
        b.row({.icon = &icon::wifi_20,
               .title = "Wi-Fi",
               .accessory = ui::Accessory::toggle(&g.wifi, [this](bool) { reload(); })});
        b.row({.icon = &icon::bell_fill_20,
               .title = L("声音", "Sounds"),
               .value = g.wifi ? "On" : "Off",
               .accessory = ui::Accessory::chevron(),
               .onTap = [] { ++g.taps; }});
        b.row({.icon = &icon::arrow_down_circle_fill_20,
               .title = L("软件更新", "Software Update"),
               .subtitle = L("正在检查…", "Checking..."),
               .accessory = ui::Accessory::spinner()});

        b.section(L("已知网络", "KNOWN NETWORKS"));
        for (size_t i = 0; i < names_.size(); ++i) {
            b.row({.title = names_[i],
                   .accessory = ui::Accessory::checkmark(static_cast<int>(i) == g.checked),
                   .onTap =
                       [this, i] {
                           g.checked = static_cast<int>(i);
                           reload();
                       },
                   .onDelete = [this, i] {
                       names_.erase(names_.begin() + static_cast<long>(i));
                       g.items = static_cast<int>(names_.size());
                       reload();
                   }});
        }
        b.section();
        b.row({.title = L("还原所有设置", "Reset All Settings"),
               .destructive = true,
               .onTap = [] { g.alert = "reset"; }});
    }

private:
    std::vector<std::string> names_;
};

class PickersPage : public Page {
public:
    PickersPage() : Page("Pickers") {
        for (ui::View* v : std::initializer_list<ui::View*>{&kind_, &wheel_, &time24_, &time12_,
                                                            &duration_}) {
            add(v);
        }
        wheel_.setItems({"北京", "上海", "深圳", "Paris", "London", "Tokyo", "Sydney"});
        wheel_.frame.w = 140;
        wheel_.onChange = [](int i) { g.wheel = i; };
        time24_.setTime(g.hour, g.minute);
        time12_.setTime(g.hour, g.minute);
        auto timeChanged = [](int h, int min) {
            g.hour = h;
            g.minute = min;
        };
        time24_.onChange = time12_.onChange = timeChanged;
        duration_.onChange = [](int s) { g.duration = s; };
        kind_.onChange = [this](int) { show(); };
        show();
    }
    void layout() override {
        begin();
        kind_.frame = take(m::kSegmentedHeight, 8);
        core::Rect area = take(150);
        wheel_.frame.x = (frame.w - wheel_.frame.w) / 2;
        wheel_.frame.y = area.y;
        for (ui::View* v : {static_cast<ui::View*>(&time24_), static_cast<ui::View*>(&time12_),
                            static_cast<ui::View*>(&duration_)}) {
            v->frame = area;
        }
    }

private:
    ui::SegmentedControl kind_{{"Wheel", "24 h", "12 h", "Duration"}};
    ui::WheelPicker wheel_;
    ui::TimePicker time24_{true};
    ui::TimePicker time12_{false};
    ui::DurationPicker duration_;

    void show() {
        int k = kind_.selected();
        wheel_.hidden = k != 0;
        time24_.hidden = k != 1;
        time12_.hidden = k != 2;
        duration_.hidden = k != 3;
        invalidate();
    }
};

class TextPage : public Page {
public:
    TextPage() : Page("Text") {
        for (ui::View* v : std::initializer_list<ui::View*>{&password_, &search_, &result_}) add(v);
        password_.onTap = [this] {
            ui::presentTextEntry({.title = L("输入密码", "Enter Password"),
                                  .placeholder = L("密码", "Password"),
                                  .returnLabel = L("加入", "Join"),
                                  .secure = true,
                                  .maxLength = 63,
                                  .minLength = 8},
                                 [this](const std::string& text) { done(text); });
        };
        search_.onTap = [this] {
            ui::presentTextEntry({.title = L("城市", "City"),
                                  .placeholder = L("搜索城市", "Search for a city"),
                                  .text = g.text,
                                  .returnLabel = L("搜索", "Search"),
                                  .maxLength = 120},
                                 [this](const std::string& text) { done(text); });
        };
    }
    void layout() override {
        begin();
        password_.frame = take(m::kButtonHeight);
        search_.frame = take(m::kButtonHeight);
        result_.frame = take(24);
    }

private:
    ui::Button password_{"Password"};
    ui::Button search_{"Search", ui::Button::Style::Outlined};
    ui::Label result_{"", gfx::type::body, gfx::Align::Center};

    void done(const std::string& text) {
        g.text = text;
        result_.setText(text);
    }
};

class RingTab : public Page {
public:
    RingTab() : Page("Timer") {
        add(&ring_);
        ring_.thickness = 8;
        ring_.font = &gfx::type::numeral34;
        ring_.setValue(0.7f);
        ring_.setText("3:25");
    }
    void layout() override { ring_.frame = {(frame.w - 150) / 2, 14, 150, 150}; }

private:
    ui::ProgressRing ring_;
};

class EmptyPage : public Page {
public:
    explicit EmptyPage(const char* name = "Empty") : Page(name) {
        add(&empty_);
        empty_.setAction(L("重试", "Try Again"), [] { ++g.taps; });
    }
    void layout() override {
        empty_.frame = contentRect();
        empty_.frame.h -= bottom;
    }
    int bottom = 0;

private:
    ui::EmptyState empty_{&icon::cloud_fog_fill_56, L("无网络连接", "No Connection"),
                          L("连接 Wi-Fi 后才能获取天气。",
                            "Connect to Wi-Fi to get the weather.")};
};

class AlarmsTab : public ui::ListScreen {
public:
    AlarmsTab() : ListScreen(L("闹钟", "Alarms")) {
        list().setBottomPadding(m::kTabBarClearance);
        rightItems.push_back({&icon::plus_16, "", [] { ++g.taps; }, true});
    }
    void build(ui::ListBuilder& b) override {
        const char* times[] = {"06:30", "07:15", "08:00", "09:45", "22:30"};
        for (int i = 0; i < 5; ++i) {
            b.row({.title = times[i],
                   .subtitle = i % 2 ? L("工作日", "Weekdays") : L("每天", "Every day"),
                   .accessory = ui::Accessory::toggle(&on_[i])});
        }
    }

private:
    bool on_[5] = {true, false, true, false, false};
};

std::unique_ptr<ui::Screen> makeTabs() {
    auto tabs = std::make_unique<ui::TabScreen>();
    tabs->addTab(L("闹钟", "Alarm"), &icon::alarm_fill_20, std::make_unique<AlarmsTab>());
    auto empty = std::make_unique<EmptyPage>("Stopwatch");
    empty->bottom = m::kTabBarClearance;
    tabs->addTab(L("秒表", "Stopwatch"), &icon::stopwatch_fill_20, std::move(empty));
    tabs->addTab(L("计时器", "Timer"), &icon::timer_20, std::make_unique<RingTab>());
    tabs->onSelect = [](int index) { g.tab = index; };
    return tabs;
}

class ModalsPage : public Page {
public:
    ModalsPage() : Page("Modals") {
        using Role = ui::AlertButton::Role;
        for (ui::Button* b : {&one_, &two_, &three_, &sheet_}) add(b);
        add(&result_);
        auto set = [this](const char* what) {
            return [this, what] {
                g.alert = what;
                result_.setText(what);
            };
        };
        one_.onTap = [] {
            ui::Alert::show(L("无法加入网络", "Unable to Join"),
                            L("密码不正确。", "The password is incorrect."));
        };
        two_.onTap = [set] {
            ui::Alert::show(L("删除闹钟？", "Delete Alarm?"),
                            L("此操作无法撤销。", "This cannot be undone."),
                            {{L("取消", "Cancel"), Role::Cancel, set("cancel")},
                             {L("删除", "Delete"), Role::Destructive, set("delete")}});
        };
        three_.onTap = [set] {
            ui::Alert::show(L("有可用更新", "Update Available"),
                            L("版本 2.1.0 可以安装。", "Version 2.1.0 is ready to install."),
                            {{L("现在安装", "Install Now"), Role::Default, set("now")},
                             {L("今晚安装", "Install Tonight"), Role::Default, set("tonight")},
                             {L("稍后提醒", "Remind Me Later"), Role::Cancel, set("later")}});
        };
        sheet_.onTap = [set] {
            ui::ActionSheet::show(L("这张照片", "This photo"),
                                  {{L("设为待机照片", "Use on StandBy"), Role::Default, set("use")},
                                   {L("删除照片", "Delete Photo"), Role::Destructive, set("trash")}});
        };
    }
    void layout() override {
        begin();
        for (ui::Button* b : {&one_, &two_, &three_, &sheet_}) b->frame = take(m::kButtonHeight, 8);
        result_.frame = take(20);
    }

private:
    ui::Button one_{"Alert", ui::Button::Style::Outlined};
    ui::Button two_{"Alert, two buttons", ui::Button::Style::Outlined};
    ui::Button three_{"Alert, three buttons", ui::Button::Style::Outlined};
    ui::Button sheet_{"Action sheet", ui::Button::Style::Outlined};
    ui::Label result_{"", gfx::type::footnote, gfx::Align::Center};
};

class ChartsPage : public Page {
public:
    ChartsPage() : Page("Charts") {
        add(&chart_);
        std::vector<float> values;
        for (int i = 0; i < 48; ++i) {
            // Two hours without samples in the middle of the day.
            bool gap = i >= 20 && i < 24;
            values.push_back(gap ? std::nanf("") : 23.0f + 3.2f * std::sin(i * 0.19f) + 0.6f * std::sin(i * 0.9f));
        }
        chart_.setValues(std::move(values));
        chart_.xLabels = {{0, "00:00"}, {12, "06:00"}, {24, "12:00"}, {36, "18:00"}, {47, "24:00"}};
        chart_.format = [](float v) {
            char text[16];
            std::snprintf(text, sizeof text, "%.1f\xC2\xB0", static_cast<double>(v));
            return std::string(text);
        };
        const float ranges[4][3] = {{0.1f, 0.6f, 0.35f}, {0.25f, 0.8f, -1}, {0.4f, 1.0f, -1}, {0.3f, 0.34f, -1}};
        for (int i = 0; i < 4; ++i) {
            bars_[i].set(ranges[i][0], ranges[i][1]);
            if (ranges[i][2] >= 0) bars_[i].setMarker(ranges[i][2]);
            add(&bars_[i]);
        }
    }
    void layout() override {
        begin();
        chart_.frame = take(140);
        for (ui::BarRange& bar : bars_) {
            core::Rect row = take(6, 8);
            bar.frame = {row.x + 100, row.y, 160, row.h};
        }
    }

private:
    ui::LineChart chart_;
    ui::BarRange bars_[4];
};

struct PageEntry {
    const char* id;
    const char* name;
    const gfx::Bitmap* glyph;
    std::unique_ptr<ui::Screen> (*make)();
};

template <typename T>
std::unique_ptr<ui::Screen> make() {
    return std::make_unique<T>();
}

const PageEntry kPages[] = {
    {"buttons", "Buttons", &icon::plus_16, make<ButtonsPage>},
    {"toggles", "Toggles", &icon::circle_lefthalf_fill_20, make<TogglesPage>},
    {"list", "List", &icon::gear_alt_fill_20, make<ListPage>},
    {"pickers", "Pickers", &icon::clock_fill_20, make<PickersPage>},
    {"text", "Text entry", &icon::lock_fill_20, make<TextPage>},
    {"tabs", "Tabs", &icon::calendar_20, makeTabs},
    {"modals", "Modals", &icon::info_circle_fill_20, make<ModalsPage>},
    {"empty", "Empty state", &icon::photo_fill_20, make<EmptyPage>},
    {"charts", "Charts", &icon::house_fill_20, make<ChartsPage>},
};

class GalleryScreen : public ui::ListScreen {
public:
    GalleryScreen() : ListScreen(L("控件", "Controls")) {}
    void build(ui::ListBuilder& b) override {
        b.section();
        for (const PageEntry& page : kPages) {
            b.row({.icon = page.glyph,
                   .title = page.name,
                   .accessory = ui::Accessory::chevron(),
                   .onTap = [this, &page] { nav()->push(page.make()); }});
        }
    }
};

void command(const sys::console::Args& args, sys::console::Writer& out) {
    // A fresh root each time, so every scenario starts from the same state.
    sys::setRoot(nullptr);
    delete gRoot;
    g = State{};
    gRoot = new Root;
    gRoot->nav.push(makeControlsGallery(), false);
    sys::setTouchFilter(nullptr);
    sys::setRoot(gRoot);
    if (args.size() > 1) {
        for (const PageEntry& page : kPages) {
            if (args[1] != page.id) continue;
            gRoot->nav.push(page.make(), false);
            out.line("OK");
            return;
        }
        out.line("ERR unknown page");
        return;
    }
    out.line("OK");
}

void state(sys::console::Fields& f) {
    if (gRoot == nullptr) return;
    f.number("g_depth", static_cast<long long>(gRoot->nav.depth()));
    f.number("g_modals", static_cast<long long>(gRoot->modals.count()));
    f.number("g_scroll", gRoot->nav.top()->scrollOffset());
    f.number("g_taps", g.taps);
    f.flag("g_switch", g.switchOn);
    f.number("g_slider", g.slider);
    f.number("g_level", g.level);
    f.number("g_stepper", g.stepper);
    f.number("g_segment", g.segment);
    f.number("g_wheel", g.wheel);
    f.number("g_hour", g.hour);
    f.number("g_minute", g.minute);
    f.number("g_duration", g.duration);
    f.text("g_text", g.text);
    f.text("g_alert", g.alert);
    f.number("g_tab", g.tab);
    f.number("g_items", g.items);
    f.flag("g_wifi", g.wifi);
    f.number("g_checked", g.checked);
}

}  // namespace

std::unique_ptr<ui::Screen> makeControlsGallery() {
    return std::make_unique<GalleryScreen>();
}

namespace gallery {

void install() {
    sys::console::registerCommand("gallery", command);
    sys::console::addStateHook(state);
}

}  // namespace gallery
