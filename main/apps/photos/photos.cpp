#include "apps/photos/photos.h"

#include <cmath>
#include <cstdlib>
#include <functional>
#include <string>

#include "apps/photos/layout.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "svc/photos.h"
#include "svc/settings.h"
#include "sys/app.h"
#include "sys/console.h"
#include "sys/runtime.h"
#include "sys/ui_loop.h"
#include "ui/controls/alert.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/empty_state.h"
#include "ui/controls/progress.h"
#include "ui/motion.h"
#include "ui/paging.h"
#include "ui/scroll_view.h"

namespace app::photos {

namespace {

namespace icon = gfx::icon;
namespace type = gfx::type;
namespace lib = svc::photos;
namespace m = ui::metrics;

constexpr core::Rect kScreen{0, 0, m::kScreenWidth, m::kScreenHeight};
// The viewer's controls sit on paper bands over the picture: the status and
// navigation bars above, a caption line and the home indicator below.
constexpr int kTopBand = m::kStatusBarHeight + m::kNavBarHeight;
constexpr int kBottomBand = 40;
constexpr uint32_t kSlideshowMs = 4000;      // each picture stays this long
constexpr uint32_t kSlideshowTurnMs = 500;
constexpr uint32_t kToastMs = 1800;
constexpr int kToastHeight = 32;
constexpr int kSpinnerPlate = 20;            // radius of the paper disc under the spinner

class GridScreen;
class Viewer;
// The screens that exist, for the console's `state` and for callbacks that may
// outlive them (an action sheet option).
GridScreen* gGrid = nullptr;
Viewer* gViewer = nullptr;

// A picture that is not there: a dotted frame around a glyph, the same tile
// whether it is still being decoded or never will be.
void drawMissing(gfx::Canvas& c, core::Rect r, bool failed) {
    c.strokeRect(r, gfx::Paint::tone(m::kHairlineTone));
    ui::draw::bitmapCentered(c, failed ? icon::exclamationmark_triangle_fill_20 : icon::photo_fill_24, r);
}

// --- Grid ---------------------------------------------------------------------------

class GridView : public ui::View {
public:
    std::function<void(int)> onOpen;
    int count = 0;

    bool wantsTouch() const override { return true; }

    void touch(const ui::TouchEvent& e) override {
        using Phase = ui::TouchEvent::Phase;
        int at = cellAt(e.pos, count);
        int fired = -1;
        if (e.phase == Phase::Down) {
            pressed_ = at;
        } else if (e.phase == Phase::Up && at == pressed_) {
            fired = pressed_;
            pressed_ = -1;
        } else if (e.phase != Phase::Move || at != pressed_) {
            pressed_ = -1;
        }
        invalidate();
        if (fired >= 0 && onOpen) onOpen(fired);
    }

    void draw(gfx::Canvas& c) override {
        core::Rect clip = c.clipBounds();
        bool dark = sys::darkMode();
        for (int i = std::max(0, (clip.y - kGridTop) / kRowPitch) * kColumns; i < count; ++i) {
            core::Rect r = cellRect(i);
            if (r.y >= clip.bottom()) break;
            if (lib::PicturePtr thumb = lib::thumbnail(i)) {
                // Dark appearance inverts the frame; drawn inverted, the picture stays positive.
                c.drawBitmapOpaque(thumb->bitmap(), r.x, r.y, dark);
                // A dithered sky has no edge of its own against the paper.
                c.strokeRect(r.inset(-1));
                if (i == pressed_) ui::drawDim(c, r, m::kBackdropTone);
            } else {
                drawMissing(c, r, lib::failed(i));
            }
        }
        std::string total = std::to_string(count) + L(" 张照片", count == 1 ? " Photo" : " Photos");
        ui::draw::text(c, {0, frame.h - kFooterHeight + 16, frame.w, type::footnote.lineHeight}, total,
                       type::footnote, gfx::Align::Center);
    }

private:
    int pressed_ = -1;
};

// --- Viewer -------------------------------------------------------------------------

class Viewer : public ui::Screen {
public:
    // `from` is the thumbnail's rectangle on screen: the picture grows out of it.
    Viewer(int index, core::Rect from, std::function<void(int)> onIndex)
        : index_(index), from_(from), onIndex_(std::move(onIndex)) {
        navBarHidden = true;
        rightItems.push_back({&icon::ellipsis_16, "", [this] { showActions(); }, true});
        spinner_.frame = {(kScreen.w - spinner_.frame.w) / 2, (kScreen.h - spinner_.frame.h) / 2,
                          spinner_.frame.w, spinner_.frame.h};
        add(&spinner_);

        // The grid as it was last drawn stays behind the picture while it grows.
        backdrop_ = std::make_unique<gfx::Canvas>(kScreen.w, kScreen.h);
        backdrop_->blit(sys::screenCanvas(), kScreen, {0, 0});
        zoom_.onFinish = [this] { finishZoom(); };
        zoom_.animateTo(1, ui::motion::kAppOpenCurve, ui::motion::kAppOpenMs);

        offset_.onUpdate = [this](float v) {
            spinner_.frame.x = (kScreen.w - spinner_.frame.w) / 2 + static_cast<int>(std::lround(v));
        };
        offset_.onFinish = [this] { endRing(); };
        load();
        gViewer = this;
    }

