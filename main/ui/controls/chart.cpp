#include "ui/controls/chart.h"

#include <algorithm>
#include <cmath>

#include "gfx/typography.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"

namespace ui {

namespace {

constexpr int kGridStep = 4;      // one dot every 4 px: light enough to sit behind the line
constexpr int kAxisGap = 5;       // y labels to the plot
constexpr int kMarker = 3;        // ring radius
constexpr int kBesideGap = 3;     // ring to a value label placed beside it
constexpr int kBarHeight = 6;

}  // namespace

void LineChart::setValues(std::vector<float> values) {
    values_ = std::move(values);
    minIndex_ = maxIndex_ = -1;
    for (int i = 0; i < static_cast<int>(values_.size()); ++i) {
        if (std::isnan(values_[i])) continue;
        if (minIndex_ < 0 || values_[i] < values_[minIndex_]) minIndex_ = i;
        if (maxIndex_ < 0 || values_[i] > values_[maxIndex_]) maxIndex_ = i;
    }
    lo_ = minIndex_ < 0 ? 0 : std::floor(values_[minIndex_]);
    hi_ = maxIndex_ < 0 ? 1 : std::ceil(values_[maxIndex_]);
    if (hi_ <= lo_) hi_ = lo_ + 1;
    invalidate();
}

std::string LineChart::label(float value) const {
    if (format) return format(value);
    return std::to_string(std::lround(value));
}

void LineChart::draw(gfx::Canvas& c) {
    const gfx::Font& font = gfx::type::caption;
    const float levels[3] = {hi_, (lo_ + hi_) / 2, lo_};
    std::string names[3];
    int gutter = 0;
    for (int i = 0; i < 3; ++i) {
        names[i] = label(levels[i]);
        gutter = std::max(gutter, font.width(names[i]));
    }
    // Room above and below the plot for the marker labels, and below that for the
    // x axis, so the minimum's label never lands on a time.
    int labelH = font.lineHeight;
    core::Rect plot{gutter + kAxisGap, labelH, frame.w - gutter - kAxisGap - kMarker - 1,
                    frame.h - 3 * labelH - 2};
    if (plot.w <= 0 || plot.h <= 0) return;

    auto yOf = [&](float v) { return plot.y + (hi_ - v) / (hi_ - lo_) * (plot.h - 1); };
    int n = static_cast<int>(values_.size());
    auto xOf = [&](int i) { return plot.x + (n > 1 ? static_cast<float>(i) * (plot.w - 1) / (n - 1) : 0); };

    for (int i = 0; i < 3; ++i) {
        int y = static_cast<int>(std::lround(yOf(levels[i])));
        for (int x = plot.x; x < plot.right(); x += kGridStep) c.pixel(x, y);
        draw::text(c, {0, y - labelH / 2, gutter, labelH}, names[i], font, gfx::Align::Right);
    }
    for (const XLabel& x : xLabels) {
        int width = font.width(x.text);
        int left = static_cast<int>(std::lround(xOf(x.index))) - width / 2;
        left = std::clamp(left, plot.x, std::max(plot.x, frame.w - width));
        c.drawText(x.text, left, frame.h - labelH, font);
    }

    for (int i = 0; i < n; ++i) {
        if (std::isnan(values_[i])) continue;
        float x = xOf(i) + 0.5f, y = yOf(values_[i]) + 0.5f;
        if (i + 1 < n && !std::isnan(values_[i + 1])) {
            c.line(x, y, xOf(i + 1) + 0.5f, yOf(values_[i + 1]) + 0.5f, gfx::kInk, 1.6f);
        } else if (i == 0 || std::isnan(values_[i - 1])) {
            c.fillCircle(x, y, 1.5f);  // a sample with gaps on both sides
        }
    }

    if (minIndex_ < 0) return;  // ring and value at the minimum and the maximum
    for (int index : {maxIndex_, minIndex_}) {
        bool isMax = index == maxIndex_;
        float x = xOf(index) + 0.5f, y = yOf(values_[index]) + 0.5f;
        c.fillCircle(x, y, kMarker + 0.5f, gfx::kInk);
        c.fillCircle(x, y, kMarker - 1.0f, gfx::kPaper);
        std::string text = label(values_[index]);
        int width = font.width(text);
        // Above the maximum and below the minimum, where the line cannot be. At an
        // end of the plot the centred label would not fit, and pushed back inside
        // it would read as part of the y axis: there it goes beside the ring.
        int left = static_cast<int>(x) - width / 2;
        int top = isMax ? static_cast<int>(y) - kMarker - labelH - 1 : static_cast<int>(y) + kMarker + 2;
        bool atStart = left < plot.x, atEnd = left + width > frame.w;
        if (atStart || atEnd) {
            left = atStart ? static_cast<int>(x) + kMarker + kBesideGap : static_cast<int>(x) - kMarker - kBesideGap - width;
            top = isMax ? static_cast<int>(y) - labelH : static_cast<int>(y);
        }
        // A paper plate keeps the grid and the line out of the digits.
        c.fillRect({left - 1, top + 1, width + 2, labelH - 2}, gfx::kPaper);
        c.drawText(text, left, top, font);
        if (minIndex_ == maxIndex_) break;
    }
}

BarRange::BarRange() {
    frame.h = kBarHeight;
}

void BarRange::set(float low, float high) {
    low_ = std::clamp(low, 0.0f, 1.0f);
    high_ = std::clamp(high, low_, 1.0f);
    invalidate();
}

void BarRange::setMarker(float position) {
    marker_ = position;
    hasMarker_ = true;
    invalidate();
}

void BarRange::clearMarker() {
    hasMarker_ = false;
    invalidate();
}

void BarRange::draw(gfx::Canvas& c) {
    int h = kBarHeight;
    int y = (frame.h - h) / 2;
    c.fillRoundRect({0, y, frame.w, h}, h / 2, gfx::Paint::tone(metrics::kSliderTrackTone));
    int x0 = static_cast<int>(std::lround(low_ * frame.w));
    int x1 = static_cast<int>(std::lround(high_ * frame.w));
    // Never shorter than a dot, so a day with a 1 degree range still shows.
    if (x1 - x0 < h) {
        x0 = std::clamp((x0 + x1 - h) / 2, 0, std::max(0, frame.w - h));
        x1 = x0 + h;
    }
    c.fillRoundRect({x0, y, x1 - x0, h}, h / 2, gfx::kInk);
    if (!hasMarker_) return;
    int centre = static_cast<int>(std::lround(std::clamp(marker_, 0.0f, 1.0f) * frame.w));
    centre = std::clamp(centre, x0 + h / 2, x1 - h / 2);
    c.fillRoundRect({centre - 2, y + 1, 4, 4}, 2, gfx::kPaper);
}

}  // namespace ui
