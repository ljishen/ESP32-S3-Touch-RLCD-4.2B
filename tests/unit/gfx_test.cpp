#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/crc32.h"
#include "core/utf8.h"
#include "gfx/assets/fonts.h"
#include "gfx/canvas.h"
#include "gfx/debug_font.h"
#include "gfx/png.h"
#include "gfx/typography.h"
#include "test.h"

using namespace gfx;

namespace {

int countInk(const Canvas& c, Rect r) {
    int n = 0;
    for (int y = r.y; y < r.bottom(); ++y)
        for (int x = r.x; x < r.right(); ++x) n += c.get(x, y);
    return n;
}
int countInk(const Canvas& c) { return countInk(c, {0, 0, c.width(), c.height()}); }

bool same(const Canvas& a, const Canvas& b) {
    return a.stride() == b.stride() && a.height() == b.height() &&
           std::memcmp(a.data(), b.data(), static_cast<size_t>(a.stride() * a.height())) == 0;
}

// Left-right and top-bottom mirror symmetry of the canvas content within r.
bool symmetric(const Canvas& c, Rect r) {
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            bool v = c.get(r.x + x, r.y + y);
            if (v != c.get(r.right() - 1 - x, r.y + y) || v != c.get(r.x + x, r.bottom() - 1 - y)) return false;
        }
    return true;
}

// For square r: symmetry about the main diagonal.
bool diagonalSymmetric(const Canvas& c, Rect r) {
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x)
            if (c.get(r.x + x, r.y + y) != c.get(r.x + y, r.y + x)) return false;
    return true;
}

// Whether paper connects (4-neighbour) the canvas corner to `inside`: true means
// an outline around `inside` has a gap.
bool leaks(const Canvas& c, Point inside) {
    int w = c.width(), h = c.height();
    std::vector<uint8_t> seen(static_cast<size_t>(w * h), 0);
    std::vector<Point> stack{{0, 0}};
    while (!stack.empty()) {
        Point p = stack.back();
        stack.pop_back();
        if (p.x < 0 || p.y < 0 || p.x >= w || p.y >= h || c.get(p.x, p.y)) continue;
        uint8_t& s = seen[static_cast<size_t>(p.y * w + p.x)];
        if (s) continue;
        s = 1;
        if (p == inside) return true;
        for (Point d : {Point{1, 0}, Point{-1, 0}, Point{0, 1}, Point{0, -1}}) stack.push_back(p + d);
    }
    return false;
}

// Every ink pixel has at least two ink 8-neighbours: no stubs, no isolated dots.
bool outlineConnected(const Canvas& c) {
    for (int y = 0; y < c.height(); ++y)
        for (int x = 0; x < c.width(); ++x) {
            if (!c.get(x, y)) continue;
            int n = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) n += (dx || dy) && c.get(x + dx, y + dy);
            if (n < 2) return false;
        }
    return true;
}

// Number of 8-connected groups of ink.
int inkComponents(const Canvas& c) {
    int w = c.width(), h = c.height(), groups = 0;
    std::vector<uint8_t> seen(static_cast<size_t>(w * h), 0);
    std::vector<Point> stack;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (!c.get(x, y) || seen[static_cast<size_t>(y * w + x)]) continue;
            ++groups;
            stack.push_back({x, y});
            while (!stack.empty()) {
                Point p = stack.back();
                stack.pop_back();
                if (!c.get(p.x, p.y) || seen[static_cast<size_t>(p.y * w + p.x)]) continue;
                seen[static_cast<size_t>(p.y * w + p.x)] = 1;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) stack.push_back({p.x + dx, p.y + dy});
            }
        }
    return groups;
}

bool everyRowAndColumnInked(const Canvas& c, Rect r) {
    for (int y = r.y; y < r.bottom(); ++y)
        if (countInk(c, {r.x, y, r.w, 1}) == 0) return false;
    for (int x = r.x; x < r.right(); ++x)
        if (countInk(c, {x, r.y, 1, r.h}) == 0) return false;
    return true;
}

// An 11 x 3 test pattern with no symmetry.
const uint8_t kPatternData[] = {0b10110010, 0b11100000, 0b01001101, 0b00100000, 0b11110000, 0b10100000};
const Bitmap kPattern{kPatternData, 11, 3};
bool patternAt(int x, int y) {
    if (x < 0 || y < 0 || x >= kPattern.width || y >= kPattern.height) return false;
    return kPatternData[y * 2 + (x >> 3)] & (0x80 >> (x & 7));
}

}  // namespace

TEST(canvas_starts_as_paper) {
    Canvas c(37, 5);
    CHECK_EQ(c.stride(), 5);
    CHECK_EQ(countInk(c), 0);
    CHECK(c.clipBounds() == (Rect{0, 0, 37, 5}));
    CHECK(!c.get(-1, 0));
    CHECK(!c.get(37, 0));
}

TEST(fill_rect_edge_masks) {
    for (Paint p : {kInk, kPaper, Paint::invert(), Paint::tone(5)})
        for (int x0 = 0; x0 < 16; ++x0)
            for (int w = 1; w <= 26; ++w) {
                Canvas c(48, 6), before(48, 6);
                // A background with both colours so paper and invert are visible.
                c.fillRect({0, 0, 48, 6}, Paint::tone(8));
                before.fillRect({0, 0, 48, 6}, Paint::tone(8));
                c.fillRect({x0, 1, w, 4}, p);
                Canvas tone(48, 6);
                tone.clear(p);
                bool ok = true;
                for (int y = 0; y < 6; ++y)
                    for (int x = 0; x < 48; ++x) {
                        bool inside = x >= x0 && x < x0 + w && y >= 1 && y < 5;
                        bool was = before.get(x, y);
                        bool want = !inside                          ? was
                                    : p.mode == Paint::Mode::Invert ? !was
                                    : p.mode == Paint::Mode::Tone   ? tone.get(x, y)
                                                                    : p.level != 0;
                        ok = ok && c.get(x, y) == want;
                    }
                CHECK(ok);
            }
}

