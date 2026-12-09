#include "apps/music/now_playing.h"

#include <cmath>
#include <functional>
#include <memory>
#include <string>

#include "apps/music/format.h"
#include "apps/music/widgets.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "svc/audio.h"
#include "sys/app.h"
#include "sys/runtime.h"
#include "ui/controls/button.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/progress.h"
#include "ui/controls/slider.h"

namespace app::music {

namespace {

namespace m = ui::metrics;
namespace icon = gfx::icon;
namespace audio = svc::audio;
using audio::PlayState;
using audio::Repeat;
using audio::Source;

constexpr int kSheetHeight = m::kSheetMaxHeight;
constexpr int kSide = 20;
constexpr int kArtTop = 8;
constexpr int kArtSize = 56;
constexpr int kArtRadius = 14;
constexpr int kTextGap = 14;
constexpr int kSpinnerSize = 20;
constexpr int kScrubTop = 76;
constexpr int kScrubHeight = 28;
constexpr int kTimesTop = 102;
constexpr int kTransportTop = 134;
constexpr int kTransportPitch = 76;
constexpr int kVolumeTop = 198;
constexpr int kVolumeIconGap = 10;
constexpr int kLiveHeight = 18;
constexpr int kLivePadding = 9;
constexpr int kLiveDot = 6;
constexpr int kLiveGap = 6;  // paper between the badge and the line it sits on
// A touch past the second: a position read exactly on the boundary may still
// show the old one.
constexpr uint32_t kSecondSlackMs = 10;

// A slider that also says when the finger lets go: the track is sought once, at
// the end of the gesture, not at every step of the drag.
class Scrubber : public ui::Slider {
public:
    std::function<void(bool commit)> onRelease;
    bool held() const { return held_; }

    void touch(const ui::TouchEvent& e) override {
        using Phase = ui::TouchEvent::Phase;
        if (e.phase == Phase::Down) held_ = true;
        ui::Slider::touch(e);
        if (e.phase != Phase::Up && e.phase != Phase::Cancel) return;
        held_ = false;
        if (onRelease) onRelease(e.phase == Phase::Up);
    }

private:
    bool held_ = false;
};

class NowPlayingView;
NowPlayingView* gView = nullptr;

class NowPlayingView : public ui::View {
public:
    NowPlayingView()
        : previous_(&icon::backward_fill_24, m::kCircleButtonLarge),
          play_(&icon::play_fill_24, m::kCircleButtonLarge, true),
          next_(&icon::forward_fill_24, m::kCircleButtonLarge),
          shuffle_(&icon::shuffle_20),
          repeat_(&icon::repeat_20) {
        for (ui::View* view : std::initializer_list<ui::View*>{&scrubber_, &previous_, &play_, &next_, &shuffle_,
                                                               &repeat_, &volume_, &spinner_}) {
            add(view);
        }
        previous_.onTap = [] { audio::previous(); };
        play_.onTap = [] { audio::toggle(); };
        next_.onTap = [] { audio::next(); };
        shuffle_.onTap = [this] { audio::setShuffle(!now_.shuffle); };
        repeat_.onTap = [this] {
            audio::setRepeat(now_.repeat == Repeat::Off ? Repeat::All : now_.repeat == Repeat::All ? Repeat::One : Repeat::Off);
        };
        scrubber_.onChange = [this](float) { invalidate(); };
        scrubber_.onRelease = [this](bool commit) {
            if (commit) audio::seek(scrubPosition(scrubber_.value(), now_.durationMs));
            refresh();
        };
        volume_.onChange = [](float value) { audio::setVolume(static_cast<int>(std::lround(value * 100))); };
        gView = this;
        refresh();
    }
    ~NowPlayingView() override {
        sys::cancel(second_);
        if (gView == this) gView = nullptr;
    }

    bool seekable() const { return now_.source == Source::Library && now_.durationMs > 0; }
    // What the scrubber stands for: the finger's position while it is held.
    uint32_t shownPositionMs() const {
        return scrubber_.held() ? scrubPosition(scrubber_.value(), now_.durationMs) : now_.positionMs;
    }
    bool scrubbing() const { return scrubber_.held(); }

    void layout() override {
        int width = frame.w - 2 * kSide;
        spinner_.frame = {frame.w - kSide - kSpinnerSize, kArtTop + (kArtSize - kSpinnerSize) / 2, kSpinnerSize,
                          kSpinnerSize};
        scrubber_.frame = {kSide, kScrubTop, width, kScrubHeight};

        int large = m::kCircleButtonLarge, small = m::kCircleButtonBar;
        int x = (frame.w - large) / 2;
        previous_.frame = {x - kTransportPitch, kTransportTop, large, large};
        play_.frame = {x, kTransportTop, large, large};
        next_.frame = {x + kTransportPitch, kTransportTop, large, large};
        int y = kTransportTop + (large - small) / 2;
        shuffle_.frame = {kSide, y, small, small};
        repeat_.frame = {frame.w - kSide - small, y, small, small};

        int inset = kSide + icon::speaker_fill_20.width + kVolumeIconGap;
        volume_.frame = {inset, kVolumeTop, frame.w - 2 * inset, kScrubHeight};
    }

    void tick(uint32_t) override {
        if (audio::version() != version_) refresh();
    }

