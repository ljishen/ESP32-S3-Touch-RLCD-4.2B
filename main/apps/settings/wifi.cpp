// Wi-Fi: the switch, the network in use, remembered networks and the ones in range.
#include <algorithm>

#include "apps/settings/format.h"
#include "apps/settings/pages.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "svc/network.h"
#include "ui/controls/alert.h"
#include "ui/controls/text_entry.h"

namespace app::settings {

namespace {

namespace network = svc::network;
using network::Failure;
using network::State;

// Signal strength and a lock, as the trailing accessory of a network row.
class SignalView : public ui::View {
public:
    SignalView(int bars, bool secured) : ui::View({0, 0, 34, 16}), bars_(bars), secured_(secured) {}
    void draw(gfx::Canvas& c) override {
        if (secured_) c.drawBitmap(gfx::icon::lock_fill_12, 0, 2);
        const gfx::Bitmap* icons[] = {&gfx::icon::wifi_1_16, &gfx::icon::wifi_2_16, &gfx::icon::wifi_16};
        // The arcs a weak signal lacks stay as a dotted ghost, so one bar reads as
        // a signal and not as a stray dot.
        c.drawBitmap(gfx::icon::wifi_16, 18, 0, gfx::Paint::tone(ui::metrics::kDisabledTone));
        c.drawBitmap(*icons[std::clamp(bars_, 1, 3) - 1], 18, 0);
    }

private:
    int bars_;
    bool secured_;
};

void confirmForget(const std::string& ssid, std::function<void()> then = {}) {
    ui::Alert::show(L("忽略此网络？", "Forget This Network?"),
                    std::string(L("本机将不再自动加入“", "This device will no longer join “")) + ssid +
                        L("”。", "” automatically."),
                    {{.label = L("取消", "Cancel"), .role = ui::AlertButton::Role::Cancel},
                     {.label = L("忽略", "Forget"),
                      .role = ui::AlertButton::Role::Destructive,
                      .action = [ssid, then = std::move(then)] {
                          network::forget(ssid);
                          if (then) then();
                      }}});
}

// The network in use: its address and signal, and the way to forget it.
class NetworkPage : public Page {
public:
    explicit NetworkPage(std::string ssid) : Page(ssid), ssid_(std::move(ssid)) {}

    uint32_t stamp() const override { return network::version(); }

    void build(ui::ListBuilder& b) override {
        auto net = network::snapshot();
        bool current = net.state == State::Connected && net.ssid == ssid_;
        b.section();
        b.row({.title = L("状态", "Status"), .value = current ? L("已连接", "Connected") : L("未连接", "Not Connected")});
        if (current) {
            b.row({.title = L("IP 地址", "IP Address"), .value = net.ip});
            b.row({.title = L("信号强度", "Signal"),
                   .value = signalText(net.rssi),
                   .accessory = ui::Accessory::custom(std::make_unique<SignalView>(net.bars, false))});
        }
        bool known = std::find(net.known.begin(), net.known.end(), ssid_) != net.known.end();
        if (!known) return;
        b.section();
        b.row({.title = L("忽略此网络", "Forget This Network"), .destructive = true, .onTap = [this] {
                   confirmForget(ssid_, [this] { nav()->pop(); });
               }});
    }

private:
    std::string ssid_;
};

class WifiPage : public Page {
public:
    WifiPage() : Page(L("无线局域网", "Wi-Fi")) {}

    uint32_t stamp() const override { return network::version(); }

    void onAppear() override {
        network::scan();
        Page::onAppear();
    }

    // The outcome of a join is only reported to someone who stayed to see it.
    void onDisappear() override {
        awaiting_.clear();
        Page::onDisappear();
    }

    void changed() override {
        reload();
        reportJoin();
    }

