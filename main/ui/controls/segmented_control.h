// SegmentedControl: a capsule of equal segments; the selected one is an ink
// capsule that slides to a new selection.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ui/animation.h"
#include "ui/controls/control_metrics.h"
#include "ui/view.h"

namespace ui {

class SegmentedControl : public View {
public:
    explicit SegmentedControl(std::vector<std::string> segments = {});

    void setSegments(std::vector<std::string> segments);
    int count() const { return static_cast<int>(segments_.size()); }
    int selected() const { return selected_; }
    void select(int index, bool animated = false);  // does not call onChange
    std::function<void(int)> onChange;

    // The segment a touch at x belongs to.
    int segmentAt(int x) const;

    View* hitTest(core::Point local) override;
    bool wantsTouch() const override { return true; }
    void touch(const TouchEvent& e) override;
    void draw(gfx::Canvas& c) override;

private:
    std::vector<std::string> segments_;
    int selected_ = 0;
    Animated pos_;  // selection position in segments

    core::Rect segmentRect(float position) const;
};

}  // namespace ui
