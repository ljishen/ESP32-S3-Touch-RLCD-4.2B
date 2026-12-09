// Button: a 36 px capsule with a title and an optional leading icon, and
// IconButton: a circle holding one icon or a short text (a calculator key).
#pragma once

#include <string>

#include "gfx/typography.h"
#include "ui/controls/control.h"
#include "ui/metrics.h"

namespace ui {

class Button : public Control {
public:
    // Filled is the primary action (ink is the accent), Outlined the secondary,
    // Plain is text alone.
    enum class Style : uint8_t { Filled, Outlined, Plain };

    explicit Button(std::string title, Style style = Style::Filled);

    std::string title;
    const gfx::Bitmap* icon = nullptr;
    Style style;

    // Width that fits the title and icon with the standard padding.
    int preferredWidth() const;

    void draw(gfx::Canvas& c) override;
};

class IconButton : public Control {
public:
    explicit IconButton(const gfx::Bitmap* icon = nullptr,
                        int diameter = metrics::kCircleButtonBar, bool filled = false);

    const gfx::Bitmap* icon;
    std::string text;  // drawn when there is no icon
    const gfx::Font* font = &gfx::type::title;
    bool filled;

    void draw(gfx::Canvas& c) override;
};

}  // namespace ui