TEST(hline_vline_pixel) {
    Canvas c(20, 20);
    c.hline(3, 4, 9);
    c.vline(5, 6, 7);
    c.pixel(19, 19);
    c.pixel(20, 19);
    c.pixel(-1, -1);
    CHECK_EQ(countInk(c), 17);
    CHECK_EQ(countInk(c, {3, 4, 9, 1}), 9);
    CHECK_EQ(countInk(c, {5, 6, 1, 7}), 7);
    CHECK(c.get(19, 19));
}

TEST(stroke_rect_stays_inside_and_inverts_once) {
    Canvas c(30, 20);
    c.strokeRect({2, 3, 20, 10}, kInk, 2);
    CHECK_EQ(countInk(c), 20 * 10 - 16 * 6);
    CHECK_EQ(countInk(c, {4, 5, 16, 6}), 0);
    c.strokeRect({2, 3, 20, 10}, Paint::invert(), 2);
    CHECK_EQ(countInk(c), 0);
    c.strokeRect({2, 3, 3, 10}, kInk, 2);  // too thin for a hole
    CHECK_EQ(countInk(c), 30);
}

TEST(clip_translate_save_restore) {
    Canvas c(40, 30);
    c.save();
    c.translate(10, 5);
    c.clip({0, 0, 8, 6});
    CHECK(c.origin() == (Point{10, 5}));
    CHECK(c.clipBounds() == (Rect{0, 0, 8, 6}));
    c.fillRect({-5, -5, 100, 100});
    CHECK_EQ(countInk(c), 48);
    CHECK_EQ(countInk(c, {10, 5, 8, 6}), 48);

    c.save();
    c.translate(4, 3);
    c.clip({-2, -1, 3, 2});  // device (12,7) 3x2, inside the outer clip
    CHECK(c.clipBounds() == (Rect{-2, -1, 3, 2}));
    c.fillRect({-10, -10, 50, 50}, kPaper);
    CHECK_EQ(countInk(c), 42);
    c.fillCircle(0, 0, 30, Paint::invert());
    CHECK_EQ(countInk(c), 48);
    c.restore();
    CHECK(c.origin() == (Point{10, 5}));
    c.restore();
    CHECK(c.origin() == (Point{0, 0}));
    CHECK(c.clipBounds() == (Rect{0, 0, 40, 30}));

    c.clip({35, 25, 50, 50});
    c.clear(kPaper);  // ignores the clip
    CHECK_EQ(countInk(c), 0);
    c.clear(kInk);
    CHECK_EQ(countInk(c), 40 * 30);
    c.restore();  // unbalanced restore is ignored
    c.resetState();
    CHECK(c.clipBounds() == (Rect{0, 0, 40, 30}));
}

TEST(save_deeper_than_the_stack_stays_balanced) {
    Canvas c(10, 10);
    for (int i = 0; i < 20; ++i) {
        c.save();
        c.translate(1, 0);
    }
    for (int i = 0; i < 20; ++i) c.restore();
    CHECK(c.origin() == (Point{0, 0}));
}

TEST(every_shape_respects_the_clip) {
    Canvas c(64, 64);
    Rect clip{20, 22, 13, 9};
    c.clip(clip);
    c.fillRoundRect({0, 0, 64, 64}, 12);
    c.strokeRoundRect({15, 15, 30, 30}, 8, Paint::invert(), 3);
    c.fillCircle(30, 30, 25, Paint::tone(7));
    c.strokeCircle(26, 26, 9, kInk, 2);
    c.fillSquircle({10, 10, 40, 40}, Paint::invert());
    c.strokeSquircle({18, 18, 20, 20}, kInk, 2);
    c.line(0, 0, 64, 64, kInk, 6);
    c.arc(26, 26, 8, 5, 0, 270, kInk);
    c.fillTriangle({0, 0}, {63, 10}, {30, 63}, Paint::invert());
    c.drawBitmap(kPattern, 18, 21);
    c.drawBitmapOpaque(kPattern, 28, 29, true);
    c.drawBitmapScaled(kPattern, {0, 0, 11, 3}, {0, 0, 64, 64});
    c.drawText("clipped text", 10, 24, debugFont(), Paint::invert());
    c.fillRect({0, 0, 64, 64}, Paint::invert());
    int inside = countInk(c, clip);
    CHECK_EQ(countInk(c), inside);
    c.resetState();
    c.fillRect(clip, kPaper);
    CHECK_EQ(countInk(c), 0);
}

TEST(filled_circle_is_exact_and_symmetric) {
    for (int d = 1; d <= 60; ++d) {
        Canvas c(70, 70);
        Rect box{4, 5, d, d};
        c.fillCircle(4 + d / 2.0f, 5 + d / 2.0f, d / 2.0f);
        CHECK_EQ(countInk(c), countInk(c, box));
        CHECK(symmetric(c, box));
        CHECK(diagonalSymmetric(c, box));
        // The widest row and tallest column span the whole diameter.
        CHECK_EQ(countInk(c, {box.x, box.y + d / 2, d, 1}), d);
        CHECK_EQ(countInk(c, {box.x + d / 2, box.y, 1, d}), d);
        if (d >= 8) {
            // Not a square, and close to the true area.
            CHECK(!c.get(box.x, box.y));
            float area = 3.14159265f * d * d / 4;
            CHECK(std::fabs(countInk(c) - area) < d);
        }
    }
}

TEST(stroked_circle_is_closed_and_even) {
    for (int d = 5; d <= 60; ++d)
        for (int t = 1; t <= 3; ++t) {
            if (d <= 2 * t + 2) continue;
            Canvas c(70, 70);
            Rect box{5, 4, d, d};
            float centre = d / 2.0f;
            c.strokeCircle(5 + centre, 4 + centre, centre, kInk, static_cast<float>(t));
            CHECK(symmetric(c, box));
            CHECK(diagonalSymmetric(c, box));
            CHECK(outlineConnected(c));
            CHECK(everyRowAndColumnInked(c, box));
            CHECK(!leaks(c, {5 + d / 2, 4 + d / 2}));
            CHECK_EQ(countInk(c, {box.x, box.y + d / 2, d, 1}), 2 * t);
            // The stroke is the disc minus the disc `t` smaller.
            Canvas ref(70, 70);
            ref.fillCircle(5 + centre, 4 + centre, centre);
            ref.fillCircle(5 + centre, 4 + centre, centre - static_cast<float>(t), kPaper);
            CHECK(same(c, ref));
        }
}

