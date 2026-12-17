// Assistant: enable, wake word, and the binding of this device to the voice service.
#include "apps/settings/format.h"
#include "apps/settings/pages.h"
#include "core/l10n.h"
#include "gfx/typography.h"
#include "svc/assistant.h"
#include "svc/settings.h"
#include "ui/controls/alert.h"
#include "ui/controls/label.h"

namespace app::settings {

namespace {

namespace assistant = svc::assistant;
namespace key = svc::settings::key;
using assistant::State;

const char* stateName(State state) {
    switch (state) {
        case State::Off: return L("已关闭", "Off");
        case State::NeedsNetwork: return L("未联网", "No Network");
        case State::Activating: return L("正在激活…", "Activating…");
        case State::NeedsBinding: return L("等待绑定", "Not Bound");
        case State::Idle: return L("已就绪", "Ready");
        case State::Error: return L("出错", "Error");
        case State::Connecting:
        case State::Listening:
        case State::Thinking:
        case State::Speaking: break;
    }
    return L("对话中", "In Conversation");
}

class AssistantPage : public Page {
public:
    AssistantPage() : Page(L("语音助手", "Assistant")) {}

    uint32_t stamp() const override { return svc::settings::version() + state_; }

    // The service's version also moves with the microphone level during a
    // conversation; the rows only depend on the state and the code.
    void tick(uint32_t nowMs) override {
        if (uint32_t seen = assistant::version(); seen != seenService_) {
            seenService_ = seen;
            auto now = assistant::snapshot();
            if (now.state != shown_.state || now.code != shown_.code || now.message != shown_.message) ++state_;
        }
        Page::tick(nowMs);
    }

    void build(ui::ListBuilder& b) override {
        shown_ = assistant::snapshot();
        bool enabled = svc::settings::getBool(key::kAssistantEnabled);
        b.section({}, L("长按侧边按钮或主屏幕指示条，即可开始对话。使用电池时，待机显示期间不会语音唤醒。",
                        "Hold the side button or the home indicator to start talking. "
                        "On battery, the wake word does not work in StandBy."));
        b.row({.title = L("语音助手", "Assistant"),
               .accessory = ui::Accessory::toggle(enabled, [](bool on) {
                   svc::settings::setBool(key::kAssistantEnabled, on);
               })});
        if (!enabled) return;
        b.row({.title = L("语音唤醒", "Wake Word"),
               .accessory = ui::Accessory::toggle(svc::settings::getBool(key::kWakeWord), [](bool on) {
                   svc::settings::setBool(key::kWakeWord, on);
               })});

        State state = shown_.state;
        std::string note;
        if (state == State::NeedsBinding) {
            note = shown_.message.empty() ? L("在小智控制台 xiaozhi.me 添加设备并输入此绑定码。",
                                              "Add a device in the console at xiaozhi.me and enter this code.")
                                          : shown_.message;
        } else if (state == State::Error) {
            note = shown_.message;
        } else if (state == State::NeedsNetwork) {
            note = L("连接无线局域网后才能使用语音助手。", "The assistant needs a Wi-Fi connection.");
        }
        b.section(L("小智 AI 服务", "XiaoZhi AI Service"), note);
        b.row({.title = L("状态", "Status"), .value = stateName(state)});
        if (state == State::NeedsBinding) {
            auto code = std::make_unique<ui::Label>(groupedCode(shown_.code), gfx::type::title, gfx::Align::Right);
            code->frame = {0, 0, 120, 28};
            b.row({.title = L("绑定码", "Binding Code"), .accessory = ui::Accessory::custom(std::move(code))});
            b.row({.title = L("我已完成绑定", "I Have Entered the Code"), .destructive = true, .onTap = [] {
                       assistant::summon();
                   }});
        } else if (state == State::Error) {
            b.row({.title = L("重试", "Try Again"), .destructive = true, .onTap = [] { assistant::summon(); }});
        } else if (state != State::NeedsNetwork && state != State::Activating) {
            b.section();
            b.row({.title = L("解除绑定", "Unbind This Device"), .destructive = true, .onTap = [] {
                       ui::Alert::show(L("解除绑定？", "Unbind This Device?"),
                                       L("再次使用语音助手前需要重新绑定。", "It must be bound again before the assistant can be used."),
                                       {{.label = L("取消", "Cancel"), .role = ui::AlertButton::Role::Cancel},
                                        {.label = L("解除绑定", "Unbind"),
                                         .role = ui::AlertButton::Role::Destructive,
                                         .action = [] { assistant::unbind(); }}});
                   }});
        }
    }

private:
    assistant::Snapshot shown_;
    uint32_t seenService_ = 0;
    uint32_t state_ = 0;  // bumped when the service's state changes what the rows show
};

}  // namespace

std::unique_ptr<ui::Screen> makeAssistant() {
    return std::make_unique<AssistantPage>();
}

}  // namespace app::settings
