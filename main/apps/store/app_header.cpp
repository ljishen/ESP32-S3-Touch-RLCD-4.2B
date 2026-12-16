#include "apps/store/app_header.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "core/l10n.h"
#include "gfx/typography.h"
#include "ui/controls/button.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/progress.h"

namespace app::store {

namespace {

namespace m = ui::metrics;

constexpr int kMargin = 20;
constexpr int kTop = 8;
constexpr int kIconGap = 14;  // the icon to the name
constexpr int kNameHeight = 24;
constexpr int kSubtitleHeight = 18;
constexpr int kActionGap = 6;  // the subtitle to the action
constexpr int kNoteHeight = 22;
constexpr int kFactsGap = 10;  // above and below the strip
constexpr int kFactsHeight = 52;
constexpr int kHeadingHeight = 26;
constexpr int kPartGap = 14;  // after a text

int textLeft() { return kMargin + m::kAppIconSize + kIconGap; }
int actionTop() { return kTop + kNameHeight + kSubtitleHeight + kActionGap; }

}  // namespace

AppHeader::AppHeader() = default;
AppHeader::~AppHeader() = default;

void AppHeader::set(Content content) {
    const ui::Accessory::Kind before = content_.action.kind;
    // A button whose title changes is another action (Open becomes Update): a
    // press on the old one must not run the new one when it is released.
    const bool sameButton = before != ui::Accessory::Kind::Button || content.action.title == content_.action.title;
    content_ = std::move(content);
    width_ = -1;
    ui::Accessory& action = content_.action;
    if (action.kind != before || action_ == nullptr || !sameButton) {
        if (action_ != nullptr) remove(action_);
        action_ = button_ = nullptr;
        ring_ = nullptr;
        spinner_ = nullptr;
        if (action.kind == ui::Accessory::Kind::Button) {
            action_ = button_ = addOwned(std::make_unique<ui::Button>(std::string{}));
        } else if (action.kind == ui::Accessory::Kind::Progress) {
            action_ = ring_ = addOwned(std::make_unique<ui::StopRing>());
        } else if (action.kind == ui::Accessory::Kind::Spinner) {
            action_ = spinner_ = addOwned(std::make_unique<ui::Spinner>());
        }
    }
    ui::Control* control = nullptr;
    if (button_ != nullptr) {
        button_->title = action.title;
        button_->style = action.on ? ui::Button::Style::Filled : ui::Button::Style::Outlined;
        button_->frame.w = std::max(button_->preferredWidth(), m::kRowButtonMinWidth);
        button_->frame.h = m::kRowButtonHeight;
        control = button_;
    } else if (ring_ != nullptr) {
        ring_->setValue(action.value);
        control = ring_;
    }
    if (control != nullptr) {
        control->enabled = static_cast<bool>(action.onTap);
        control->onTap = [this] {
            if (auto tap = content_.action.onTap) tap();
        };
    }
    setNeedsLayout();
    invalidate();
}

void AppHeader::measure(int width) {
    if (width == width_) return;
    width_ = width;
    int textWidth = width - 2 * kMargin;
    whatsNewHeight_ = content_.whatsNew.empty() ? 0 : gfx::Canvas::measureTextBox(textWidth, content_.whatsNew, gfx::type::body);
    descriptionHeight_ =
        content_.description.empty() ? 0 : gfx::Canvas::measureTextBox(textWidth, content_.description, gfx::type::body);
}

int AppHeader::heightFor(int width) {
    measure(width);
    return place(width, nullptr);
}

void AppHeader::layout() {
    if (action_ == nullptr) return;
    // Centred on the row a Button would take, so the ring and the spinner sit
    // where the capsule was.
    action_->frame.x = textLeft();
    action_->frame.y = actionTop() + (m::kRowButtonHeight - action_->frame.h) / 2;
}

void AppHeader::draw(gfx::Canvas& c) {
    measure(frame.w);
    place(frame.w, &c);
}

int AppHeader::place(int width, gfx::Canvas* c) {
    const int left = textLeft(), textWidth = width - left - kMargin;
    const gfx::Paint hairline = gfx::Paint::tone(m::kHairlineTone);
    if (c != nullptr) {
        core::Rect icon{kMargin, kTop, m::kAppIconSize, m::kAppIconSize};
        if (content_.icon != nullptr) {
            c->fillSquircle(icon, gfx::kInk);
            ui::draw::bitmapCentered(*c, *content_.icon, icon, gfx::kPaper);
        } else {
            c->strokeSquircle(icon, gfx::kInk);
        }
        ui::draw::text(*c, {left, kTop, textWidth, kNameHeight}, content_.name, gfx::type::title);
        ui::draw::text(*c, {left, kTop + kNameHeight, textWidth, kSubtitleHeight}, content_.subtitle, gfx::type::footnote);
    }
    int y = std::max(kTop + m::kAppIconSize, actionTop() + m::kRowButtonHeight);
    if (!content_.note.empty()) {
        if (c != nullptr) ui::draw::text(*c, {left, y, textWidth, kNoteHeight}, content_.note, gfx::type::footnote);
        y += kNoteHeight;
    }

    const int inner = width - 2 * kMargin;
    if (!content_.facts[0].second.empty()) {
        y += kFactsGap;
        if (c != nullptr) {
            c->hline(kMargin, y, inner, hairline);
            const int cell = inner / static_cast<int>(content_.facts.size());
            for (size_t i = 0; i < content_.facts.size(); ++i) {
                int x = kMargin + static_cast<int>(i) * cell;
                if (i > 0) c->vline(x, y + 10, kFactsHeight - 20, hairline);
                ui::draw::text(*c, {x + 4, y + 7, cell - 8, 16}, content_.facts[i].first, gfx::type::caption,
                               gfx::Align::Center);
                ui::draw::text(*c, {x + 4, y + 24, cell - 8, 22}, content_.facts[i].second, gfx::type::headline,
                               gfx::Align::Center);
            }
            c->hline(kMargin, y + kFactsHeight, inner, hairline);
        }
        y += kFactsHeight + kFactsGap;
    }

    auto part = [&](const char* heading, const std::string& aside, std::string_view text, int height) {
        if (text.empty()) return;
        if (c != nullptr) {
            ui::draw::text(*c, {kMargin, y, inner, kHeadingHeight}, heading, gfx::type::headline);
            if (!aside.empty()) {
                ui::draw::text(*c, {kMargin, y, inner, kHeadingHeight}, aside, gfx::type::footnote, gfx::Align::Right);
            }
            c->drawTextBox({kMargin, y + kHeadingHeight, inner, height}, text, gfx::type::body, gfx::Align::Left,
                           gfx::kInk, 0, false);
        }
        y += kHeadingHeight + height + kPartGap;
    };
    part(L("新内容", "What's New"), content_.whatsNewVersion, content_.whatsNew, whatsNewHeight_);
    part(L("简介", "Description"), {}, content_.description, descriptionHeight_);
    if (!content_.status.empty()) {
        if (c != nullptr) ui::draw::text(*c, {kMargin, y, inner, kNoteHeight}, content_.status, gfx::type::footnote);
        y += kNoteHeight + kPartGap;
    }
    return y;
}

}  // namespace app::store
