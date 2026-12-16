// The top of an app's page in the Store: the app's icon as Home draws it, its
// name, subtitle and main action, a strip of facts (version, size, developer),
// then what is new and the description. The page's list follows below it
// (ui::ListView::setHeader). UI thread only.
#pragma once

#include <array>
#include <string>
#include <string_view>
#include <utility>

#include "gfx/canvas.h"
#include "ui/controls/list_view.h"
#include "ui/view.h"

namespace ui {
class Button;
class StopRing;
class Spinner;
}  // namespace ui

namespace app::store {

class AppHeader : public ui::View {
public:
    struct Content {
        const gfx::Bitmap* icon = nullptr;  // the 30 px glyph; null draws the icon outlined
        std::string name;
        std::string subtitle;
        // The main action: a Button (none or disabled for none), a Progress
        // ring or a Spinner, as a list row's accessory says it.
        ui::Accessory action;
        std::string note;  // a line under the action
        // Each fact is a label and a value; an empty value leaves the strip out.
        std::array<std::pair<std::string, std::string>, 3> facts;
        std::string whatsNewVersion;  // beside the heading of what is new
        // Views into texts the page keeps while it shows them; empty leaves the
        // part out.
        std::string_view whatsNew;
        std::string_view description;
        std::string status;  // where the texts go while they come, or why they did not
    };

    AppHeader();
    ~AppHeader() override;

    // Takes the content; the action's control is kept when its kind (and a
    // button's title) stays, so a press on it survives the reload the store's
    // progress causes.
    void set(Content content);
    // The height the content takes at `width`, for ListView::setHeader.
    int heightFor(int width);
    const Content& content() const { return content_; }
    ui::View* actionView() const { return action_; }

    void layout() override;
    void draw(gfx::Canvas& c) override;

private:
    Content content_;
    ui::Button* button_ = nullptr;
    ui::StopRing* ring_ = nullptr;
    ui::Spinner* spinner_ = nullptr;
    ui::View* action_ = nullptr;  // whichever of the three is shown
    // The heights of the texts at width_, measured once per set().
    int width_ = -1;
    int whatsNewHeight_ = 0;
    int descriptionHeight_ = 0;

    void measure(int width);
    // Lays the content out at `width` (measured), drawing it on `c` when
    // given. Returns the height.
    int place(int width, gfx::Canvas* c);
};

}  // namespace app::store
