// Chart primitives for the apps: LineChart (indoor climate history) and BarRange
// (the temperature range capsule of a forecast row).
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ui/view.h"

namespace ui {

class LineChart : public View {
public:
    struct XLabel {
        int index;  // of the value the label sits under
        std::string text;
    };

    // One value per step along x; NaN marks a gap (no sample), which breaks the line.
    void setValues(std::vector<float> values);
    std::vector<XLabel> xLabels;
    // Text of a value for the axis and the markers. Default: rounded to an integer.
    std::function<std::string(float)> format;
    bool showsExtremes = true;  // ring and value at the minimum and the maximum

    // The range of the y axis: whole numbers around the data.
    float axisMin() const { return lo_; }
    float axisMax() const { return hi_; }

    void draw(gfx::Canvas& c) override;

private:
    std::vector<float> values_;
    float lo_ = 0;
    float hi_ = 1;
    int minIndex_ = -1;
    int maxIndex_ = -1;

    std::string label(float value) const;
};

// A tone track with an ink segment from `low` to `high` (fractions 0..1 of the
// track) and an optional dot at `marker`.
class BarRange : public View {
public:
    BarRange();
    void set(float low, float high);
    void setMarker(float position);  // the current value; clamped into the segment
    void clearMarker();
    void draw(gfx::Canvas& c) override;

private:
    float low_ = 0;
    float high_ = 1;
    float marker_ = 0;
    bool hasMarker_ = false;
};

}  // namespace ui
