// Curved and slanted shapes. Each shape is described by the run of pixels it
// covers on a row, found by testing pixel centres (x + 0.5, y + 0.5) against the
// exact outline. Mirrored halves share one computation, so shapes are symmetric
// by construction; a stroke is an outer shape minus an inner one, which keeps a
// 1 px outline unbroken on every row and column.
#include <algorithm>
#include <cmath>
#include <utility>

#include "gfx/canvas.h"
#include "gfx/raster.h"

namespace gfx {

namespace {

using raster::Target;

// First and one-past-last pixel whose centre lies in the closed interval [lo, hi].
inline int firstPixel(float lo) { return static_cast<int>(std::ceil(lo - 0.5f)); }
inline int endPixel(float hi) { return static_cast<int>(std::floor(hi - 0.5f)) + 1; }

// Smallest k in [0, limit] for which inside(k) holds; inside is monotone and
// true at limit. Corner profiles use this instead of sqrt and pow, which are
// software routines on the ESP32-S3 and would dominate a screen of round rects.
template <typename Inside>
int firstInside(int limit, Inside inside) {
    int lo = 0, hi = limit;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (inside(mid)) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return lo;
}

// Pixels cut from each end of row `i` (counted from the nearer of top and bottom)
// by a quarter circle. Works in half pixels so the test is exact in integers:
// `diameter` is twice the radius, and pixel k of row i has its centre inside when
// (diameter - 2k - 1)^2 + (diameter - 2i - 1)^2 <= diameter^2.
struct RoundCorner {
    int diameter;
    int operator()(int i) const {
        int dy = diameter - 2 * i - 1;
        if (dy <= 0) return 0;
        return firstInside(diameter / 2, [&](int k) {
            int dx = diameter - 2 * k - 1;
            return dx * dx + dy * dy <= diameter * diameter;
        });
    }
};

// The same for a superellipse |u|^5 + |v|^5 = 1 inscribed in a w x h box.
struct SquircleCorner {
    int w, h;
    int operator()(int i) const {
        auto fifth = [](float x) { return x * x * x * x * x; };
        float a = static_cast<float>(w) / 2, b = static_cast<float>(h) / 2;
        float room = 1.0f - fifth((b - (static_cast<float>(i) + 0.5f)) / b);
        return firstInside(w / 2, [&](int k) {
            float u = (a - (static_cast<float>(k) + 0.5f)) / a;
            return u <= 0 || fifth(u) <= room;
        });
    }
};

// A rectangle whose rows are shortened symmetrically by a corner profile.
template <typename Corner>
struct InsetRows {
    Rect r;
    Corner corner;
    bool operator()(int y, int& x0, int& x1) const {
        if (y < r.y || y >= r.bottom()) return false;
        int inset = corner(std::min(y - r.y, r.bottom() - 1 - y));
        x0 = r.x + inset;
        x1 = r.right() - inset;
        return x0 < x1;
    }
};

struct DiscRows {
    float cx, cy, radius;
    bool operator()(int y, int& x0, int& x1) const {
        float dy = static_cast<float>(y) + 0.5f - cy;
        float d2 = radius * radius - dy * dy;
        if (radius <= 0 || d2 < 0) return false;
        float half = std::sqrt(d2);
        x0 = firstPixel(cx - half);
        x1 = endPixel(cx + half);
        return x0 < x1;
    }
};

struct NoRows {
    bool operator()(int, int&, int&) const { return false; }
};

// Paints `outer` minus `inner` for rows [y0, y1).
template <typename Outer, typename Inner>
void paintRows(const Target& t, int y0, int y1, Paint p, const Outer& outer, const Inner& inner) {
    y0 = std::max(y0, t.clip.y);
    y1 = std::min(y1, t.clip.bottom());
    for (int y = y0; y < y1; ++y) {
        int a, b, c, d;
        if (!outer(y, a, b)) continue;
        if (inner(y, c, d)) {
            t.span(y, a, std::min(b, c), p);
            t.span(y, std::max(a, d), b, p);
        } else {
            t.span(y, a, b, p);
        }
    }
}

// `diameter` is clamped to the shorter side, which turns the rect into a capsule.
InsetRows<RoundCorner> roundRectRows(Rect r, int diameter) {
    return {r, {std::clamp(diameter, 0, std::max(0, std::min(r.w, r.h)))}};
}

InsetRows<SquircleCorner> squircleRows(Rect r) { return {r, {r.w, r.h}}; }

// Real interval of x satisfying lo <= x * k + c <= hi; false when empty.
bool solveBand(float k, float c, float lo, float hi, float& x0, float& x1) {
    if (std::fabs(k) < 1e-6f) return c >= lo && c <= hi;
    float a = (lo - c) / k, b = (hi - c) / k;
    x0 = std::max(x0, std::min(a, b));
    x1 = std::min(x1, std::max(a, b));
    return x0 <= x1;
}

// A thick segment: the rectangle around the centre line, plus a disc at each
// end when the caps are round. Convex, so every row is one run.
struct SegmentRows {
    float ax, ay, bx, by, half;
    bool roundCaps;
    float length = std::hypot(bx - ax, by - ay);
    bool operator()(int y, int& x0, int& x1) const {
        float yc = static_cast<float>(y) + 0.5f;
        float lo = 1e9f, hi = -1e9f;
        if (length > 1e-4f) {
            float ux = (bx - ax) / length, uy = (by - ay) / length;
            float l = -1e9f, h = 1e9f;
            // Distance across the line within the half thickness, and position
            // along it within the segment; x is measured from ax.
            if (solveBand(-uy, (yc - ay) * ux, -half, half, l, h) &&
                solveBand(ux, (yc - ay) * uy, 0, length, l, h)) {
                lo = ax + l;
                hi = ax + h;
            }
        }
        if (roundCaps) {
            for (auto [cx, cy] : {std::pair{ax, ay}, std::pair{bx, by}}) {
                float d2 = half * half - (yc - cy) * (yc - cy);
                if (d2 < 0) continue;
                float w = std::sqrt(d2);
                lo = std::min(lo, cx - w);
                hi = std::max(hi, cx + w);
            }
        }
        if (lo > hi) return false;
        x0 = firstPixel(lo);
        x1 = endPixel(hi);
        return x0 < x1;
    }
};

inline float degToRad(float deg) { return deg * 0.017453292f; }

}  // namespace

void Canvas::fillRoundRect(Rect r, int radius, Paint p) {
    r = r.offset(state_.origin.x, state_.origin.y);
    paintRows({data_, stride_, state_.clip}, r.y, r.bottom(), p, roundRectRows(r, 2 * radius), NoRows{});
}

void Canvas::strokeRoundRect(Rect r, int radius, Paint p, int thickness) {
    if (thickness <= 0) return;
    r = r.offset(state_.origin.x, state_.origin.y);
    auto outer = roundRectRows(r, 2 * radius);
    // Concentric corners: the inner radius shrinks by the thickness.
    paintRows({data_, stride_, state_.clip}, r.y, r.bottom(), p, outer,
              roundRectRows(r.inset(thickness), outer.corner.diameter - 2 * thickness));
}

void Canvas::fillSquircle(Rect r, Paint p) {
    r = r.offset(state_.origin.x, state_.origin.y);
    paintRows({data_, stride_, state_.clip}, r.y, r.bottom(), p, squircleRows(r), NoRows{});
}

void Canvas::strokeSquircle(Rect r, Paint p, int thickness) {
    if (thickness <= 0) return;
    r = r.offset(state_.origin.x, state_.origin.y);
    paintRows({data_, stride_, state_.clip}, r.y, r.bottom(), p, squircleRows(r),
              squircleRows(r.inset(thickness)));
}

void Canvas::fillCircle(float cx, float cy, float radius, Paint p) { strokeCircle(cx, cy, radius, p, radius); }

void Canvas::strokeCircle(float cx, float cy, float radius, Paint p, float thickness) {
    if (thickness <= 0) return;
    cx += static_cast<float>(state_.origin.x);
    cy += static_cast<float>(state_.origin.y);
    paintRows({data_, stride_, state_.clip}, static_cast<int>(std::floor(cy - radius)),
              static_cast<int>(std::ceil(cy + radius)), p, DiscRows{cx, cy, radius},
              DiscRows{cx, cy, radius - thickness});
}

void Canvas::line(float x0, float y0, float x1, float y1, Paint p, float thickness, bool roundCaps) {
    float ox = static_cast<float>(state_.origin.x), oy = static_cast<float>(state_.origin.y);
    float half = thickness / 2;
    paintRows({data_, stride_, state_.clip}, static_cast<int>(std::floor(std::min(y0, y1) + oy - half)),
              static_cast<int>(std::ceil(std::max(y0, y1) + oy + half)), p,
              SegmentRows{x0 + ox, y0 + oy, x1 + ox, y1 + oy, half, roundCaps}, NoRows{});
}

void Canvas::arc(float cx, float cy, float radius, float thickness, float startDeg, float sweepDeg, Paint p,
                 bool roundCaps) {
    if (sweepDeg < 0) {
        startDeg += sweepDeg;
        sweepDeg = -sweepDeg;
    }
    if (thickness <= 0 || sweepDeg == 0) return;
    cx += static_cast<float>(state_.origin.x);
    cy += static_cast<float>(state_.origin.y);
    float half = thickness / 2;
    float outerR = radius + half, innerR = std::max(0.0f, radius - half);
    Target t{data_, stride_, state_.clip};
    if (sweepDeg >= 360) {
        paintRows(t, static_cast<int>(std::floor(cy - outerR)), static_cast<int>(std::ceil(cy + outerR)), p,
                  DiscRows{cx, cy, outerR}, DiscRows{cx, cy, innerR});
        return;
    }

    // Unit vectors to the two ends (0 degrees = up, clockwise on a y-down screen).
    float a0 = degToRad(startDeg), a1 = degToRad(startDeg + sweepDeg);
    float sx = std::sin(a0), sy = -std::cos(a0), ex = std::sin(a1), ey = -std::cos(a1);
    bool wide = sweepDeg > 180;
    auto covered = [&](float px, float py) {
        float d2 = px * px + py * py;
        if (d2 > outerR * outerR || d2 < innerR * innerR) return false;
        // Clockwise of the start and counter-clockwise of the end; past half a
        // turn those two half-planes are joined instead of intersected.
        bool afterStart = sx * py - sy * px >= 0, beforeEnd = px * ey - py * ex >= 0;
        if (wide ? (afterStart || beforeEnd) : (afterStart && beforeEnd)) return true;
        if (!roundCaps) return false;
        float c0x = px - radius * sx, c0y = py - radius * sy, c1x = px - radius * ex, c1y = py - radius * ey;
        return c0x * c0x + c0y * c0y <= half * half || c1x * c1x + c1y * c1y <= half * half;
    };

    DiscRows outer{cx, cy, outerR};
    // Pixels well inside the hole cannot be covered; skipping them keeps the
    // per-pixel test to the ring itself.
    DiscRows hole{cx, cy, innerR - 1};
    int yEnd = std::min(static_cast<int>(std::ceil(cy + outerR)), t.clip.bottom());
    for (int y = std::max(static_cast<int>(std::floor(cy - outerR)), t.clip.y); y < yEnd; ++y) {
        int a, b, c, d;
        if (!outer(y, a, b)) continue;
        a = std::max(a, t.clip.x);
        b = std::min(b, t.clip.right());
        bool hasHole = hole(y, c, d);
        float py = static_cast<float>(y) + 0.5f - cy;
        int runStart = -1;
        for (int x = a; x <= b; ++x) {
            bool inHole = hasHole && x >= c && x < d;
            bool on = x < b && !inHole && covered(static_cast<float>(x) + 0.5f - cx, py);
            if (on && runStart < 0) runStart = x;
            if (!on && runStart >= 0) {
                t.span(y, runStart, x, p);
                runStart = -1;
            }
        }
    }
}

void Canvas::fillTriangle(Point a, Point b, Point c, Paint p) {
    Point points[3] = {a, b, c};
    fillPolygon(points, 3, p);
}

void Canvas::fillPolygon(const Point* points, int count, Paint p) {
    if (count < 1 || count > kMaxPolygonPoints) return;
    Target t{data_, stride_, state_.clip};
    Point o = state_.origin;
    int top = points[0].y, bottom = points[0].y;
    for (int i = 1; i < count; ++i) {
        top = std::min(top, points[i].y);
        bottom = std::max(bottom, points[i].y);
    }
    top = std::max(top + o.y, t.clip.y);
    bottom = std::min(bottom + o.y, t.clip.bottom() - 1);

    // Vertices sit on pixel centres and the outline belongs to the shape, so a
    // row collects the even-odd interior runs plus the edges and vertices that
    // only touch it; overlapping runs are merged so Invert hits a pixel once.
    struct Run {
        int x0, x1;  // inclusive
    };
    Run runs[2 * kMaxPolygonPoints];
    float crossings[kMaxPolygonPoints];
    for (int y = top; y <= bottom; ++y) {
        int runCount = 0, crossingCount = 0;
        for (int i = 0; i < count; ++i) {
            Point a = points[i] + o, b = points[(i + 1) % count] + o;
            if (a.y > b.y) std::swap(a, b);
            if (y < a.y || y > b.y) continue;
            if (a.y == b.y) {
                runs[runCount++] = {std::min(a.x, b.x), std::max(a.x, b.x)};
            } else if (y == b.y) {
                runs[runCount++] = {b.x, b.x};
            } else {
                crossings[crossingCount++] = static_cast<float>(a.x) + static_cast<float>(y - a.y) *
                                                                           static_cast<float>(b.x - a.x) /
                                                                           static_cast<float>(b.y - a.y);
            }
        }
        std::sort(crossings, crossings + crossingCount);
        for (int i = 0; i + 1 < crossingCount; i += 2) {
            Run run{static_cast<int>(std::ceil(crossings[i])), static_cast<int>(std::floor(crossings[i + 1]))};
            if (run.x0 <= run.x1) runs[runCount++] = run;
        }
        std::sort(runs, runs + runCount, [](const Run& l, const Run& r) { return l.x0 < r.x0; });
        for (int i = 0; i < runCount;) {
            Run merged = runs[i++];
            while (i < runCount && runs[i].x0 <= merged.x1 + 1) merged.x1 = std::max(merged.x1, runs[i++].x1);
            t.span(y, merged.x0, merged.x1 + 1, p);
        }
    }
}

}  // namespace gfx
