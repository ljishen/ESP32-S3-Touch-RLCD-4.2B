#include "apps/photos/layout.h"

#include <cmath>

#include "ui/paging.h"

namespace app::photos {

core::Rect cellRect(int index) {
    return {kGutter + index % kColumns * (kThumbW + kGutter), kGridTop + index / kColumns * kRowPitch, kThumbW,
            kThumbH};
}

int cellAt(core::Point p, int count) {
    if (p.x < 0 || p.y < kGridTop) return -1;
    int column = p.x / (kThumbW + kGutter), row = (p.y - kGridTop) / kRowPitch;
    int index = row * kColumns + column;
    if (column >= kColumns || index >= count || !cellRect(index).contains(p)) return -1;
    return index;
}

int gridHeight(int count) {
    int rows = (count + kColumns - 1) / kColumns;
    return kGridTop + rows * kRowPitch - kGutter + kFooterHeight;
}

int pageStep(float offset, float velocity, bool caught, int index, int count) {
    // The pictures move against the finger: the next one comes with offset < 0.
    int step = ui::paging::towardShown(
        ui::paging::step(-offset, -velocity, static_cast<float>(kPagePitch), caught), -offset);
    return index + step >= 0 && index + step < count ? step : 0;
}

core::Rect lerpRect(core::Rect from, core::Rect to, float t) {
    auto mix = [t](int a, int b) { return static_cast<int>(std::lround(a + (b - a) * t)); };
    int x = mix(from.x, to.x), y = mix(from.y, to.y);
    // Interpolating the far edges, not the size, keeps both corners on their paths.
    return {x, y, mix(from.right(), to.right()) - x, mix(from.bottom(), to.bottom()) - y};
}

}  // namespace app::photos
