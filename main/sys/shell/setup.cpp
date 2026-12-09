// First-boot setup: greeting, language, Wi-Fi, done. A navigation stack of its own
// that covers the whole screen until it is finished.
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "sys/shell/parts.h"
#include "ui/controls/button.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/list_screen.h"
#include "ui/controls/text_entry.h"
#include "ui/metrics.h"

namespace sys::shell {

namespace {

namespace m = ui::metrics;
namespace type = gfx::type;

constexpr int kActionWidth = 200;
constexpr int kActionBottom = 28;  // from the screen's bottom edge to the button's

core::Rect actionRect(core::Rect bounds) {
    return {(bounds.w - kActionWidth) / 2, bounds.h - kActionBottom - m::kButtonHeight, kActionWidth, m::kButtonHeight};
}

class DoneScreen : public ui::Screen {
public:
    DoneScreen() : start_(L("开始使用", "Get Started")) {
        title = L("完成", "Done");
        navBarHidden = true;
        add(&start_);
        start_.onTap = [] { finishSetup(); };
    }
    void layout() override { start_.frame = actionRect(bounds()); }
    void draw(gfx::Canvas& c) override {
        Screen::draw(c);
        const gfx::Bitmap& icon = gfx::icon::checkmark_circle_fill_32;
        c.drawBitmap(icon, frame.w / 2 - icon.width / 2, 58);
        ui::draw::text(c, {0, 104, frame.w, type::largeTitle.lineHeight}, L("设置完成", "All Set"), type::largeTitle,
                       gfx::Align::Center);
        c.drawTextBox({40, 146, frame.w - 80, 40}, L("随时可以在“设置”中更改这些选项。", "You can change these options any time in Settings."),
                      type::footnote, gfx::Align::Center, gfx::kInk, 2, false);
    }

private:
    ui::Button start_;
};

// Signal strength and a lock, as the trailing accessory of a network row.
class SignalView : public ui::View {
public:
    SignalView(int bars, bool secured) : ui::View({0, 0, 34, 16}), bars_(bars), secured_(secured) {}
    void draw(gfx::Canvas& c) override {
        if (secured_) c.drawBitmap(gfx::icon::lock_fill_12, 0, 2);
        const gfx::Bitmap* icons[] = {&gfx::icon::wifi_1_16, &gfx::icon::wifi_2_16, &gfx::icon::wifi_16};
        c.drawBitmap(*icons[std::clamp(bars_, 1, 3) - 1], 18, 0);
    }

private:
    int bars_;
    bool secured_;
};

class WifiScreen : public ui::ListScreen {
public:
    WifiScreen() : ui::ListScreen(L("无线局域网", "Wi-Fi")) { syncBar(); }

    void onAppear() override {
        if (!svc::settings::getBool(svc::settings::key::kWifiEnabled)) svc::network::setEnabled(true);
        svc::network::scan();
        ListScreen::onAppear();
    }

    void tick(uint32_t) override {
        if (uint32_t seen = svc::network::version(); seen != seen_) {
            seen_ = seen;
            syncBar();
            reload();
            invalidate();
        }
    }

    void build(ui::ListBuilder& b) override {
        auto network = svc::network::snapshot();
        bool connected = network.state == svc::network::State::Connected;
        bool joining = network.state == svc::network::State::Connecting;
        std::string footer = svc::network::failureText(network.lastFailure);
        if (network.results.empty() && !connected) {
            footer = network.scanning ? L("正在搜索网络…", "Looking for networks…") : L("没有找到网络", "No networks found");
        }
        b.section(L("选取网络", "Choose a Network"), footer);
        // A network joined before (an upgrade from older firmware) is listed even
        // when the scan has not seen it yet.
        if (connected && (network.results.empty() || network.results[0].ssid != network.ssid)) {
            b.row({.title = network.ssid, .value = L("已连接", "Connected"), .accessory = ui::Accessory::checkmark(true)});
        }
        for (const auto& found : network.results) {
            bool current = found.ssid == network.ssid;
            ui::Row row{.title = found.ssid};
            if (current && connected) {
                row.value = L("已连接", "Connected");
                row.accessory = ui::Accessory::checkmark(true);
            } else if (current && joining) {
                row.accessory = ui::Accessory::spinner();
            } else {
                row.accessory = ui::Accessory::custom(std::make_unique<SignalView>(found.bars, found.secured));
                row.onTap = [found] { join(found); };
            }
            b.row(std::move(row));
        }
    }

private:
    uint32_t seen_ = 0;

    static void join(const svc::network::Row& network) {
        if (network.known) {
            svc::network::joinKnown(network.ssid);
        } else if (!network.secured) {
            svc::network::join(network.ssid, "");
        } else {
            std::string ssid = network.ssid;
            ui::presentTextEntry({.title = ssid,
                                  .placeholder = L("密码", "Password"),
                                  .returnLabel = L("加入", "Join"),
                                  .secure = true,
                                  .minLength = 8},
                                 [ssid](const std::string& password) { svc::network::join(ssid, password); });
        }
    }