TEST(round_rect_fill_is_symmetric) {
    for (int radius = 0; radius <= 30; ++radius)
        for (Size s : {Size{61, 40}, Size{60, 41}, Size{2 * radius + 1, 2 * radius + 1}, Size{90, 2 * radius}}) {
            if (s.w == 0 || s.h == 0) continue;
            Canvas c(100, 70);
            Rect r{3, 2, s.w, s.h};
            c.fillRoundRect(r, radius);
            CHECK_EQ(countInk(c), countInk(c, r));
            CHECK(symmetric(c, r));
            CHECK_EQ(countInk(c, {r.x, r.midY(), r.w, 1}), r.w);
            CHECK_EQ(countInk(c, {r.midX(), r.y, 1, r.h}), r.h);
            if (radius >= 2 && s.h >= 2 * radius) CHECK(!c.get(r.x, r.y));
            if (radius == 0) CHECK_EQ(countInk(c), r.w * r.h);
        }
}

TEST(round_rect_corner_matches_circle) {
    for (int radius = 1; radius <= 30; ++radius) {
        Canvas rr(64, 64), circle(64, 64);
        rr.fillRoundRect({0, 0, 2 * radius, 2 * radius}, radius);
        circle.fillCircle(static_cast<float>(radius), static_cast<float>(radius), static_cast<float>(radius));
        CHECK(same(rr, circle));
        CHECK(diagonalSymmetric(rr, {0, 0, 2 * radius, 2 * radius}));
    }
}

TEST(round_rect_radius_is_clamped_to_a_capsule) {
    Canvas a(120, 12), b(120, 12);
    a.fillRoundRect({6, 4, 108, 4}, 99);
    b.fillRoundRect({6, 4, 108, 4}, 2);
    CHECK(same(a, b));
    CHECK_EQ(countInk(a, {6, 4, 108, 1}), 106);
    CHECK_EQ(countInk(a, {6, 5, 108, 1}), 108);
}

TEST(round_rect_stroke_is_continuous) {
    for (int radius = 2; radius <= 30; ++radius)
        for (int t = 1; t <= 3; ++t)
            for (Size s : {Size{70, 62}, Size{2 * radius, 2 * radius}, Size{2 * radius + 9, 2 * radius + 4}}) {
                if (s.w <= 2 * t + 2 || s.h <= 2 * t + 2) continue;
                Canvas c(80, 70);
                Rect r{4, 3, s.w, s.h};
                c.strokeRoundRect(r, radius, kInk, t);
                CHECK(symmetric(c, r));
                CHECK(outlineConnected(c));
                CHECK(everyRowAndColumnInked(c, r));
                CHECK(!leaks(c, {r.midX(), r.midY()}));
                // Straight sides are exactly `t` thick.
                CHECK_EQ(countInk(c, {r.x, r.midY(), r.w, 1}), 2 * t);
                CHECK_EQ(countInk(c, {r.midX(), r.y, 1, r.h}), 2 * t);
                // Concentric: what the stroke leaves is the fill inset by t with radius - t.
                Canvas ref(80, 70);
                ref.fillRoundRect(r, radius);
                ref.fillRoundRect(r.inset(t), std::max(0, radius - t), kPaper);
                CHECK(same(c, ref));
                // Inverting the stroke over itself clears it: no pixel is hit twice.
                c.strokeRoundRect(r, radius, Paint::invert(), t);
                CHECK_EQ(countInk(c), 0);
            }
}

TEST(squircle_is_symmetric_between_circle_and_square) {
    for (int size : {20, 30, 54, 55, 80}) {
        Canvas c(90, 90), circle(90, 90);
        Rect r{5, 5, size, size};
        c.fillSquircle(r);
        circle.fillCircle(5 + size / 2.0f, 5 + size / 2.0f, size / 2.0f);
        CHECK_EQ(countInk(c), countInk(c, r));
        CHECK(symmetric(c, r));
        CHECK(diagonalSymmetric(c, r));
        CHECK(!c.get(r.x, r.y));
        CHECK(countInk(c) > countInk(circle));
        CHECK(countInk(c) < size * size);
        CHECK_EQ(countInk(c, {r.x, r.midY(), size, 1}), size);

        Canvas s(90, 90);
        for (int t = 1; t <= 3; ++t) {
            s.clear();
            s.strokeSquircle(r, kInk, t);
            CHECK(symmetric(s, r));
            CHECK(diagonalSymmetric(s, r));
            CHECK(outlineConnected(s));
            CHECK(everyRowAndColumnInked(s, r));
            CHECK(!leaks(s, {r.midX(), r.midY()}));
            CHECK_EQ(countInk(s, {r.x, r.midY(), size, 1}), 2 * t);
        }
    }
}

TEST(tone_density_and_anchor) {
    for (int level = 0; level <= 16; ++level) {
        Canvas c(32, 32);
        c.fillRect({3, 5, 16, 16}, Paint::tone(level));
        CHECK_EQ(countInk(c), level * 16);
        // Every 4x4 cell carries the same share.
        CHECK_EQ(countInk(c, {8, 8, 4, 4}), level);
    }
    Canvas c(32, 32);
    c.clear(Paint::tone(8));
    bool checker = true;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) checker = checker && c.get(x, y) == (((x + y) & 1) == 0);
    CHECK(checker);

    // Drawing through a moved origin lands on the same device pattern.
    Canvas moved(32, 32);
    moved.translate(3, 1);
    moved.fillRect({-3, -1, 32, 32}, Paint::tone(8));
    CHECK(same(c, moved));

    // Tones are opaque: they write paper as well as ink.
    c.clear(kInk);
    c.fillRect({0, 0, 32, 32}, Paint::tone(0));
    CHECK_EQ(countInk(c), 0);
    c.fillCircle(16, 16, 10, Paint::tone(16));
    Canvas disc(32, 32);
    disc.fillCircle(16, 16, 10);
    CHECK(same(c, disc));
}

