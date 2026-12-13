#include "ui/paging.h"

#include <algorithm>
#include <cmath>

#include "ui/motion.h"

namespace ui::paging {

int step(float shift, float velocity, float pageLength, bool caught) {
    int way = velocity > 0 ? 1 : -1;
    if (std::fabs(velocity) > kFlick) {
        // Dragged toward one side from rest and flicked back: the page stays.
        bool back = !caught && shift != 0 && (shift > 0 ? 1 : -1) != way;
        return back ? 0 : way;
    }
    if (std::fabs(shift) > pageLength / 2) return shift > 0 ? 1 : -1;
    return 0;
}

int towardShown(int step, float shift) {
    if (step == 0 || shift == 0) return step;
    return (shift > 0 ? 1 : -1) == step ? step : 0;
}

float rubberBand(float over, float span) {
    float shown = (1.0f - 1.0f / (std::fabs(over) * motion::kRubberBand / span + 1.0f)) * span;
    return over < 0 ? -shown : shown;
}

float unRubberBand(float shown, float span) {
    float s = std::min(std::fabs(shown), span * 0.95f);
    float over = (span / motion::kRubberBand) * (1.0f / (1.0f - s / span) - 1.0f);
    return shown < 0 ? -over : over;
}

}  // namespace ui::paging
