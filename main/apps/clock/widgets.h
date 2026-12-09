// Pieces the Stopwatch and Timer tabs share: the two circular buttons that sit
// either side of the floating tab bar, and text with fixed-width digits.
#pragma once

#include <string_view>

#include "gfx/canvas.h"
#include "gfx/icons.h"
#include "ui/controls/button.h"
#include "ui/controls/control_metrics.h"

namespace app::clock {

// Top of the floating tab bar on the screen: a tab's own content ends above it.
inline constexpr int kTabBarTop =
    ui::metrics::kScreenHeight - ui::metrics::kTabBarBottomInset - ui::metrics::kTabBarHeight;

// A transport-size circular button for the places either side of the tab bar.
struct FloatButton : ui::IconButton {
    explicit FloatButton(const gfx::Bitmap* icon, bool filled = false)
        : IconButton(icon, ui::metrics::kCircleButtonLarge, filled) {}
};
// Puts the two buttons level with the tab bar, in a tab whose top is `screenY` on
// the screen: the secondary action on the left and the primary on the right.
void placeFloatButtons(ui::View& left, ui::View& right, int screenY);

// Draws `text` ending at x = right with every digit in a cell of the widest
// digit's width, so a running time does not shift as its digits change.
void drawTabular(gfx::Canvas& c, std::string_view text, int right, int top, const gfx::Font& font);

}  // namespace app::clock