TEST(invert_round_trips) {
    Canvas c(50, 40), orig(50, 40);
    for (Canvas* k : {&c, &orig}) {
        k->fillRect({0, 0, 50, 40}, Paint::tone(5));
        k->fillCircle(20, 20, 12);
    }
    c.fillRoundRect({7, 9, 30, 21}, 6, Paint::invert());
    CHECK(!same(c, orig));
    CHECK_EQ(countInk(c, {12, 12, 8, 8}) + countInk(orig, {12, 12, 8, 8}), 64);
    c.fillRoundRect({7, 9, 30, 21}, 6, Paint::invert());
    CHECK(same(c, orig));
}

TEST(line_butt_caps_make_exact_bars) {
    Canvas c(40, 30);
    c.line(5, 10, 25, 10, kInk, 4, false);
    CHECK_EQ(countInk(c), 80);
    CHECK_EQ(countInk(c, {5, 8, 20, 4}), 80);
    c.clear();
    c.line(12.5f, 3, 12.5f, 20, kInk, 1, false);
    CHECK_EQ(countInk(c), 17);
    CHECK_EQ(countInk(c, {12, 3, 1, 17}), 17);
    c.clear();
    c.line(5, 5, 5, 5, kInk, 6, false);  // zero length, nothing to cap
    CHECK_EQ(countInk(c), 0);
}

TEST(line_round_caps_and_symmetry) {
    Canvas c(40, 40), disc(40, 40);
    c.line(20, 20, 20, 20, kInk, 9);
    disc.fillCircle(20, 20, 4.5f);
    CHECK(same(c, disc));

    c.clear();
    c.line(8, 20, 32, 20, kInk, 6);
    CHECK(symmetric(c, {5, 17, 30, 6}));
    CHECK_EQ(countInk(c), countInk(c, {5, 17, 30, 6}));
    CHECK_EQ(countInk(c, {5, 19, 30, 1}), 30);
    CHECK(!c.get(5, 17));

    // A hand and its mirror image are mirror images, at every minute mark.
    for (int minute = 0; minute < 60; ++minute) {
        float a = static_cast<float>(minute) * 0.10471976f;
        float dx = std::sin(a) * 16, dy = -std::cos(a) * 16;
        for (float t : {1.0f, 2.0f, 3.0f, 5.0f}) {
            Canvas right(40, 40), left(40, 40);
            right.line(20, 20, 20 + dx, 20 + dy, kInk, t);
            left.line(20, 20, 20 - dx, 20 + dy, kInk, t);
            bool mirrored = true;
            for (int y = 0; y < 40; ++y)
                for (int x = 0; x < 40; ++x) mirrored = mirrored && right.get(x, y) == left.get(39 - x, y);
            CHECK(mirrored);
            CHECK(countInk(right) >= 14);
            CHECK_EQ(inkComponents(right), 1);
        }
    }
}

TEST(arc_full_sweep_is_a_ring) {
    Canvas c(80, 80), ring(80, 80);
    c.arc(40, 40, 30, 8, 77, 360);
    ring.fillCircle(40, 40, 34);
    ring.fillCircle(40, 40, 26, kPaper);
    CHECK(same(c, ring));
    CHECK(symmetric(c, {6, 6, 68, 68}));
}

TEST(arc_partial_sweeps) {
    Canvas ring(80, 80);
    ring.arc(40, 40, 30, 8, 0, 360);
    int full = countInk(ring);
    for (float t : {3.0f, 6.0f, 12.0f}) {
        Canvas whole(80, 80);
        whole.arc(40, 40, 30, t, 0, 360);
        int total = countInk(whole);
        for (int sweep : {30, 90, 135, 180, 225, 270, 330}) {
            Canvas butt(80, 80), round(80, 80);
            butt.arc(40, 40, 30, t, 20, static_cast<float>(sweep), kInk, false);
            round.arc(40, 40, 30, t, 20, static_cast<float>(sweep), kInk, true);
            int expected = total * sweep / 360;
            CHECK(std::abs(countInk(butt) - expected) <= static_cast<int>(t) + 2);
            // Each round cap adds about half a disc of the stroke's width.
            float caps = 3.14159265f * t * t / 4;
            CHECK(std::fabs(static_cast<float>(countInk(round) - countInk(butt)) - caps) <= t + 3);
            // Arcs only ever cover ring pixels.
            bool inside = true;
            for (int y = 0; y < 80; ++y)
                for (int x = 0; x < 80; ++x) inside = inside && (!round.get(x, y) || whole.get(x, y));
            CHECK(inside);
        }
    }
    CHECK(full > 0);

    // Quarter from 12 to 3 o'clock stays in the upper right; negative sweep mirrors it.
    Canvas q(80, 80), neg(80, 80);
    q.arc(40, 40, 30, 6, 0, 90, kInk, false);
    CHECK_EQ(countInk(q), countInk(q, {40, 0, 40, 40}));
    neg.arc(40, 40, 30, 6, 0, -90, kInk, false);
    CHECK_EQ(countInk(neg), countInk(neg, {0, 0, 40, 40}));
    bool mirrored = true;
    for (int y = 0; y < 80; ++y)
        for (int x = 0; x < 80; ++x) mirrored = mirrored && q.get(x, y) == neg.get(79 - x, y);
    CHECK(mirrored);

    // Two halves tile the ring without overlap beyond the shared boundary rows.
    Canvas halves(80, 80);
    halves.arc(40, 40, 30, 8, 0, 180, kInk, false);
    halves.arc(40, 40, 30, 8, 180, 180, kInk, false);
    CHECK(same(halves, ring));
}

TEST(polygon_includes_its_outline) {
    Canvas c(30, 20), ref(30, 20);
    Point quad[] = {{3, 2}, {17, 2}, {17, 11}, {3, 11}};
    c.fillPolygon(quad, 4);
    ref.fillRect({3, 2, 15, 10});
    CHECK(same(c, ref));

    c.clear();
    c.fillTriangle({2, 2}, {12, 2}, {7, 7});
    CHECK(c.get(2, 2) && c.get(12, 2) && c.get(7, 7));
    CHECK_EQ(countInk(c, {0, 2, 30, 1}), 11);
    CHECK_EQ(countInk(c, {0, 7, 30, 1}), 1);
    CHECK_EQ(countInk(c), 11 + 9 + 7 + 5 + 3 + 1);
    CHECK(symmetric(c, {2, 2, 11, 1}));

    // Inverting twice restores: no pixel is painted twice within one fill.
    c.fillTriangle({2, 2}, {12, 2}, {7, 7}, Paint::invert());
    CHECK_EQ(countInk(c), 0);

    // Even-odd: a self-intersecting bow tie leaves its crossing point single.
    Point bow[] = {{2, 2}, {12, 12}, {12, 2}, {2, 12}};
    c.fillPolygon(bow, 4);
    CHECK(c.get(7, 7));
    CHECK(!c.get(7, 3));
    CHECK(c.get(3, 7) && c.get(11, 7));
}

