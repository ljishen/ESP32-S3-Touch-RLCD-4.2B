// Renders every primitive at several sizes to specimen_*.png in the working
// directory, for judging curves by eye, and times a representative screen redraw.
#include <chrono>
#include <cmath>
#include <cstdio>

#include "gfx/canvas.h"
#include "gfx/debug_font.h"
#include "gfx/png.h"
#include "gfx/typography.h"

using namespace gfx;

namespace {

constexpr int kWidth = 400, kHeight = 300;

void label(Canvas& c, int x, int y, const char* text) { c.drawText(text, x, y, debugFont()); }

void save(const Canvas& c, const char* name) {
    if (!writePng(name, c.asBitmap())) std::printf("cannot write %s\n", name);
}

void roundRectPage(Canvas& c) {
    label(c, 6, 3, "strokeRoundRect r=2..30, 1 px");
    int x = 6, y = 16;
    for (int r = 2; r <= 30; r += (r < 12 ? 1 : r < 20 ? 2 : 5)) {
        int size = 2 * r + 6;
        if (x + size > kWidth - 4) {
            x = 6;
            y += r < 20 ? 38 : 50;
        }
        c.strokeRoundRect({x, y, size, size}, r);
        x += size + 5;
    }
    label(c, 6, 172, "fill / 2 px / 3 px / tone / capsules");
    x = 6;
    for (int r : {3, 6, 9, 12, 18}) {
        c.fillRoundRect({x, 184, 2 * r + 14, 2 * r}, r);
        x += 2 * r + 20;
    }
    c.strokeRoundRect({x, 184, 60, 36}, 12, kInk, 2);
    c.strokeRoundRect({x + 66, 184, 60, 36}, 16, kInk, 3);
    c.fillRoundRect({6, 226, 120, 36}, 18);
    c.strokeRoundRect({132, 226, 120, 36}, 18);
    c.fillRoundRect({258, 226, 42, 24}, 12);
    c.fillCircle(258 + 42 - 12, 238, 10, kPaper);
    c.strokeRoundRect({306, 226, 42, 24}, 12);
    c.strokeCircle(318, 238, 10);
    c.fillRoundRect({258, 256, 108, 4}, 2);
    c.fillRoundRect({6, 268, 376, 26}, 12, Paint::tone(8));
    c.strokeRoundRect({6, 268, 376, 26}, 12);
    c.fillRoundRect({8, 270, 120, 22}, 10);
}

void circlePage(Canvas& c) {
    label(c, 6, 3, "fillCircle d=1..30");
    int x = 6;
    for (int d = 1; d <= 30; ++d) {
        if (x + d > kWidth - 4) break;
        c.fillCircle(x + d / 2.0f, 14 + d / 2.0f, d / 2.0f);
        x += d + 3;
    }
    label(c, 6, 51, "strokeCircle d=5..36, 1 px");
    x = 6;
    for (int d = 5; d <= 36; d += 2) {
        if (x + d > kWidth - 4) break;
        c.strokeCircle(x + d / 2.0f, 62 + d / 2.0f, d / 2.0f);
        x += d + 4;
    }
    label(c, 6, 104, "squircle 54: fill, 1 px, 2 px, 3 px; 40, 30, 20");
    x = 6;
    c.fillSquircle({x, 116, 54, 54});
    for (int t = 1; t <= 3; ++t) c.strokeSquircle({x + t * 62, 116, 54, 54}, kInk, t);
    c.fillSquircle({254, 116, 40, 40});
    c.strokeSquircle({300, 116, 30, 30});
    c.fillSquircle({336, 116, 20, 20});
    c.strokeSquircle({362, 116, 20, 20});

    label(c, 6, 176, "arc: round and butt caps, thickness 3..12");
    x = 34;
    for (float t : {3.0f, 5.0f, 8.0f, 12.0f}) {
        c.arc(static_cast<float>(x), 216, 24, t, 0, 360, Paint::tone(4));
        c.arc(static_cast<float>(x), 216, 24, t, -30, 250);
        x += 62;
    }
    c.arc(282, 216, 24, 8, 20, 200, kInk, false);
    c.arc(344, 216, 24, 4, 200, 90);
    c.arc(344, 216, 14, 4, 0, 300);
    x = 20;
    for (float t : {3.0f, 4.0f, 6.0f}) {
        // A spinner: short arcs around a small radius.
        for (int i = 0; i < 4; ++i) c.arc(static_cast<float>(x), 270, 12, t, static_cast<float>(i * 90), 50);
        x += 40;
    }
    c.strokeCircle(160, 270, 20, kInk, 2);
    c.fillCircle(160, 270, 14);
    c.fillCircle(210, 270, 20.5f, Paint::tone(8));
    c.strokeCircle(210, 270, 20.5f);
}

void linePage(Canvas& c) {
    label(c, 6, 3, "line: clock hands, thickness 1, 2, 3, 5");
    float cx = 60;
    for (float t : {1.0f, 2.0f, 3.0f, 5.0f}) {
        for (int minute = 0; minute < 60; minute += 2) {
            float a = static_cast<float>(minute) * 0.10471976f;
            float inner = t >= 3 ? 14.0f : 8.0f;
            c.line(cx + std::sin(a) * inner, 70 - std::cos(a) * inner, cx + std::sin(a) * 44, 70 - std::cos(a) * 44,
                   kInk, t);
        }
        cx += 94;
    }
    label(c, 6, 124, "analog face");
    c.strokeCircle(80, 212, 72, kInk, 2);
    for (int i = 0; i < 60; ++i) {
        float a = static_cast<float>(i) * 0.10471976f, s = std::sin(a), k = -std::cos(a);
        bool hour = i % 5 == 0;
        c.line(80 + s * (hour ? 58.0f : 64.0f), 212 + k * (hour ? 58.0f : 64.0f), 80 + s * 67, 212 + k * 67, kInk,
               hour ? 3.0f : 1.0f, false);
    }
    c.line(80, 212, 80 + std::sin(5.4f) * 36, 212 - std::cos(5.4f) * 36, kInk, 6);
    c.line(80, 212, 80 + std::sin(1.1f) * 54, 212 - std::cos(1.1f) * 54, kInk, 4);
    c.line(80 - std::sin(3.5f) * 12, 212 + std::cos(3.5f) * 12, 80 + std::sin(3.5f) * 60, 212 - std::cos(3.5f) * 60,
           kInk, 1.5f);
    c.fillCircle(80, 212, 5);
    c.fillCircle(80, 212, 2, kPaper);

    label(c, 170, 124, "butt caps, polygons");
    for (int i = 0; i < 6; ++i)
        c.line(176, 140 + static_cast<float>(i) * 9, 250, 136 + static_cast<float>(i) * 16, kInk,
               static_cast<float>(i + 1), false);
    c.fillTriangle({270, 140}, {300, 155}, {270, 170});
    c.fillTriangle({330, 140}, {310, 170}, {350, 170});
    Point chevron[] = {{364, 140}, {368, 140}, {380, 155}, {368, 170}, {364, 170}, {376, 155}};
    c.fillPolygon(chevron, 6);
    Point star[] = {{300, 190}, {312, 226}, {282, 203}, {318, 203}, {288, 226}};
    c.fillPolygon(star, 5);
    Point check[] = {{336, 208}, {342, 202}, {350, 210}, {368, 190}, {374, 196}, {350, 222}};
    c.fillPolygon(check, 6);
    for (int i = 0; i < 8; ++i)
        c.line(180, 290, 180 + static_cast<float>(i) * 24, 240, kInk, 1);
}

void tonePage(Canvas& c) {
    label(c, 6, 3, "tone 0..16");
    for (int i = 0; i <= 16; ++i) {
        c.fillRect({6 + i * 23, 14, 20, 28}, Paint::tone(i));
        c.strokeRect({6 + i * 23, 14, 20, 28});
    }
    c.fillRoundRect({6, 50, 120, 30}, 10, Paint::tone(3));
    c.fillCircle(150, 65, 15, Paint::tone(6));
    c.fillSquircle({176, 50, 30, 30}, Paint::tone(10));
    c.fillRect({216, 64, 170, 1}, Paint::tone(8));
    c.fillRoundRect({216, 70, 170, 4}, 2, Paint::tone(6));
    c.fillRoundRect({216, 70, 70, 4}, 2);

    const char* latin = "The quick brown fox jumps over the lazy dog, then wraps onto as many lines as it needs.";
    const char* mixed = "今天多云转晴，气温 18 到 25 度，适合出门（记得带伞）。Wrapping mixes 中文 and English.";
    c.strokeRect({6, 90, 186, 84}, Paint::tone(8));
    c.drawTextBox({8, 92, 182, 80}, latin, type::body, Align::Left, kInk, 0, false);
    c.strokeRect({200, 90, 194, 84}, Paint::tone(8));
    c.drawTextBox({202, 92, 190, 80}, mixed, type::body, Align::Left, kInk, 0, false);

    c.strokeRect({6, 182, 186, 44}, Paint::tone(8));
    c.drawTextBox({8, 184, 182, 40}, latin, type::footnote, Align::Center, kInk, 2);
    c.strokeRect({200, 182, 194, 44}, Paint::tone(8));
    c.drawTextBox({202, 184, 190, 40}, mixed, type::headline, Align::Right, kInk, 2);

    c.fillRoundRect({6, 234, 120, 36}, 18);
    c.drawTextBox({6, 234, 120, 36}, "继续 Continue", type::headline, Align::Center, kPaper);
    c.strokeRoundRect({134, 234, 120, 36}, 18);
    c.drawTextBox({142, 234, 104, 36}, "A label that is too long", type::body, Align::Center);
    c.drawText("Title 标题", 264, 236, type::title);
    c.drawText("debug: 0123456789 ~!@#$%^&*()_+{|}", 6, 276, debugFont());
    c.drawText("missing: \xE2\x98\x83 \xF0\x9F\x98\x80 jgpqy", 6, 286, debugFont());

    // Shrunk and enlarged copies of the top-left of this page.
    Canvas copy(kWidth, kHeight);
    copy.blit(c, {0, 0, kWidth, kHeight}, {0, 0});
    c.blitScaled(copy, {0, 0, 200, 90}, {264, 263, 80, 36});
    c.blitScaled(copy, {6, 3, 24, 8}, {350, 263, 48, 16});
    c.strokeRect({263, 262, 82, 38}, Paint::tone(8));
}

// A screen's worth of drawing: about 30 text runs, 20 rounded rects, a few icons.
void typicalScreen(Canvas& c, const Bitmap& icon) {
    c.clear();
    c.drawText("9:41", 14, 3, type::caption);
    c.drawText("Settings 设置", 14, 24, type::largeTitle);
    for (int section = 0; section < 2; ++section) {
        int top = 62 + section * 122;
        c.strokeRoundRect({12, top, 376, 112}, 12);
        for (int row = 0; row < 3; ++row) {
            int y = top + row * 37;
            c.fillRoundRect({22, y + 6, 26, 26}, 7);
            c.drawBitmap(icon, 23, y + 7, kPaper);
            c.drawText("Wi-Fi 无线局域网", 58, y + 9, type::body);
            c.drawTextBox({196, y, 120, 37}, "Home Network", type::footnote, Align::Right);
            c.fillRoundRect({324, y + 7, 42, 24}, 12);
            c.fillCircle(354, static_cast<float>(y) + 19, 10, kPaper);
            c.drawText(">", 374, y + 9, type::body);
            if (row) c.fillRect({58, y, 330, 1}, Paint::tone(8));
        }
    }
    for (int i = 0; i < 4; ++i) {
        c.strokeRoundRect({190 + i * 50, 34, 44, 18}, 9);
        c.drawTextBox({190 + i * 50, 34, 44, 18}, "Tag", type::caption, Align::Center);
    }
    c.drawText("100%", 262, 3, type::caption);
    c.fillRoundRect({146, 291, 108, 4}, 2);
    c.fillRoundRect({300, 4, 80, 14}, 7, Paint::tone(8));
}

}  // namespace

int main() {
    struct Page {
        const char* file;
        void (*draw)(Canvas&);
    };
    const Page pages[] = {{"specimen_round_rects.png", roundRectPage},
                          {"specimen_circles_arcs.png", circlePage},
                          {"specimen_lines.png", linePage},
                          {"specimen_tones_text.png", tonePage}};
    for (const Page& page : pages) {
        Canvas c(kWidth, kHeight);
        page.draw(c);
        save(c, page.file);
    }

    Canvas iconCanvas(24, 24);
    iconCanvas.strokeCircle(12, 12, 10, kInk, 2);
    iconCanvas.fillCircle(12, 12, 4);
    Canvas screen(kWidth, kHeight);
    typicalScreen(screen, iconCanvas.asBitmap());
    save(screen, "specimen_screen.png");

    constexpr int kFrames = 2000;
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kFrames; ++i) typicalScreen(screen, iconCanvas.asBitmap());
    auto elapsed = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    std::printf("typical screen redraw: %.1f us per frame on this host\n", elapsed / kFrames);
    return 0;
}
