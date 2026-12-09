// Small views shared by Music's screens: the mark on the row that is playing and
// the mini player above the tab bar.
#pragma once

#include <functional>
#include <string>

#include "svc/audio.h"
#include "ui/animation.h"
#include "ui/controls/button.h"
#include "ui/controls/list_view.h"
#include "ui/view.h"

namespace app::music {

inline constexpr int kMiniHeight = 44;
inline constexpr int kMiniGap = 6;  // mini player to the tab bar

// Trailing mark of the row that is loaded: level bars while it plays, low bars
// while it is paused, a spinner while it loads and a warning when it failed.
ui::Accessory currentMark(const svc::audio::NowPlaying& now);

// Glyph for the artwork tile, by source and tile size (20 or 30).
const gfx::Bitmap& sourceGlyph(svc::audio::Source source, bool large);

class MiniPlayer : public ui::View {
public:
    MiniPlayer();

    // A tap anywhere but the buttons.
    std::function<void()> onOpen;
    void show(const svc::audio::NowPlaying& now);

    void layout() override;
    void draw(gfx::Canvas& c) override;
    void drawOverlay(gfx::Canvas& c) override;
    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override;

private:
    ui::IconButton play_;
    ui::IconButton next_;
    ui::PressHighlight press_;
    svc::audio::Source source_ = svc::audio::Source::None;
    std::string title_;
    std::string status_;
};

}  // namespace app::music