TEST(masked_bitmap_at_unaligned_x) {
    for (int x0 = -4; x0 <= 20; ++x0)
        for (Paint p : {kInk, kPaper, Paint::invert()}) {
            Canvas c(32, 8), before(32, 8);
            c.clear(Paint::tone(8));
            before.clear(Paint::tone(8));
            c.drawBitmap(kPattern, x0, 2, p);
            bool ok = true;
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 32; ++x) {
                    bool was = before.get(x, y);
                    bool want = !patternAt(x - x0, y - 2)           ? was
                                : p.mode == Paint::Mode::Invert ? !was
                                                                : p.level != 0;
                    ok = ok && c.get(x, y) == want;
                }
            CHECK(ok);
        }
}

TEST(opaque_bitmap_at_unaligned_x) {
    for (int x0 = -4; x0 <= 24; ++x0)
        for (int y0 : {-1, 2, 6})
            for (bool inverted : {false, true}) {
                Canvas c(32, 8);
                c.clear(Paint::tone(8));
                c.drawBitmapOpaque(kPattern, x0, y0, inverted);
                bool ok = true;
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 32; ++x) {
                        bool inside = x >= x0 && x < x0 + 11 && y >= y0 && y < y0 + 3;
                        bool want = inside ? patternAt(x - x0, y - y0) != inverted : ((x + y) & 1) == 0;
                        ok = ok && c.get(x, y) == want;
                    }
                CHECK(ok);
            }
}

TEST(canvas_blit_copies_a_region) {
    Canvas src(40, 20), dst(40, 20);
    src.fillCircle(13, 9, 8);
    src.drawText("blit", 14, 6, debugFont(), Paint::invert());
    dst.clear(kInk);
    dst.blit(src, {5, 1, 17, 16}, {11, 3});
    bool ok = true;
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 40; ++x) {
            bool inside = x >= 11 && x < 28 && y >= 3 && y < 19;
            ok = ok && dst.get(x, y) == (inside ? src.get(x - 6, y - 2) : true);
        }
    CHECK(ok);

    // A source rect hanging off the source copies only what exists.
    dst.clear();
    dst.blit(src, {-10, -10, 100, 100}, {0, 0});
    CHECK(dst.get(23, 19) && src.get(13, 9));
    CHECK_EQ(countInk(dst), countInk(src, {0, 0, 30, 10}));
    CHECK_EQ(countInk(dst, {0, 0, 10, 20}), 0);
}

TEST(scaled_blit) {
    Canvas src(40, 30);
    src.fillRect({0, 0, 20, 30});
    src.fillRect({20, 0, 20, 30}, Paint::tone(8));
    src.fillRect({4, 4, 8, 8}, kPaper);

    Canvas same1(40, 30);
    same1.blitScaled(src, {0, 0, 40, 30}, {0, 0, 40, 30});
    CHECK(same(src, same1));

    // Enlarging is nearest neighbour: each source pixel becomes a 2x2 block.
    Canvas big(80, 60);
    big.blitScaled(src, {0, 0, 40, 30}, {0, 0, 80, 60});
    bool ok = true;
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 80; ++x) ok = ok && big.get(x, y) == src.get(x / 2, y / 2);
    CHECK(ok);

    // Shrinking averages: solid stays solid, the hole stays a hole, and a
    // checkerboard (exactly half ink) resolves to ink by the >= 50 % rule.
    Canvas small(20, 15);
    small.blitScaled(src, {0, 0, 40, 30}, {0, 0, 20, 15});
    CHECK_EQ(countInk(small, {2, 2, 4, 4}), 0);
    CHECK_EQ(countInk(small, {0, 0, 10, 15}), 150 - 16);
    CHECK_EQ(countInk(small, {10, 0, 10, 15}), 150);

    // A sparse tone falls below the threshold; a dense one rises above it.
    src.clear(Paint::tone(6));
    small.blitScaled(src, {0, 0, 40, 28}, {0, 0, 10, 7});
    CHECK_EQ(countInk(small, {0, 0, 10, 7}), 0);
    src.clear(Paint::tone(10));
    small.blitScaled(src, {0, 0, 40, 28}, {0, 0, 10, 7});
    CHECK_EQ(countInk(small, {0, 0, 10, 7}), 70);

    // Clipped, offset destination writes only inside the clip and inverts on request.
    Canvas out(30, 30);
    out.translate(5, 5);
    out.clip({2, 2, 6, 6});
    src.clear(kInk);
    out.drawBitmapScaled(src.asBitmap(), {0, 0, 40, 30}, {0, 0, 20, 15});
    CHECK_EQ(countInk(out), 36);
    out.drawBitmapScaled(src.asBitmap(), {0, 0, 40, 30}, {0, 0, 20, 15}, true);
    CHECK_EQ(countInk(out), 0);
}

TEST(font_lookup_and_width) {
    const Font& f = debugFont();
    const FontFace* face = nullptr;
    CHECK(f.glyph('A', &face) != nullptr);
    CHECK(face == f.faces[0]);
    CHECK(f.glyph(' ') != nullptr && f.glyph('~') != nullptr);
    CHECK(f.glyph(0x1F) == nullptr && f.glyph(0x7F) == nullptr && f.glyph(0x4F60) == nullptr);
    CHECK_EQ(f.width("Hello"), 30);
    CHECK_EQ(f.width(""), 0);
    CHECK_EQ(f.width("a\nb"), 12);
    // Missing glyphs and invalid bytes advance by the digit width.
    CHECK_EQ(f.width("\xE4\xBD\xA0\xE5\xA5\xBD"), 12);
    CHECK_EQ(f.width("\xFF"), 6);
}