    ~Viewer() override {
        sys::cancel(slideTimer_);
        sys::cancel(toastTimer_);
        if (gViewer == this) gViewer = nullptr;
    }

    void onAppear() override {
        // The shell forgets the hidden chrome when the app leaves the foreground,
        // and the card may have changed while it was away.
        applyChrome();
        lib::rescan();
    }
    void onDisappear() override {
        stopSlideshow();
        sys::setChromeHidden(false);
    }

    void tick(uint32_t) override {
        if (lib::version() == seen_ || closing_) return;
        int index = lib::indexOf(id_);
        if (index < 0) {
            // The card was taken out under this picture.
            closing_ = true;
            nav()->pop();
            return;
        }
        index_ = index;
        load();
    }

    bool wantsTouch() const override { return true; }

    void touch(const ui::TouchEvent& e) override {
        using Phase = ui::TouchEvent::Phase;
        switch (e.phase) {
            case Phase::Down:
                finishZoom();
                wasSlideshow_ = slideshow_;
                stopSlideshow();
                // Caught in flight, the picture carries on from where it is.
                offset_.stop();
                dragBase_ = offset_.value();
                dragging_ = caught_ = std::fabs(dragBase_) > 0.5f;
                // Past an end the picture shows the drag rubber-banded: unband it.
                if (caught_ && pageIndex(dragBase_ > 0 ? -1 : 1) < 0) {
                    dragBase_ = ui::paging::unRubberBand(dragBase_, static_cast<float>(kPagePitch));
                }
                break;
            case Phase::Move:
                if (!dragging_ && std::abs(e.delta().x) <= ui::motion::kTouchSlop) break;
                dragging_ = true;
                drag(dragBase_ + static_cast<float>(e.delta().x));
                break;
            case Phase::Up:
                if (dragging_) {
                    settle(e.vx);
                } else {
                    offset_.set(0);
                    endRing();
                    // A tap ends a slideshow by bringing the controls back.
                    setChrome(wasSlideshow_ || !chrome_);
                }
                dragging_ = false;
                break;
            case Phase::Cancel:
                if (dragging_) settle(0);
                dragging_ = false;
                break;
        }
    }

    void draw(gfx::Canvas& c) override {
        bool dark = sys::darkMode();
        if (backdrop_) {
            float t = zoom_.value();
            c.blit(*backdrop_, kScreen, {0, 0});
            ui::drawDim(c, bounds(), static_cast<int>(std::lround(t * m::kBackdropTone)));
            drawZoom(c, lerpRect(from_, kScreen, t), dark);
            return;
        }
        Screen::draw(c);
        int shift = static_cast<int>(std::lround(offset_.value()));
        for (int k = -1; k <= 1; ++k) {
            int x = shift + k * kPagePitch;
            if (x < frame.w && x + frame.w > 0) drawPage(c, x, k, dark);
        }
        if (chrome_) drawBands(c);
        if (!toast_.empty()) drawToast(c);
    }

    void describe(sys::console::Fields& f) const {
        f.number("photos_index", index_);
        f.text("photos_id", id_);
        f.flag("photos_chrome", chrome_);
        f.flag("photos_slideshow", slideshow_);
        f.flag("photos_loaded", pics_[1] != nullptr);
        f.flag("photos_failed", lib::failed(index_));
        f.number("photos_offset", std::lround(offset_.value()));
        f.text("photos_toast", toast_);
    }

