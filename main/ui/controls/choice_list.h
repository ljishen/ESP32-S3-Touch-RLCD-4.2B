// ChoiceList: the buttons of an alert or action sheet: text cells split by
// hairlines, highlighted inside the rounded card they belong to.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ui/animation.h"
#include "ui/view.h"

namespace ui {

class ChoiceList : public View {
public:
    struct Item {
        std::string label;
        const gfx::Font* font;
    };
    std::vector<Item> items;
    bool horizontal = false;  // cells side by side instead of stacked
    bool topRule = false;     // hairline above the first cell
    // The card the cells sit in, in this view's coordinates: highlights follow its
    // corners.
    core::Rect card;
    int cardRadius = 0;
    // Fired last in touch handling, so the handler may dismiss the owner.
    std::function<void(int)> onPick;

    core::Rect cellRect(int index) const;

    bool wantsTouch() const override { return true; }
    void touch(const TouchEvent& e) override;
    void draw(gfx::Canvas& c) override;

private:
    int pressed_ = -1;
    PressHighlight press_;

    int cellAt(core::Point p) const;
};

}  // namespace ui