TEST(draw_text_advance_matches_width) {
    const Font& f = debugFont();
    for (std::string_view s : {"", "A", "Hello, world!", "mixed \xE4\xBD\xA0\xE5\xA5\xBD ok", "bad\xFF\xC0 bytes"}) {
        Canvas c(200, 20);
        CHECK_EQ(c.drawText(s, 3, 4, f), f.width(s));
        // Nothing lands left of the pen or outside the line box.
        CHECK_EQ(countInk(c), countInk(c, {3, 4, f.width(s), f.lineHeight}));
    }
    Canvas c(40, 20);
    c.drawText("A", 10, 5, f);
    // The 5x7 'A' sits one row below the top of the line box.
    CHECK_EQ(countInk(c), countInk(c, {10, 6, 5, 7}));
    CHECK_EQ(countInk(c), 18);
    CHECK(c.get(11, 6) && !c.get(10, 6) && c.get(10, 12));

    // A missing glyph is a hollow box.
    c.clear();
    c.drawText("\xE4\xBD\xA0", 10, 5, f);
    CHECK(countInk(c) > 0);
    CHECK_EQ(countInk(c), countInk(c, {11, 5, 4, 8}));
    CHECK(!c.get(12, 9));

    // Paper text on ink, and off-canvas positions.
    c.clear(kInk);
    c.drawText("A", 10, 5, f, kPaper);
    CHECK_EQ(countInk(c), 40 * 20 - 18);
    CHECK_EQ(c.drawText("off", -100, -100, f), 18);
    CHECK_EQ(c.drawText("off", 39, 19, f), 18);
}

TEST(subset_styles_borrow_missing_characters_from_a_full_face) {
    using namespace gfx;
    // A GB 2312 ideograph the caption subset does not carry (it is in no UI string).
    uint32_t rare = 0;
    const FontFace& full = face::notoSansScRegular14;
    for (int r = 0; r < full.rangeCount && rare == 0; ++r) {
        for (uint32_t c = full.ranges[r].first; c < full.ranges[r].first + full.ranges[r].count; ++c) {
            if (c >= 0x4E00 && Font{{&face::notoSansScRegular12}, 15, 12}.glyph(c) == nullptr) {
                rare = c;
                break;
            }
        }
    }
    CHECK(rare != 0);
    char utf8[5] = {};
    core::utf8::encode(rare, utf8);
    std::string text = utf8;

    for (const Font* style : {&type::caption, &type::largeTitle}) {
        const Font& borrowed = style == &type::caption ? type::footnote : type::title;
        const FontFace* from = nullptr;
        CHECK(style->glyph(rare, &from) != nullptr);
        CHECK(from == borrowed.faces[1]);
        CHECK_EQ(style->width(text), borrowed.width(text));
        // Drawn on the style's own baseline: the same pixels as the full style with
        // its line box moved so the baselines agree.
        Canvas a(60, 60), b(60, 60);
        a.drawText(text, 10, 20, *style);
        b.drawText(text, 10, 20 + style->ascent - borrowed.ascent, borrowed);
        CHECK(countInk(a) > 0);
        bool same = true;
        for (int y = 0; y < 60; ++y) {
            for (int x = 0; x < 60; ++x) same = same && a.get(x, y) == b.get(x, y);
        }
        CHECK(same);
    }
    // Characters the subset does carry still come from it.
    const FontFace* from = nullptr;
    CHECK(type::caption.glyph(0x5929, &from) != nullptr);  // 天
    CHECK(from == &face::notoSansScRegular12);
}

TEST(characters_outside_gb2312_draw_a_square_of_their_own_width) {
    using namespace gfx;
    const char* traditional = "\xE8\x87\xBA";  // 臺: in no face
    for (const Font* style : {&type::caption, &type::body, &type::title, &type::largeTitle}) {
        CHECK(style->glyph(0x81FA) == nullptr);
        int em = style->width("\xE4\xB8\xAD");  // 中
        CHECK_EQ(style->width(traditional), em);
        Canvas c(60, 60);
        CHECK_EQ(c.drawText(traditional, 10, 10, *style), em);
        int side = em * 5 / 8;
        CHECK_EQ(countInk(c), 4 * (side - 1));
        // Inside the character's cell, above the baseline.
        CHECK_EQ(countInk(c), countInk(c, {10, 10, em, style->ascent}));
    }
}

TEST(text_respects_clip) {
    const Font& f = debugFont();
    Canvas full(80, 20), clipped(80, 20);
    full.drawText("Clipping", 5, 5, f);
    clipped.clip({12, 7, 20, 4});
    clipped.drawText("Clipping", 5, 5, f);
    bool ok = true;
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 80; ++x) {
            bool inside = x >= 12 && x < 32 && y >= 7 && y < 11;
            ok = ok && clipped.get(x, y) == (inside && full.get(x, y));
        }
    CHECK(ok);
    CHECK(countInk(clipped) > 0);
}

TEST(text_box_wraps_at_spaces) {
    const Font& f = debugFont();
    Canvas c(100, 60), ref(100, 60);
    // 40 px holds six cells: "hello" / "world" / "foo".
    int used = c.drawTextBox({10, 5, 40, 50}, "hello world foo", f, Align::Left, kInk, 0, false);
    CHECK_EQ(used, 30);
    ref.drawText("hello", 10, 5, f);
    ref.drawText("world", 10, 15, f);
    ref.drawText("foo", 10, 25, f);
    CHECK(same(c, ref));
    CHECK_EQ(Canvas::measureTextBox(40, "hello world foo", f), 30);
    CHECK_EQ(Canvas::measureTextBox(40, "hello world foo", f, 2), 20);
    CHECK_EQ(Canvas::measureTextBox(400, "hello world foo", f), 10);
    CHECK_EQ(Canvas::measureTextBox(40, "", f), 0);
    CHECK_EQ(Canvas::measureTextBox(40, "a\n\nb", f), 30);

    // A word longer than the line is split rather than overflowing.
    c.clear();
    ref.clear();
    CHECK_EQ(c.drawTextBox({0, 0, 30, 60}, "abcdefgh", f, Align::Left, kInk, 0, false), 20);
    ref.drawText("abcde", 0, 0, f);
    ref.drawText("fgh", 0, 10, f);
    CHECK(same(c, ref));
}

