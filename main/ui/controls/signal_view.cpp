#include "ui/controls/signal_view.h"

#include <algorithm>

#include "gfx/icons.h"
#include "ui/controls/control_metrics.h"

namespace ui {

void SignalView::draw(gfx::Canvas& c) {
    if (secured_) c.drawBitmap(gfx::icon::lock_fill_12, 0, 2);
    const gfx::Bitmap* icons[] = {&gfx::icon::wifi_1_16, &gfx::icon::wifi_2_16, &gfx::icon::wifi_16};
    // The arcs a weak signal lacks stay as a dotted ghost, so one bar reads as
    // a signal and not as a stray dot.
    c.drawBitmap(gfx::icon::wifi_16, 18, 0, gfx::Paint::tone(metrics::kDisabledTone));
    c.drawBitmap(*icons[std::clamp(bars_, 1, 3) - 1], 18, 0);
}

}  // namespace ui