    void useOnStandBy() {
        svc::settings::setString(svc::settings::key::kStandbyPhoto, id_);
        toast_ = L("已设为待机照片", "Set as StandBy Photo");
        sys::cancel(toastTimer_);
        toastTimer_ = sys::after(kToastMs, [this] {
            toast_.clear();
            invalidate();
        });
        invalidate();
    }

    void startSlideshow() {
        if (slideshow_) return;
        setChrome(false);
        slideshow_ = true;
        ring_ = true;
        load();
        sys::noteUserActivity();
        slideTimer_ = sys::every(kSlideshowMs, [this] { advance(); });
    }

private:
    int index_;
    int count_ = 0;
    std::string id_;       // of the picture showing: its index moves when the card is rescanned
    std::string caption_;
    lib::PicturePtr pics_[3];  // previous, showing, next
    uint32_t seen_ = 0;
    bool closing_ = false;

    core::Rect from_;
    std::function<void(int)> onIndex_;
    std::unique_ptr<gfx::Canvas> backdrop_;  // only while the opening zoom runs
    ui::Animated zoom_;
    ui::Spinner spinner_;

    ui::Animated offset_;  // how far the picture showing sits right of its place, px
    float dragBase_ = 0;
    bool caught_ = false;  // the finger came down on a moving picture
    bool dragging_ = false;

    bool chrome_ = false;
    bool slideshow_ = false;
    bool wasSlideshow_ = false;  // the touch in progress stopped a slideshow
    bool ring_ = false;          // the first picture follows the last (slideshow)
    sys::TimerId slideTimer_ = 0;
    std::string toast_;
    sys::TimerId toastTimer_ = 0;

    // Library index of the page k places after the one showing, or -1 for none.
    int pageIndex(int k) const {
        int i = index_ + k;
        if (ring_ && count_ > 1) return (i + count_) % count_;
        return i >= 0 && i < count_ ? i : -1;
    }

    // Fetches the three pages. A card picture that is not decoded yet comes back
    // null and arrives later with a version bump, which tick() turns into another load().
    void load() {
        seen_ = lib::version();
        count_ = lib::count();
        for (int k : {-1, 1, 0}) {  // the newest request is served first: the one showing goes last
            int i = pageIndex(k);
            pics_[k + 1] = i < 0 ? nullptr : lib::full(i);
        }
        lib::Item item = lib::item(index_);
        id_ = item.id;
        title = item.title;
        caption_ = item.subtitle.empty() ? L("存储卡", "Memory Card") : item.subtitle;
        syncSpinner();
        invalidate();
    }

    void syncSpinner() { spinner_.hidden = backdrop_ != nullptr || pics_[1] != nullptr || lib::failed(index_); }

    void finishZoom() {
        if (!backdrop_) return;
        zoom_.stop();
        backdrop_.reset();
        syncSpinner();
        invalidate();
    }

    void turn(int step) {
        index_ = pageIndex(step);
        if (onIndex_) onIndex_(index_);
        load();
    }

    void drag(float raw) {
        bool pastEnd = pageIndex(raw > 0 ? -1 : 1) < 0;
        offset_.set(pastEnd ? ui::paging::rubberBand(raw, static_cast<float>(kPagePitch)) : raw);
    }

    void settle(float velocity) {
        int step = pageStep(offset_.value(), velocity, caught_, index_, count_);
        if (step != 0) {
            // The neighbour becomes the picture showing, the same distance from its place.
            float at = offset_.value() + static_cast<float>(step * kPagePitch);
            turn(step);
            offset_.set(at);
        }
        offset_.springTo(0, ui::motion::kScrollSpring, velocity);
    }

    void advance() {
        sys::noteUserActivity();
        if (count_ < 2) return;
        turn(1);
        offset_.set(kPagePitch);
        offset_.animateTo(0, ui::Curve::EaseInOut, kSlideshowTurnMs);
    }

    void stopSlideshow() {
        if (!slideshow_) return;
        slideshow_ = false;
        sys::cancel(slideTimer_);
        slideTimer_ = 0;
        if (!offset_.running()) endRing();
    }