TEST(text_box_alignment_and_centering) {
    const Font& f = debugFont();
    Canvas c(100, 60), ref(100, 60);
    c.drawTextBox({10, 10, 60, 30}, "abc", f, Align::Center);
    ref.drawText("abc", 10 + (60 - 18) / 2, 10 + 10, f);
    CHECK(same(c, ref));

    c.clear();
    ref.clear();
    c.drawTextBox({10, 10, 60, 30}, "abc", f, Align::Right, kInk, 1, false);
    ref.drawText("abc", 70 - 18, 10, f);
    CHECK(same(c, ref));

    c.clear();
    ref.clear();
    c.drawTextBox({10, 10, 60, 40}, "ab\ncdef", f, Align::Center, kInk, 0);
    ref.drawText("ab", 10 + 24, 20, f);
    ref.drawText("cdef", 10 + 18, 30, f);
    CHECK(same(c, ref));
}

TEST(text_box_ellipsis_when_cut) {
    const Font& f = debugFont();
    Canvas c(100, 60), ref(100, 60);
    // Ten cells: seven characters and the three-dot fallback ellipsis.
    CHECK_EQ(c.drawTextBox({10, 5, 60, 10}, "hello world foo", f), 10);
    ref.drawText("hello w...", 10, 5, f);
    CHECK(same(c, ref));

    // No ellipsis when everything fits, even with trailing whitespace.
    c.clear();
    ref.clear();
    c.drawTextBox({10, 5, 60, 10}, "hello \n", f);
    ref.drawText("hello", 10, 5, f);
    CHECK(same(c, ref));

    // Cut at the line limit: the last line is refilled character by character
    // up to the ellipsis, as a truncated label is.
    c.clear();
    ref.clear();
    CHECK_EQ(c.drawTextBox({0, 0, 60, 60}, "one two three four five", f, Align::Left, kInk, 2, false), 20);
    ref.drawText("one two", 0, 0, f);
    ref.drawText("three f...", 0, 10, f);
    CHECK(same(c, ref));

    // maxLines 0 means as many as fit the box height.
    c.clear();
    CHECK_EQ(c.drawTextBox({0, 0, 60, 25}, "one two three four five", f, Align::Left, kInk, 0, false), 20);
    CHECK(same(c, ref));

    // A hard break with more text after it also shows the cut.
    c.clear();
    ref.clear();
    c.drawTextBox({0, 0, 60, 10}, "ab\ncd", f, Align::Left, kInk, 1, false);
    ref.drawText("ab...", 0, 0, f);
    CHECK(same(c, ref));

    // The space before the ellipsis is dropped.
    c.clear();
    ref.clear();
    c.drawTextBox({0, 0, 54, 10}, "hello world", f, Align::Left, kInk, 1, false);
    ref.drawText("hello...", 0, 0, f);
    CHECK(same(c, ref));
}

TEST(text_box_cjk_breaks) {
    const Font& f = debugFont();  // CJK draws as 6 px boxes, which is enough for layout
    const char* han6 = "\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C\xE4\xBD\xA0\xE5\xA5\xBD";  // 你好世界你好
    CHECK_EQ(Canvas::measureTextBox(20, han6, f), 20);
    CHECK_EQ(Canvas::measureTextBox(36, han6, f), 10);
    CHECK_EQ(Canvas::measureTextBox(35, han6, f), 20);

    // 你好世，界 in three cells: breaking after 世 would start a line with the
    // comma, so the break moves one character earlier.
    const char* comma = "\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xEF\xBC\x8C\xE7\x95\x8C";
    Canvas c(60, 40);
    CHECK_EQ(c.drawTextBox({0, 0, 18, 40}, comma, f, Align::Left, kInk, 0, false), 20);
    CHECK(countInk(c, {0, 0, 12, 10}) > 0);
    CHECK_EQ(countInk(c, {12, 0, 6, 10}), 0);
    CHECK(countInk(c, {12, 10, 6, 10}) > 0);

    // Opening punctuation stays with what follows: 你好（世界
    const char* paren = "\xE4\xBD\xA0\xE5\xA5\xBD\xEF\xBC\x88\xE4\xB8\x96\xE7\x95\x8C";
    c.clear();
    c.drawTextBox({0, 0, 18, 40}, paren, f, Align::Left, kInk, 0, false);
    CHECK_EQ(countInk(c, {12, 0, 6, 10}), 0);

    // Latin words next to CJK break at the script boundary.
    CHECK_EQ(Canvas::measureTextBox(30, "abc\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96", f), 20);
}