    // "Skip" until there is a connection, then "Next".
    void syncBar() {
        const char* label = svc::network::connected() ? L("下一步", "Next") : L("跳过", "Skip");
        if (!rightItems.empty() && rightItems[0].text == label) return;
        rightItems = {{.text = label, .action = [this] { nav()->push(std::make_unique<DoneScreen>()); }}};
    }
};

class LanguageScreen : public ui::Screen {
public:
    LanguageScreen() { title = "语言 / Language"; }

    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override {
        using Phase = ui::TouchEvent::Phase;
        int row = rowAt(e.pos);
        if (e.phase == Phase::Down) {
            pressed_ = row;
            if (row >= 0) press_.press();
        } else if (e.phase == Phase::Cancel || row != pressed_) {
            press_.cancel();
            pressed_ = -1;
        } else if (e.phase == Phase::Up && pressed_ >= 0) {
            press_.release();
            svc::settings::setString(svc::settings::key::kLanguage, pressed_ == 0 ? "zh" : "en");
            nav()->push(std::make_unique<WifiScreen>());
        }
        invalidate();
    }

    void draw(gfx::Canvas& c) override {
        Screen::draw(c);
        static constexpr const char* kNames[] = {"简体中文", "English"};
        bool english = core::language() == core::Language::English;
        for (int i = 0; i < 2; ++i) {
            core::Rect row = rowRect(i);
            bool pressed = press_.active() && pressed_ == i;
            if (pressed) {
                c.fillRoundRect(row, kRadius);
            } else {
                c.strokeRoundRect(row, kRadius);
            }
            gfx::Paint paint = pressed ? gfx::kPaper : gfx::kInk;
            ui::draw::text(c, {row.x + 20, row.y, row.w - 60, row.h}, kNames[i], type::title, gfx::Align::Left, paint);
            if ((i == 1) == english) ui::draw::checkmark(c, {row.right() - 38, row.midY() - 9, 18, 18}, paint);
        }
    }

private:
    static constexpr int kRowHeight = 60;
    static constexpr int kRadius = 16;
    int pressed_ = -1;
    ui::PressHighlight press_;

    core::Rect rowRect(int index) const {
        core::Rect area = contentRect();
        int top = area.y + (area.h - 2 * kRowHeight - m::kSectionGap) / 2;
        return {40, top + index * (kRowHeight + m::kSectionGap), frame.w - 80, kRowHeight};
    }
    int rowAt(core::Point p) const {
        for (int i = 0; i < 2; ++i) {
            if (rowRect(i).contains(p)) return i;
        }
        return -1;
    }
};

class HelloScreen : public ui::Screen {
public:
    HelloScreen() : next_("") {
        title = "Hello";
        navBarHidden = true;
        add(&next_);
        next_.onTap = [this] { nav()->push(std::make_unique<LanguageScreen>()); };
    }
    void onAppear() override {
        swap_.start(kSwapMs, [this] {
            english_ = !english_;
            invalidate();
        });
    }
    void onDisappear() override { swap_.stop(); }
    void layout() override { next_.frame = actionRect(bounds()); }
    void draw(gfx::Canvas& c) override {
        Screen::draw(c);
        next_.title = english_ ? "Get Started" : "开始设置";
        ui::draw::text(c, {0, 96, frame.w, 40}, english_ ? "Hello" : "你好", type::largeTitle, gfx::Align::Center);
        ui::draw::text(c, {0, 142, frame.w, 20}, english_ ? "Welcome" : "欢迎使用", type::body, gfx::Align::Center);
    }

private:
    static constexpr uint32_t kSwapMs = 2400;
    ui::Button next_;
    Repeater swap_;
    bool english_ = false;
};

class SetupView : public ui::View {
public:
    SetupView() : ui::View({0, 0, m::kScreenWidth, m::kScreenHeight}), nav_(std::make_unique<HelloScreen>()) {
        nav_.frame = bounds();
        nav_.setInsets(0, 0);
        modals_.frame = bounds();
        modals_.topInset = 0;  // Setup has no status bar
        add(&nav_);
        add(&modals_);
        modals_.makeCurrent();
    }
    // Opaque to touches as well as to the eye.
    bool wantsTouch() const override { return true; }
    const ui::NavStack& nav() const { return nav_; }
    ui::NavStack* backStack() { return modals_.count() == 0 ? &nav_ : nullptr; }

private:
    ui::NavStack nav_;
    ui::ModalHost modals_;
};

}  // namespace

std::unique_ptr<ui::View> makeSetupView() {
    return std::make_unique<SetupView>();
}

std::string setupPageTitle(const ui::View& setupView) {
    return static_cast<const SetupView&>(setupView).nav().top()->title;
}

ui::NavStack* setupBackStack(ui::View& setupView) {
    return static_cast<SetupView&>(setupView).backStack();
}

}  // namespace sys::shell