    // Once the last slideshow turn has come to rest the library has ends again.
    void endRing() {
        if (slideshow_ || !ring_) return;
        ring_ = false;
        load();
    }

    void setChrome(bool shown) {
        chrome_ = shown;
        applyChrome();
    }

    void applyChrome() {
        navBarHidden = !chrome_;
        sys::setChromeHidden(!chrome_);
        invalidate();
    }

    void showActions() {
        // Through gViewer: the sheet can outlive this screen (the card is pulled).
        ui::ActionSheet::show(title,
                              {{L("用于待机显示", "Use on StandBy"), ui::AlertButton::Role::Default,
                                [] { if (gViewer != nullptr) gViewer->useOnStandBy(); }},
                               {L("幻灯片放映", "Slideshow"), ui::AlertButton::Role::Default,
                                [] { if (gViewer != nullptr) gViewer->startSlideshow(); }}},
                              &sys::modals());
    }

    // The picture on its way from the thumbnail to the screen. It starts as the
    // thumbnail itself, pixel for pixel, and changes to the full picture once that
    // is the closer match.
    void drawZoom(gfx::Canvas& c, core::Rect r, bool dark) {
        lib::PicturePtr thumb = lib::thumbnail(index_);
        const lib::PicturePtr& full = pics_[1];
        const lib::PicturePtr& source = thumb && (r.w < 2 * kThumbW || !full) ? thumb : full;
        if (source) {
            c.drawBitmapScaled(source->bitmap(), {0, 0, source->width, source->height}, r, dark);
        } else {
            c.fillRect(r, gfx::kPaper);
        }
        c.strokeRect(r.inset(-1));
    }

    void drawPage(gfx::Canvas& c, int x, int k, bool dark) {
        int index = pageIndex(k);
        if (index < 0) return;
        if (const lib::PicturePtr& picture = pics_[k + 1]) {
            c.drawBitmapOpaque(picture->bitmap(), x, 0, dark);
            return;
        }
        if (lib::failed(index)) {
            int y = frame.h / 2 - 26;
            ui::draw::bitmapCentered(c, icon::exclamationmark_triangle_fill_20, {x, y, frame.w, 20});
            ui::draw::text(c, {x + m::kScreenMargin, y + 28, frame.w - 2 * m::kScreenMargin, type::headline.lineHeight},
                           L("无法显示这张图片", "This picture can't be shown"), type::headline, gfx::Align::Center);
            return;
        }
        // Still decoding: the thumbnail, enlarged, stands in under the spinner.
        if (lib::PicturePtr thumb = lib::thumbnail(index)) {
            c.drawBitmapScaled(thumb->bitmap(), {0, 0, thumb->width, thumb->height}, {x, 0, frame.w, frame.h}, dark);
        }
        if (k == 0) {
            float cx = x + frame.w / 2.0f, cy = frame.h / 2.0f;
            c.fillCircle(cx, cy, kSpinnerPlate, gfx::kPaper);
            c.strokeCircle(cx, cy, kSpinnerPlate);
        }
    }

    void drawBands(gfx::Canvas& c) {
        // Ink rules, not tone hairlines: a dithered picture would swallow those.
        c.fillRect({0, 0, frame.w, kTopBand}, gfx::kPaper);
        c.hline(0, kTopBand, frame.w);
        core::Rect band{0, frame.h - kBottomBand, frame.w, kBottomBand};
        c.fillRect(band, gfx::kPaper);
        c.hline(0, band.y - 1, frame.w);

        const gfx::Font& font = type::footnote;
        core::Rect row{m::kRowInset, band.y + 6, frame.w - 2 * m::kRowInset, font.lineHeight};
        std::string place = std::to_string(index_ + 1) + " / " + std::to_string(count_);
        int right = row.right() - ui::draw::text(c, row, place, font, gfx::Align::Right) - 8;
        if (lib::standbyIndex() == index_) {
            // Marks the picture StandBy shows.
            const char* mark = L("待机", "StandBy");
            int width = type::caption.width(mark) + 12;
            core::Rect badge{right - width, row.y, width, row.h};
            c.strokeRoundRect(badge, badge.h / 2);
            ui::draw::text(c, badge, mark, type::caption, gfx::Align::Center);
            right = badge.x - 8;
        }
        ui::draw::text(c, {row.x, row.y, right - row.x, row.h}, caption_, font);
    }