TEST(png_round_trip) {
    Canvas c(37, 11);
    c.fillCircle(12, 5, 5);
    c.drawText("png", 18, 1, debugFont());
    std::vector<uint8_t> png = encodePng(c.asBitmap());

    auto u32 = [&](size_t at) {
        return static_cast<uint32_t>(png[at]) << 24 | static_cast<uint32_t>(png[at + 1]) << 16 |
               static_cast<uint32_t>(png[at + 2]) << 8 | png[at + 3];
    };
    static const uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    CHECK(png.size() > 8 && std::memcmp(png.data(), kSignature, 8) == 0);

    // Walk the chunks, checking each CRC, and collect the IDAT payload.
    std::vector<uint8_t> zlib;
    std::string order;
    for (size_t at = 8; at + 12 <= png.size();) {
        size_t length = u32(at);
        if (at + 12 + length > png.size()) break;
        CHECK_EQ(core::crc32(png.data() + at + 4, length + 4), u32(at + 8 + length));
        std::string type(reinterpret_cast<const char*>(png.data() + at + 4), 4);
        order += type;
        if (type == "IHDR") {
            CHECK_EQ(length, 13u);
            CHECK_EQ(u32(at + 8), 37u);
            CHECK_EQ(u32(at + 12), 11u);
            CHECK_EQ(png[at + 16], 1);  // bit depth
            CHECK_EQ(png[at + 17], 0);  // greyscale
        }
        if (type == "IDAT") zlib.assign(png.begin() + static_cast<long>(at + 8), png.begin() + static_cast<long>(at + 8 + length));
        at += 12 + length;
    }
    CHECK(order == "IHDRIDATIEND");

    // Inflate the stored blocks.
    CHECK(zlib.size() > 6);
    CHECK_EQ((zlib[0] * 256 + zlib[1]) % 31, 0);
    CHECK_EQ(zlib[0] & 15, 8);
    std::vector<uint8_t> raw;
    size_t at = 2;
    for (bool final = false; !final && at + 5 <= zlib.size();) {
        final = zlib[at] & 1;
        CHECK_EQ(zlib[at] >> 1, 0);  // stored
        size_t len = zlib[at + 1] | zlib[at + 2] << 8, nlen = zlib[at + 3] | zlib[at + 4] << 8;
        CHECK_EQ(len ^ nlen, 0xFFFFu);
        raw.insert(raw.end(), zlib.begin() + static_cast<long>(at + 5), zlib.begin() + static_cast<long>(at + 5 + len));
        at += 5 + len;
    }
    CHECK_EQ(at + 4, zlib.size());
    uint32_t a = 1, b = 0;
    for (uint8_t byte : raw) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    CHECK_EQ(static_cast<uint32_t>(zlib[at]) << 24 | static_cast<uint32_t>(zlib[at + 1]) << 16 |
                 static_cast<uint32_t>(zlib[at + 2]) << 8 | zlib[at + 3],
             b << 16 | a);

    // Rows: filter byte 0, then pixels with white = 1.
    CHECK_EQ(raw.size(), static_cast<size_t>((c.stride() + 1) * c.height()));
    bool ok = raw.size() == static_cast<size_t>((c.stride() + 1) * c.height());
    for (int y = 0; ok && y < c.height(); ++y) {
        const uint8_t* row = raw.data() + y * (c.stride() + 1);
        ok = row[0] == 0;
        for (int x = 0; ok && x < c.width(); ++x) ok = ((row[1 + (x >> 3)] >> (7 - (x & 7))) & 1) == !c.get(x, y);
        // Padding bits are zero so the file is deterministic.
        ok = ok && (row[c.stride()] & 0x07) == 0;
    }
    CHECK(ok);
}

TEST(png_large_image_uses_several_blocks_and_writes_a_file) {
    Canvas c(1024, 600);  // 77400 raw bytes: more than one stored block
    c.clear(Paint::tone(8));
    std::vector<uint8_t> png = encodePng(c.asBitmap());
    size_t raw = static_cast<size_t>((c.stride() + 1) * c.height());
    CHECK_EQ(png.size(), 8 + 25 + 12 + (2 + 2 * 5 + raw + 4) + 12);

    const char* path = "png_test_output.png";
    CHECK(writePng(path, c.asBitmap()));
    std::FILE* f = std::fopen(path, "rb");
    CHECK(f != nullptr);
    if (f) {
        std::vector<uint8_t> back(png.size() + 1);
        CHECK_EQ(std::fread(back.data(), 1, back.size(), f), png.size());
        back.resize(png.size());
        CHECK(back == png);
        std::fclose(f);
    }
    std::remove(path);
    CHECK(!writePng("/nonexistent-directory/x.png", c.asBitmap()));
}

// The scaled blit counts whole bytes at a time; this counts pixel by pixel, as the
// rule is written: a destination pixel covers the source pixels from its own edge to
// the next one's (at least one), and is ink when at least half of them are.
TEST(scaled_blit_matches_a_pixel_by_pixel_count) {
    uint32_t seed = 1;
    auto random = [&](int limit) {
        seed = seed * 1664525 + 1013904223;
        return static_cast<int>((seed >> 8) % static_cast<uint32_t>(limit));
    };
    int wrong = 0;
    for (int round = 0; round < 400 && wrong == 0; ++round) {
        Canvas src(1 + random(130), 1 + random(90));
        const int density = random(5);
        for (int y = 0; y < src.height(); ++y) {
            for (int x = 0; x < src.width(); ++x) {
                if (random(4) < density) src.fillRect({x, y, 1, 1});
            }
        }
        const Rect from{random(src.width()), random(src.height()), 0, 0};
        const Rect part{from.x, from.y, 1 + random(src.width() - from.x), 1 + random(src.height() - from.y)};
        const Rect to{random(40) - 20, random(40) - 20, 1 + random(140), 1 + random(100)};
        const bool invert = random(2) != 0;
        Canvas out(100, 70);
        out.drawBitmapScaled(src.asBitmap(), part, to, invert);
        for (int y = std::max(0, to.y); y < std::min(70, to.bottom()); ++y) {
            for (int x = std::max(0, to.x); x < std::min(100, to.right()); ++x) {
                auto span = [](int at, int size, int length) {
                    const int first = at * length / size;
                    return std::pair(first, std::max(first + 1, (at + 1) * length / size));
                };
                const auto [x0, x1] = span(x - to.x, to.w, part.w);
                const auto [y0, y1] = span(y - to.y, to.h, part.h);
                int ink = 0;
                for (int sy = y0; sy < y1; ++sy) {
                    for (int sx = x0; sx < x1; ++sx) ink += src.get(part.x + sx, part.y + sy);
                }
                wrong += out.get(x, y) != ((2 * ink >= (x1 - x0) * (y1 - y0)) != invert);
            }
        }
    }
    CHECK_EQ(wrong, 0);
}

TEST(added_ink_and_paper_leave_the_rest) {
    Canvas tone(70, 16), c(70, 16);
    tone.clear(Paint::tone(5));
    for (int x = 0; x < 70; x += 3) c.fillRect({x, 0, 1, 16});
    Canvas before(70, 16);
    auto keep = [&] { before.blit(c, {0, 0, 70, 16}, {0, 0}); };
    keep();
    const Rect area{3, 2, 61, 11};
    c.fillRect(area, Paint::addInk(5));
    bool ink = true, paper = true;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 70; ++x) {
            const bool in = x >= area.x && x < area.right() && y >= area.y && y < area.bottom();
            ink = ink && c.get(x, y) == (before.get(x, y) || (in && tone.get(x, y)));
        }
    }
    CHECK(ink);
    keep();
    c.fillRect(area, Paint::addPaper(5));
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 70; ++x) {
            const bool in = x >= area.x && x < area.right() && y >= area.y && y < area.bottom();
            paper = paper && c.get(x, y) == (before.get(x, y) && !(in && tone.get(x, y)));
        }
    }
    CHECK(paper);
}
