#include "apps/clock/widgets.h"

#include <algorithm>

namespace app::clock {

namespace {
// Centre of each button from the nearer screen edge.
constexpr int kFloatInset = 50;
}

void placeFloatButtons(ui::View& left, ui::View& right, int screenY) {
    namespace m = ui::metrics;
    int size = m::kCircleButtonLarge;
    int y = kTabBarTop + (m::kTabBarHeight - size) / 2 - screenY;
    left.frame = {kFloatInset - size / 2, y, size, size};
    right.frame = {m::kScreenWidth - kFloatInset - size / 2, y, size, size};
}

void drawTabular(gfx::Canvas& c, std::string_view text, int right, int top, const gfx::Font& font) {
    int cell = 0;
    for (char digit = '0'; digit <= '9'; ++digit) cell = std::max(cell, font.width({&digit, 1}));
    int x = right;
    for (size_t i = text.size(); i-- > 0;) {
        std::string_view ch = text.substr(i, 1);
        int width = font.width(ch);
        bool digit = ch[0] >= '0' && ch[0] <= '9';
        x -= digit ? cell : width;
        c.drawText(ch, x + (digit ? (cell - width) / 2 : 0), top, font);
    }
}

}  // namespace app::clock