    void draw(gfx::Canvas& c) override {
        core::Rect art{kSide, kArtTop, kArtSize, kArtSize};
        c.fillRoundRect(art, kArtRadius, gfx::kInk);
        ui::draw::bitmapCentered(c, sourceGlyph(now_.source, true), art, gfx::kPaper);

        int left = art.right() + kTextGap;
        int right = spinner_.hidden ? frame.w - kSide : spinner_.frame.x - kTextGap;
        std::string title = now_.source == Source::None ? L("未在播放", "Not Playing") : now_.title;
        std::string status = statusLine(now_);
        if (status.empty()) {
            ui::draw::text(c, {left, art.y, right - left, art.h}, title, gfx::type::title);
        } else {
            ui::draw::text(c, {left, art.y + 6, right - left, 24}, title, gfx::type::title);
            ui::draw::text(c, {left, art.y + 32, right - left, 17}, status, gfx::type::footnote);
        }

        if (now_.source == Source::Radio) {
            drawLive(c);
        } else if (seekable()) {
            const gfx::Font& font = gfx::type::footnote;
            core::Rect line{kSide, kTimesTop, frame.w - 2 * kSide, font.lineHeight};
            uint32_t position = shownPositionMs();
            ui::draw::text(c, line, clockText(position), font);
            ui::draw::text(c, line, remainingText(position, now_.durationMs), font, gfx::Align::Right);
        }

        int y = kVolumeTop + (kScrubHeight - icon::speaker_fill_20.height) / 2;
        c.drawBitmap(icon::speaker_fill_20, kSide, y);
        c.drawBitmap(icon::speaker_3_fill_20, frame.w - kSide - icon::speaker_3_fill_20.width, y);
    }

private:
    Scrubber scrubber_;
    ui::Slider volume_;
    ui::IconButton previous_, play_, next_, shuffle_, repeat_;
    ui::Spinner spinner_;
    audio::NowPlaying now_;
    uint32_t version_ = 0;
    sys::TimerId second_ = 0;

    // A stream has no length to scrub: where the scrubber would be, a line runs
    // the full width with a badge on it, solid while the station is on air.
    void drawLive(gfx::Canvas& c) {
        const gfx::Font& font = gfx::type::caption;
        std::string text = L("直播", "LIVE");
        int width = 2 * kLivePadding + kLiveDot + 5 + font.width(text);
        core::Rect badge{(frame.w - width) / 2, kScrubTop + (kScrubHeight - kLiveHeight) / 2, width, kLiveHeight};
        int mid = badge.y + badge.h / 2;
        c.hline(kSide, mid, badge.x - kLiveGap - kSide, gfx::Paint::tone(m::kHairlineTone));
        c.hline(badge.right() + kLiveGap, mid, frame.w - kSide - badge.right() - kLiveGap,
                gfx::Paint::tone(m::kHairlineTone));
        bool onAir = now_.state == PlayState::Playing;
        gfx::Paint ink = onAir ? gfx::kPaper : gfx::kInk;
        if (onAir) c.fillRoundRect(badge, badge.h / 2, gfx::kInk);
        else c.strokeRoundRect(badge, badge.h / 2, gfx::kInk);
        float dotY = static_cast<float>(badge.y) + badge.h / 2.0f;
        if (onAir) c.fillCircle(static_cast<float>(badge.x + kLivePadding) + kLiveDot / 2.0f, dotY, kLiveDot / 2.0f, ink);
        else c.strokeCircle(static_cast<float>(badge.x + kLivePadding) + kLiveDot / 2.0f, dotY, kLiveDot / 2.0f, ink);
        ui::draw::text(c, {badge.x + kLivePadding + kLiveDot + 5, badge.y, font.width(text), badge.h}, text, font,
                       gfx::Align::Left, ink);
    }

    void refresh() {
        version_ = audio::version();
        now_ = audio::snapshot();
        bool library = now_.source != Source::Radio;
        play_.icon = offersPause(now_.state) ? &icon::pause_fill_24 : &icon::play_fill_24;
        spinner_.hidden = now_.state != PlayState::Loading;
        scrubber_.hidden = !library;
        scrubber_.enabled = seekable();
        if (!scrubber_.held()) scrubber_.setValue(progress(now_.positionMs, now_.durationMs));
        shuffle_.hidden = repeat_.hidden = !library;
        shuffle_.filled = now_.shuffle;
        repeat_.filled = now_.repeat != Repeat::Off;
        repeat_.icon = now_.repeat == Repeat::One ? &icon::repeat_1_20 : &icon::repeat_20;
        // A drag in progress owns the knob; the stored volume is what it just set.
        if (!volume_.locksTouch()) volume_.setValue(static_cast<float>(audio::volume()) / 100.0f);
        invalidate();
        armSecond();
    }

    // Wakes for the next whole second of a playing file, and for nothing else: a
    // paused track or a radio stream leaves the screen at rest.
    void armSecond() {
        sys::cancel(second_);
        second_ = 0;
        if (now_.state != PlayState::Playing || !seekable()) return;
        second_ = sys::after(1000 - now_.positionMs % 1000 + kSecondSlackMs, [this] {
            second_ = 0;
            refresh();
        });
    }
};

}  // namespace

void presentNowPlaying() {
    if (gView != nullptr) return;
    sys::modals().presentSheet(std::make_unique<NowPlayingView>(), kSheetHeight);
}

void describeNowPlaying(sys::console::Fields& f) {
    f.flag("music_sheet", gView != nullptr);
    f.flag("music_scrubbing", gView != nullptr && gView->scrubbing());
    f.text("music_elapsed", gView != nullptr && gView->seekable() ? clockText(gView->shownPositionMs()) : "");
}

}  // namespace app::music
