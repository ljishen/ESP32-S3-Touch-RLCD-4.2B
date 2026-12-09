// Alert: a centred card with a title, a message and one to three buttons.
// ActionSheet: a card of options rising from the bottom over a Cancel capsule.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ui/animation.h"
#include "ui/controls/choice_list.h"
#include "ui/sheet.h"

namespace ui {

struct AlertButton {
    // Default is the suggested answer and Destructive the dangerous one: both are
    // set in bold, since there is no colour to tell them apart. Cancel is regular.
    enum class Role : uint8_t { Default, Cancel, Destructive };
    std::string label{};
    Role role = Role::Default;
    std::function<void()> action{};  // run after the alert has started to leave
};

class Alert : public Modal {
public:
    // With no buttons the alert gets a single "OK". Two buttons sit side by side,
    // one or three are stacked.
    Alert(std::string title, std::string message, std::vector<AlertButton> buttons = {});
    // Presents on `host` (default: ModalHost::current()); null without a host.
    static Alert* show(std::string title, std::string message,
                       std::vector<AlertButton> buttons = {}, ModalHost* host = nullptr);

    core::Rect buttonRect(int index) const;  // in the alert's coordinates

    void layout() override;
    void draw(gfx::Canvas& c) override;

protected:
    core::Rect panelRect() const override;
    float dimAmount() const override { return shown_.value(); }
    void animateIn() override;
    void animateOut() override;

private:
    std::string title_;
    std::string message_;
    std::vector<AlertButton> buttons_;
    ChoiceList choices_;
    Animated shown_;  // 0 = away (lowered, no dim), 1 = in place
    int titleHeight_ = 0;
    int messageHeight_ = 0;
    int height_ = 0;
};

class ActionSheet : public Modal {
public:
    // `options` are Default or Destructive; the Cancel capsule is always added.
    explicit ActionSheet(std::string title, std::vector<AlertButton> options);
    static ActionSheet* show(std::string title, std::vector<AlertButton> options,
                             ModalHost* host = nullptr);

    core::Rect optionRect(int index) const;  // in the sheet's coordinates
    core::Rect cancelRect() const;

    void layout() override;
    void draw(gfx::Canvas& c) override;

protected:
    core::Rect panelRect() const override;
    float dimAmount() const override;
    void animateIn() override;
    void animateOut() override;

private:
    std::string title_;
    std::vector<AlertButton> options_;
    ChoiceList choices_;
    ChoiceList cancel_;
    Animated drop_;  // how far the sheet sits below its place, px
    core::Rect card_;
    int titleHeight_ = 0;

    int height() const;
};

}  // namespace ui