    void build(ui::ListBuilder& b) override {
        auto net = network::snapshot();
        b.section({}, net.enabled ? "" : L("关闭后，天气、语音助手和软件更新将无法使用。",
                                           "Weather, the assistant and software updates need Wi-Fi."));
        b.row({.title = L("无线局域网", "Wi-Fi"),
               .accessory = ui::Accessory::toggle(net.enabled, [](bool on) {
                   network::setEnabled(on);
                   if (on) network::scan();
               })});
        if (!net.enabled) return;

        bool connected = net.state == State::Connected;
        bool joining = net.state == State::Connecting;
        if (connected) {
            std::string ssid = net.ssid;
            b.row(link(nullptr, ssid, L("已连接", "Connected"),
                       [ssid] { return std::make_unique<NetworkPage>(ssid); }));
        } else if (joining) {
            b.row({.title = net.ssid, .accessory = ui::Accessory::spinner()});
        }
        auto active = [&](const std::string& ssid) { return (connected || joining) && ssid == net.ssid; };
        auto visible = [&](const std::string& ssid) -> const network::Row* {
            auto found = std::find_if(net.results.begin(), net.results.end(),
                                      [&](const network::Row& row) { return row.ssid == ssid; });
            return found == net.results.end() ? nullptr : &*found;
        };

        bool header = false;
        for (const std::string& ssid : net.known) {
            if (active(ssid)) continue;
            if (!header) b.section(L("我的网络", "My Networks"));
            header = true;
            const network::Row* seen = visible(ssid);
            ui::Row row{.title = ssid, .onTap = [this, ssid, inRange = seen != nullptr] { knownOptions(ssid, inRange); }};
            if (seen != nullptr) {
                row.accessory = ui::Accessory::custom(std::make_unique<SignalView>(seen->bars, seen->secured));
            } else {
                row.value = L("不在范围内", "Not in Range");
            }
            b.row(std::move(row));
        }

        bool others = std::any_of(net.results.begin(), net.results.end(),
                                  [&](const network::Row& row) { return !row.known && !active(row.ssid); });
        b.section(L("其他网络", "Other Networks"),
                  others ? "" : net.scanning ? L("正在搜索网络…", "Looking for networks…")
                                             : L("附近没有其他网络。", "No other networks in range."));
        for (const network::Row& found : net.results) {
            if (found.known || active(found.ssid)) continue;
            b.row({.title = found.ssid,
                   .accessory = ui::Accessory::custom(std::make_unique<SignalView>(found.bars, found.secured)),
                   .onTap = [this, found] {
                       if (found.secured) {
                           askPassword(found.ssid);
                       } else {
                           join(found.ssid, "");
                       }
                   }});
        }
        if (!others) {
            b.row({.title = L("重新搜索", "Search Again"), .destructive = true, .onTap = [] { network::scan(); }});
        }
    }

private:
    std::string awaiting_;  // the network this screen asked to join, until the outcome is known

    void join(const std::string& ssid, const std::string& password) {
        awaiting_ = ssid;
        network::join(ssid, password);
    }

    void askPassword(const std::string& ssid) {
        ui::presentTextEntry({.title = ssid,
                              .placeholder = L("密码", "Password"),
                              .returnLabel = L("加入", "Join"),
                              .secure = true,
                              .minLength = 8},
                             [this, ssid](const std::string& password) { join(ssid, password); });
    }

    void knownOptions(const std::string& ssid, bool inRange) {
        std::vector<ui::AlertButton> options;
        if (inRange) {
            options.push_back({.label = L("加入此网络", "Join This Network"), .action = [this, ssid] {
                                   awaiting_ = ssid;
                                   network::joinKnown(ssid);
                               }});
        }
        options.push_back({.label = L("忽略此网络", "Forget This Network"),
                           .role = ui::AlertButton::Role::Destructive,
                           .action = [ssid] { confirmForget(ssid); }});
        ui::ActionSheet::show(ssid, std::move(options));
    }

    // Tells the user how the join this screen started has ended, if it failed.
    void reportJoin() {
        if (awaiting_.empty()) return;
        auto net = network::snapshot();
        if (net.state == State::Connecting) return;
        if (net.state == State::Connected && net.ssid == awaiting_) {
            awaiting_.clear();
            return;
        }
        if (net.lastFailure == Failure::None) return;
        std::string ssid = std::move(awaiting_);
        awaiting_.clear();
        if (net.lastFailure == Failure::WrongPassword) {
            ui::Alert::show(L("密码不正确", "Incorrect Password"),
                            std::string(L("无法加入“", "Unable to join “")) + ssid + L("”。", "”."),
                            {{.label = L("取消", "Cancel"), .role = ui::AlertButton::Role::Cancel},
                             {.label = L("重试", "Try Again"), .action = [this, ssid] { askPassword(ssid); }}});
        } else {
            ui::Alert::show(L("无法加入网络", "Unable to Join"),
                            std::string("“") + ssid + L("”：", "”: ") + network::failureText(net.lastFailure));
        }
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeWifi() {
    return std::make_unique<WifiPage>();
}

}  // namespace app::settings
