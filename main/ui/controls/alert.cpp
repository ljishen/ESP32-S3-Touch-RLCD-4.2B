#include "ui/controls/alert.h"

#include <cmath>

#include "core/l10n.h"
#include "gfx/typography.h"
#include "ui/controls/control_metrics.h"
#include "ui/motion.h"

namespace ui {

namespace {

namespace m = metrics;

constexpr int kRise = 12;         // an alert comes up this far as it appears
constexpr int kTitleGap = 4;
constexpr int kTextBottomGap = 14;

const gfx::Font* fontFor(AlertButton::Role role) {
    return role == AlertButton::Role::Cancel ? &gfx::type::body : &gfx::type::headline;
}

std::vector<ChoiceList::Item> itemsFor(const std::vector<AlertButton>& buttons) {
    std::vector<ChoiceList::Item> items;
    for (const AlertButton& b : buttons) items.push_back({b.label, fontFor(b.role)});
    return items;
}

}  // namespace

Alert::Alert(std::string title, std::string message, std::vector<AlertButton> buttons)
    : title_(std::move(title)), message_(std::move(message)), buttons_(std::move(buttons)) {
    dismissOnBackdropTap = false;
    if (buttons_.empty()) buttons_.push_back({L("好", "OK"), AlertButton::Role::Default, {}});
    choices_.items = itemsFor(buttons_);
    choices_.horizontal = buttons_.size() == 2;
    choices_.topRule = true;
    choices_.cardRadius = m::kAlertRadius;
    choices_.onPick = [this](int index) {
        auto action = buttons_[index].action;
        dismiss();
        if (action) action();
    };
    add(&choices_);
}

Alert* Alert::show(std::string title, std::string message, std::vector<AlertButton> buttons,
                   ModalHost* host) {
    if (host == nullptr) host = ModalHost::current();
    if (host == nullptr) return nullptr;
    return host->present(
        std::make_unique<Alert>(std::move(title), std::move(message), std::move(buttons)));
}

core::Rect Alert::panelRect() const {
    int rise = static_cast<int>(std::lround((1.0f - shown_.value()) * kRise));
    return {(frame.w - m::kAlertWidth) / 2, (frame.h - height_) / 2 + rise, m::kAlertWidth, height_};
}

core::Rect Alert::buttonRect(int index) const {
    core::Rect cell = choices_.cellRect(index);
    return cell.offset(choices_.frame.x, choices_.frame.y);
}

void Alert::layout() {
    int textW = m::kAlertWidth - 2 * m::kAlertPadding;
    titleHeight_ = gfx::Canvas::measureTextBox(textW, title_, gfx::type::headline, 2);
    messageHeight_ =
        message_.empty() ? 0 : gfx::Canvas::measureTextBox(textW, message_, gfx::type::footnote, 5);
    int rows = choices_.horizontal ? 1 : static_cast<int>(buttons_.size());
    int buttonsH = rows * m::kAlertButtonHeight;
    height_ = m::kAlertPadding + titleHeight_ + (message_.empty() ? 0 : kTitleGap + messageHeight_) +
              kTextBottomGap + buttonsH;
    core::Rect panel = panelRect();
    choices_.frame = {panel.x, panel.bottom() - buttonsH, panel.w, buttonsH};
    choices_.card = {0, buttonsH - panel.h, panel.w, panel.h};
}

void Alert::draw(gfx::Canvas& c) {
    Modal::draw(c);
    core::Rect panel = panelRect();
    c.fillRoundRect(panel, m::kAlertRadius, gfx::kPaper);
    c.strokeRoundRect(panel, m::kAlertRadius, gfx::kInk);
    core::Rect text = {panel.x + m::kAlertPadding, panel.y + m::kAlertPadding,
                       panel.w - 2 * m::kAlertPadding, titleHeight_};
    c.drawTextBox(text, title_, gfx::type::headline, gfx::Align::Center, gfx::kInk, 2, false);
    if (message_.empty()) return;
    text.y += titleHeight_ + kTitleGap;
    text.h = messageHeight_;
    c.drawTextBox(text, message_, gfx::type::footnote, gfx::Align::Center, gfx::kInk, 5, false);
}

void Alert::animateIn() {
    shown_.onUpdate = [this](float) { setNeedsLayout(); };
    shown_.set(0);
    shown_.animateTo(1, Curve::EaseOut, motion::kSelectMs);
}

void Alert::animateOut() {
    shown_.onFinish = [this] { finishDismiss(); };
    shown_.animateTo(0, Curve::EaseIn, motion::kSelectMs);
}

ActionSheet::ActionSheet(std::string title, std::vector<AlertButton> options)
    : title_(std::move(title)), options_(std::move(options)) {
    choices_.items = itemsFor(options_);
    choices_.topRule = !title_.empty();
    choices_.cardRadius = m::kAlertRadius;
    choices_.onPick = [this](int index) {
        auto action = options_[index].action;
        dismiss();
        if (action) action();
    };
    cancel_.items = {{L("取消", "Cancel"), &gfx::type::headline}};
    cancel_.cardRadius = m::kAlertButtonHeight / 2;
    cancel_.onPick = [this](int) { dismiss(); };
    add(&choices_);
    add(&cancel_);
}

ActionSheet* ActionSheet::show(std::string title, std::vector<AlertButton> options,
                               ModalHost* host) {
    if (host == nullptr) host = ModalHost::current();
    if (host == nullptr) return nullptr;
    return host->present(std::make_unique<ActionSheet>(std::move(title), std::move(options)));
}

int ActionSheet::height() const {
    int rows = static_cast<int>(options_.size());
    return titleHeight_ + rows * m::kAlertButtonHeight + m::kActionSheetGap + m::kAlertButtonHeight +
           m::kActionSheetMargin;
}

core::Rect ActionSheet::panelRect() const {
    int h = height();
    int drop = static_cast<int>(std::lround(drop_.value()));
    return {m::kActionSheetMargin, frame.h - h + drop, frame.w - 2 * m::kActionSheetMargin,
            h - m::kActionSheetMargin};
}

float ActionSheet::dimAmount() const {
    return std::clamp(1.0f - drop_.value() / std::max(1, height()), 0.0f, 1.0f);
}

core::Rect ActionSheet::optionRect(int index) const {
    return choices_.cellRect(index).offset(choices_.frame.x, choices_.frame.y);
}

core::Rect ActionSheet::cancelRect() const {
    return cancel_.frame;
}

void ActionSheet::layout() {
    int textW = frame.w - 2 * m::kActionSheetMargin - 2 * m::kAlertPadding;
    titleHeight_ = title_.empty() ? 0
                                  : gfx::Canvas::measureTextBox(textW, title_, gfx::type::footnote, 2) + 20;
    core::Rect panel = panelRect();
    int optionsH = static_cast<int>(options_.size()) * m::kAlertButtonHeight;
    card_ = {panel.x, panel.y, panel.w, titleHeight_ + optionsH};
    choices_.frame = {panel.x, panel.y + titleHeight_, panel.w, optionsH};
    choices_.card = {0, -titleHeight_, card_.w, card_.h};
    cancel_.frame = {panel.x, card_.bottom() + m::kActionSheetGap, panel.w, m::kAlertButtonHeight};
    cancel_.card = cancel_.bounds();
}

void ActionSheet::draw(gfx::Canvas& c) {
    Modal::draw(c);
    c.fillRoundRect(card_, m::kAlertRadius, gfx::kPaper);
    c.strokeRoundRect(card_, m::kAlertRadius, gfx::kInk);
    if (!title_.empty()) {
        c.drawTextBox({card_.x + m::kAlertPadding, card_.y, card_.w - 2 * m::kAlertPadding,
                       titleHeight_},
                      title_, gfx::type::footnote, gfx::Align::Center, gfx::kInk, 2, true);
    }
    c.fillRoundRect(cancel_.frame, cancel_.cardRadius, gfx::kPaper);
    c.strokeRoundRect(cancel_.frame, cancel_.cardRadius, gfx::kInk);
}

void ActionSheet::animateIn() {
    drop_.onUpdate = [this](float) { setNeedsLayout(); };
    drop_.set(static_cast<float>(height()));
    drop_.springTo(0, motion::kSheetSpring, 0);
}

void ActionSheet::animateOut() {
    drop_.onFinish = [this] { finishDismiss(); };
    drop_.springTo(static_cast<float>(height()), motion::kSheetSpring);
}

}  // namespace ui