    // An ink capsule with a paper edge, so it reads over any picture.
    void drawToast(gfx::Canvas& c) {
        const gfx::Bitmap& check = icon::checkmark_16;
        int textW = type::headline.width(toast_);
        int width = m::kRowInset + check.width + 6 + textW + m::kRowInset + 2;
        core::Rect r{(frame.w - width) / 2, frame.h - kBottomBand - 14 - kToastHeight, width, kToastHeight};
        c.fillRoundRect(r.inset(-2), r.h / 2 + 2, gfx::kPaper);
        c.fillRoundRect(r, r.h / 2, gfx::kInk);
        c.drawBitmap(check, r.x + m::kRowInset, r.y + (r.h - check.height) / 2, gfx::kPaper);
        ui::draw::text(c, {r.x + m::kRowInset + check.width + 6, r.y, textW, r.h}, toast_, type::headline,
                       gfx::Align::Left, gfx::kPaper);
    }
};

// --- Grid screen --------------------------------------------------------------------

class GridScreen : public ui::Screen {
public:
    GridScreen()
        : empty_(&icon::photo_56, L("没有照片", "No Photos"),
                 L("把 JPEG 图片放进存储卡的 photos 文件夹。", "Put JPEG pictures in the photos folder of the memory card.")) {
        title = L("照片", "Photos");
        largeTitle = true;
        add(&scroll_);
        scroll_.content().add(&grid_);
        add(&empty_);
        grid_.onOpen = [this](int index) { open(index); };
        gGrid = this;
    }

    ~GridScreen() override {
        if (gGrid == this) gGrid = nullptr;
    }

    void onAppear() override {
        // This is how a card put in or taken out since last time is noticed.
        lib::rescan();
        sync();
        if (viewed_ >= 0 && viewed_ < grid_.count) {
            // Back from the viewer: the picture it ended on is in view.
            layoutIfNeeded();
            core::Rect cell = cellRect(viewed_);
            scroll_.reveal(cell.y - kGridTop, cell.h + 2 * kGridTop, false);
        }
        viewed_ = -1;
    }

    void layout() override {
        scroll_.frame = contentRect();
        // Centred in what the large title leaves.
        empty_.frame = contentRect();
        empty_.frame.y += largeTitleInset();
        empty_.frame.h -= largeTitleInset();
        setNavScroll(&scroll_);
    }

    void tick(uint32_t) override {
        if (lib::version() != seen_) sync();
    }

    void describe(sys::console::Fields& f) const {
        f.number("photos_count", grid_.count);
        f.number("photos_scroll", scrollOffset());
        f.flag("photos_empty", !empty_.hidden);
    }

private:
    ui::ScrollView scroll_;
    GridView grid_;
    ui::EmptyState empty_;
    uint32_t seen_ = 0;
    int viewed_ = -1;  // picture the viewer is on, to scroll to when it closes

    void sync() {
        seen_ = lib::version();
        int count = lib::count();
        grid_.count = count;
        grid_.frame = {0, 0, kScreen.w, gridHeight(count)};
        scroll_.setContentLength(grid_.frame.h);
        scroll_.hidden = count == 0;
        empty_.hidden = count > 0;
        invalidate();
    }

    void open(int index) {
        core::Rect cell = cellRect(index);
        core::Point origin = grid_.toScreen(cell.origin());
        viewed_ = index;
        // Not the push slide: the viewer animates its own opening from the thumbnail.
        nav()->push(std::make_unique<Viewer>(index, core::Rect{origin.x, origin.y, cell.w, cell.h},
                                             [this](int shown) { viewed_ = shown; }),
                    false);
    }
};

void describe(sys::console::Fields& f) {
    if (gGrid == nullptr) return;  // the app is not running
    f.text("photos_view", gViewer != nullptr ? "viewer" : "grid");
    gGrid->describe(f);
    if (gViewer != nullptr) gViewer->describe(f);
}

}  // namespace

std::unique_ptr<ui::Screen> makeRoot() {
    sys::console::addStateHook(describe);
    return std::make_unique<GridScreen>();
}

}  // namespace app::photos
