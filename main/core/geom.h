// Integer geometry used by the renderer and the UI toolkit.
#pragma once

#include <algorithm>
#include <cstdint>

namespace core {

struct Point {
    int x = 0;
    int y = 0;
    constexpr Point operator+(Point o) const { return {x + o.x, y + o.y}; }
    constexpr Point operator-(Point o) const { return {x - o.x, y - o.y}; }
    constexpr bool operator==(const Point&) const = default;
};

struct Size {
    int w = 0;
    int h = 0;
    constexpr bool operator==(const Size&) const = default;
};

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    constexpr int right() const { return x + w; }    // exclusive
    constexpr int bottom() const { return y + h; }   // exclusive
    constexpr int midX() const { return x + w / 2; }
    constexpr int midY() const { return y + h / 2; }
    constexpr Point origin() const { return {x, y}; }
    constexpr Size size() const { return {w, h}; }
    constexpr bool empty() const { return w <= 0 || h <= 0; }
    constexpr bool contains(Point p) const {
        return p.x >= x && p.x < right() && p.y >= y && p.y < bottom();
    }
    constexpr Rect inset(int dx, int dy) const { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
    constexpr Rect inset(int d) const { return inset(d, d); }
    constexpr Rect offset(int dx, int dy) const { return {x + dx, y + dy, w, h}; }
    constexpr Rect intersect(Rect o) const {
        int l = std::max(x, o.x), t = std::max(y, o.y);
        int r = std::min(right(), o.right()), b = std::min(bottom(), o.bottom());
        return (r > l && b > t) ? Rect{l, t, r - l, b - t} : Rect{};
    }
    constexpr Rect unite(Rect o) const {
        if (empty()) return o;
        if (o.empty()) return *this;
        int l = std::min(x, o.x), t = std::min(y, o.y);
        int r = std::max(right(), o.right()), b = std::max(bottom(), o.bottom());
        return {l, t, r - l, b - t};
    }
    constexpr bool operator==(const Rect&) const = default;
};

}  // namespace core
