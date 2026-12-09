// ImageView: a bitmap centred in the frame. Masked draws only the bitmap's ink (an
// icon over whatever is behind); opaque writes both colours (a photograph).
#pragma once

#include "gfx/canvas.h"
#include "ui/view.h"

namespace ui {

class ImageView : public View {
public:
    explicit ImageView(const gfx::Bitmap* bitmap = nullptr, bool opaque = false)
        : bitmap(bitmap), opaque(opaque) {}

    const gfx::Bitmap* bitmap;
    bool opaque;
    gfx::Paint paint = gfx::kInk;  // masked only

    void draw(gfx::Canvas& c) override {
        if (bitmap == nullptr) return;
        int x = (frame.w - bitmap->width) / 2, y = (frame.h - bitmap->height) / 2;
        if (opaque) {
            c.drawBitmapOpaque(*bitmap, x, y);
        } else {
            c.drawBitmap(*bitmap, x, y, paint);
        }
    }
};

}  // namespace ui
