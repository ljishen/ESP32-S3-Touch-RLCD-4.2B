#include "apps/music/widgets.h"

#include "apps/music/format.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"

namespace app::music {

namespace {

namespace m = ui::metrics;
namespace icon = gfx::icon;
using svc::audio::PlayState;
using svc::audio::Source;

constexpr int kMarkSize = 20;
constexpr int kMiniRadius = 14;
constexpr int kMiniInset = 6;
constexpr int kMiniArt = 32;
constexpr int kMiniArtRadius = kMiniRadius - kMiniInset;  // concentric with the plate
constexpr int kMiniButton = 32;
constexpr int kMiniButtonGap = 6;
constexpr int kMiniTextGap = 10;

class Mark : public ui::View {
public:
    enum class Kind : uint8_t { Playing, Paused, Failed };
    explicit Mark(Kind kind) : kind_(kind) { frame.w = frame.h = kMarkSize; }

    void draw(gfx::Canvas& c) override {
        if (kind_ == Kind::Failed) {
            c.drawBitmap(icon::exclamationmark_triangle_fill_20, 0, 0);
            return;
        }
        // Four bars standing on one base line, as a level meter caught mid-song.
        static constexpr int kLevels[] = {8, 16, 11, 5};
        for (int i = 0; i < 4; ++i) {
            int height = kind_ == Kind::Playing ? kLevels[i] : 3;
            c.fillRect({1 + i * 5, 18 - height, 3, height});
        }
    }

private:
    Kind kind_;
};

}  // namespace

ui::Accessory currentMark(const svc::audio::NowPlaying& now) {
    if (now.state == PlayState::Loading) return ui::Accessory::spinner();
    Mark::Kind kind = !now.error.empty()                  ? Mark::Kind::Failed
                      : now.state == PlayState::Playing ? Mark::Kind::Playing
                                                        : Mark::Kind::Paused;
    return ui::Accessory::custom(std::make_unique<Mark>(kind));
}

const gfx::Bitmap& sourceGlyph(Source source, bool large) {
    if (source == Source::Radio) {
        return large ? icon::antenna_radiowaves_left_right_30 : icon::antenna_radiowaves_left_right_20;
    }
    return large ? icon::music_note_2_30 : icon::music_note_2_20;
}

MiniPlayer::MiniPlayer() : play_(&icon::play_fill_16, kMiniButton), next_(&icon::forward_fill_16, kMiniButton) {
    add(&play_);
    add(&next_);
    play_.onTap = [] { svc::audio::toggle(); };
    next_.onTap = [] { svc::audio::next(); };
}

void MiniPlayer::show(const svc::audio::NowPlaying& now) {
    source_ = now.source;
    title_ = now.title;
    status_ = statusLine(now);
    play_.icon = offersPause(now.state) ? &icon::pause_fill_16 : &icon::play_fill_16;
    invalidate();
}

void MiniPlayer::layout() {
    int y = (frame.h - kMiniButton) / 2;
    next_.frame = {frame.w - kMiniInset - kMiniButton, y, kMiniButton, kMiniButton};
    play_.frame = {next_.frame.x - kMiniButtonGap - kMiniButton, y, kMiniButton, kMiniButton};
}

void MiniPlayer::draw(gfx::Canvas& c) {
    c.fillRoundRect(bounds(), kMiniRadius, gfx::kInk);
    c.fillRoundRect(bounds().inset(1), m::innerRadius(kMiniRadius, 1), gfx::kPaper);

    core::Rect art{kMiniInset, kMiniInset, kMiniArt, kMiniArt};
    c.fillRoundRect(art, kMiniArtRadius, gfx::kInk);
    ui::draw::bitmapCentered(c, sourceGlyph(source_, false), art, gfx::kPaper);

    int left = art.right() + kMiniTextGap;
    int width = play_.frame.x - kMiniTextGap - left;
    if (status_.empty()) {
        ui::draw::text(c, {left, 0, width, frame.h}, title_, gfx::type::headline);
    } else {
        ui::draw::text(c, {left, 3, width, 20}, title_, gfx::type::headline);
        ui::draw::text(c, {left, 23, width, 17}, status_, gfx::type::footnote);
    }
}

void MiniPlayer::drawOverlay(gfx::Canvas& c) {
    if (press_.active()) c.fillRoundRect(bounds().inset(1), m::innerRadius(kMiniRadius, 1), gfx::Paint::invert());
}

void MiniPlayer::touch(const ui::TouchEvent& e) {
    using Phase = ui::TouchEvent::Phase;
    bool inside = bounds().inset(-m::kPressSlop).contains(e.pos);
    switch (e.phase) {
        case Phase::Down: press_.press(); break;
        case Phase::Move:
            if (!inside) press_.cancel();
            break;
        case Phase::Up: {
            bool fire = press_.active() && inside;
            press_.release();
            // Last: the handler presents a sheet over this view.
            if (auto open = onOpen; fire && open) open();
            break;
        }
        case Phase::Cancel: press_.cancel(); break;
    }
}

}  // namespace app::music
