#include "wasm/screen.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/datetime.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "hal/hal.h"
#include "svc/appdata.h"
#include "svc/clock.h"
#include "svc/files.h"
#include "svc/notify.h"
#include "sys/app.h"
#include "sys/console.h"
#include "sys/runtime.h"
#include "sys/ui_loop.h"
#include "ui/controls/alert.h"
#include "ui/controls/list_screen.h"
#include "ui/controls/text_entry.h"
#include "ui/metrics.h"
#include "ui/nav_stack.h"
#include "wasm/package.h"
#include "wasm/runtime.h"

namespace wasm {

namespace {

std::string gLastError;

// Most apps compile in well under this (13-62 ms on the board): until then the
// root shows only its title, so a quick load does not flash a "Loading…" row.
constexpr uint32_t kLoadingRowDelayMs = 300;

// At most `max` bytes of `text`, not cutting a UTF-8 sequence.
std::string clampBytes(std::string text, size_t max) {
    if (text.size() <= max) return text;
    size_t n = max;
    while (n > 0 && (static_cast<uint8_t>(text[n]) & 0xC0) == 0x80) --n;
    text.resize(n);
    return text;
}

// rlcd_row2's icons, RLCD_ICON_* in sdk/rlcd.h: the numbers never change.
const gfx::Bitmap* const kRowIcons[kIcons] = {
    &gfx::icon::info_circle_fill_20,  &gfx::icon::exclamationmark_triangle_fill_20,
    &gfx::icon::gear_alt_fill_20,     &gfx::icon::clock_fill_20,
    &gfx::icon::alarm_fill_20,        &gfx::icon::timer_20,
    &gfx::icon::music_note_list_20,   &gfx::icon::sun_max_fill_20,
    &gfx::icon::moon_fill_20,         &gfx::icon::cloud_fill_20,
    &gfx::icon::drop_fill_20,         &gfx::icon::thermometer_20,
    &gfx::icon::wifi_20,              &gfx::icon::mic_fill_20,
    &gfx::icon::arrow_down_circle_fill_20, &gfx::icon::battery_100_20,
};

class AppScreen;

static_assert(RLCD_FRAME_MS == sys::kFrameMs, "sdk/rlcd.h tells apps the beat");
static_assert(RLCD_CANVAS_WIDTH == ui::metrics::kScreenWidth && RLCD_CANVAS_HEIGHT == ui::metrics::kScreenHeight,
              "sdk/rlcd.h tells apps the canvas's size");

// A game's screen (level 3): the whole display, cleared to paper and drawn with
// the frame's calls, in order. Its touches go to the app.
class CanvasView : public ui::View {
public:
    CanvasView(std::function<void(TouchPhase, core::Point)> onTouch, const App& app)
        : onTouch_(std::move(onTouch)), app_(app) {
        // The app draws past its edges as it likes; while the canvas slides, the
        // screen beside it is on the same canvas.
        clips = true;
    }
    Drawing drawing;
    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override { onTouch_(static_cast<TouchPhase>(e.phase), e.pos); }
    void draw(gfx::Canvas& c) override {
        c.fillRect(bounds(), gfx::kPaper);
        for (const DrawOp& op : drawing.ops) drawOp(c, op);
    }

private:
    static_assert(static_cast<int>(ui::TouchEvent::Phase::Down) == static_cast<int>(TouchPhase::Down) &&
                      static_cast<int>(ui::TouchEvent::Phase::Move) == static_cast<int>(TouchPhase::Move) &&
                      static_cast<int>(ui::TouchEvent::Phase::Up) == static_cast<int>(TouchPhase::Up) &&
                      static_cast<int>(ui::TouchEvent::Phase::Cancel) == static_cast<int>(TouchPhase::Cancel),
                  "touch() passes ui phases to the app as RLCD_TOUCH_*");
    std::function<void(TouchPhase, core::Point)> onTouch_;
    const App& app_;  // the session's, which outlives its screens

    // The app's numbers are any int32. Edges and ends are cut to this far past
    // the screen, which leaves what shows as the app meant it and keeps the
    // shapes' arithmetic (int, and float sampled at pixel centres) exact.
    static constexpr int64_t kReach = 4096;
    static int edge(int64_t v) { return static_cast<int>(std::clamp(v, -kReach, kReach)); }
    void drawOp(gfx::Canvas& c, const DrawOp& op) const {
        gfx::Paint p = op.ink ? gfx::kInk : gfx::kPaper;
        // Shapes are sampled at pixel centres: + 0.5 puts a centre or an end on the pixel the app named.
        switch (op.kind) {
        case DrawOp::Kind::Fill:
        case DrawOp::Kind::FrameRect: {
            if (op.c <= 0 || op.d <= 0) break;
            int x0 = edge(op.a), y0 = edge(op.b);
            core::Rect r{x0, y0, edge(int64_t{op.a} + op.c) - x0, edge(int64_t{op.b} + op.d) - y0};
            if (op.kind == DrawOp::Kind::Fill) {
                c.fillRect(r, p);
            } else {
                c.strokeRect(r, p);
            }
            break;
        }
        case DrawOp::Kind::Line: {
            double x0 = op.a + 0.5, y0 = op.b + 0.5, x1 = op.c + 0.5, y1 = op.d + 0.5;
            if (!clipLine(x0, y0, x1, y1)) break;
            c.line(static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(x1), static_cast<float>(y1),
                   p);
            break;
        }
        case DrawOp::Kind::Disc:
        case DrawOp::Kind::Ring: {
            // The radius is at most kMaxRadius (runtime.cpp), so a disc that reaches
            // the screen has its centre within the reach of float.
            int64_t cx = op.a, cy = op.b, r = op.c;
            if (r < 0 || cx + r < 0 || cy + r < 0 || cx - r > frame.w || cy - r > frame.h) break;
            auto fx = static_cast<float>(cx) + 0.5f, fy = static_cast<float>(cy) + 0.5f;
            if (op.kind == DrawOp::Kind::Disc) {
                c.fillCircle(fx, fy, static_cast<float>(r), p);
            } else {
                c.strokeCircle(fx, fy, static_cast<float>(r), p);
            }
            break;
        }
        case DrawOp::Kind::Text: {
            static const gfx::Font* const kSizes[kTextSizes] = {&gfx::type::caption, &gfx::type::body,
                                                                &gfx::type::title};
            // A glyph of these sizes (20 px at most) advances under 32 px, so a text
            // of kMaxTextBytes that starts past kTextReach shows nothing either way.
            constexpr int32_t kTextReach = 16384;
            static_assert(kMaxTextBytes * 32 < kTextReach);
            std::string_view text(drawing.text.data() + op.textAt, op.textLen);
            c.drawText(text, std::clamp(op.a, -kTextReach, kTextReach), std::clamp(op.b, -kTextReach, kTextReach),
                       *kSizes[op.size], p);
            break;
        }
        case DrawOp::Kind::Sprite: {
            // A sprite set again since the frame draws as it is now, unless it
            // grew past the size the frame's drawing was counted at (set larger
            // in a touch, say): then it is left out until the next frame, which
            // may not come while the canvas slides away.
            App::Sprite s = app_.sprite(op.c);
            if (s.bits == nullptr || s.width > op.textAt || s.height > op.textLen) break;
            static_assert(kMaxSpriteSize < kReach);
            c.drawBitmap({s.bits, s.width, s.height}, edge(op.a), edge(op.b), p);
            break;
        }
        }
    }
    // Liang-Barsky: the part of the segment within kReach of the screen's
    // corner, its slope kept. False when none is.
    static bool clipLine(double& x0, double& y0, double& x1, double& y1) {
        double dx = x1 - x0, dy = y1 - y0, t0 = 0, t1 = 1;
        auto keep = [&](double p, double q) {
            if (p == 0) return q >= 0;
            double t = q / p;
            if (p < 0) {
                if (t > t1) return false;
                t0 = std::max(t0, t);
            } else {
                if (t < t0) return false;
                t1 = std::min(t1, t);
            }
            return true;
        };
        auto reach = static_cast<double>(kReach);
        if (!keep(-dx, x0 + reach) || !keep(dx, reach - x0) || !keep(-dy, y0 + reach) || !keep(dy, reach - y0)) {
            return false;
        }
        double sx = x0, sy = y0;
        x0 = sx + t0 * dx;
        y0 = sy + t0 * dy;
        x1 = sx + t1 * dx;
        y1 = sy + t1 * dy;
        return true;
    }
};

// One launch of an app: what all its screens share.
struct Session {
    std::shared_ptr<const Package> package;  // kept for this launch, also after an update replaced it
    std::unique_ptr<App> app;  // null while the module compiles, and when it did not load
    std::string loadError;
    AppScreen* root = nullptr;   // null once the root screen is destroyed
    AppScreen* shown = nullptr;  // the screen on display, null while the app is away
    sys::TimerId timer = 0;      // the app's rlcd_set_timer
    bool timerDue = false;       // it came while the app was away
    std::optional<Question> waiting;  // asked by an answer that came while the app was away
    bool quitting = false;
    bool slow = false;  // still compiling after kLoadingRowDelayMs: say so
    ~Session() {
        if (timer != 0) sys::cancel(timer);
    }
};

// The newest launch. A module compiled for an older one (the shell closed it,
// and may have launched the app again) is dropped: the old root can outlive
// its launch until the shell's next tick.
std::weak_ptr<Session> gCurrent;
// Counts launches, so the compute task skips a compile that a newer launch made
// stale before it started: quick relaunches queue one compile each.
std::atomic<uint32_t> gLaunches{0};

// Tells the user and leaves the app. The quit is posted: this runs inside the
// app's own callbacks, and inside the shell's launch on the simulator, where
// sys::compute runs inline.
void quit(Session& s) {
    if (s.quitting) return;
    s.quitting = true;
    gLastError = s.app != nullptr ? s.app->error() : s.loadError;
    std::fprintf(stderr, "wasm: %s stopped: %s\n", s.package->id.c_str(), gLastError.c_str());
    svc::notify::post({.icon = "bell_fill",
                       .title = L(s.package->nameZh.c_str(), s.package->nameEn.c_str()),
                       .message = L("应用意外退出", "The app quit unexpectedly")});
    sys::post([id = s.package->id] { sys::quitApp(id.c_str()); });
}

class AppScreen : public ui::ListScreen {
public:
    AppScreen(std::shared_ptr<Session> session, int32_t screen)
        : ui::ListScreen(screen == 0 ? L(session->package->nameZh.c_str(), session->package->nameEn.c_str()) : "",
                         screen == 0),
          s_(std::move(session)),
          screen_(screen) {}
    ~AppScreen() override {
        // Not stopFrames: the status bar is no longer this screen's to show.
        if (frames_ != 0) sys::cancel(frames_);
        if (s_->root == this) s_->root = nullptr;
        if (s_->shown == this) s_->shown = nullptr;
    }
    void onAppear() override {
        ui::ListScreen::onAppear();
        s_->shown = this;
        tellVisible(true);
        if (canvas_ != nullptr) startFrames();
        // Not called from here: NavStack::push and pop call onAppear before they
        // start their transition, and the timer may push or pop.
        if (s_->timerDue && s_->shown == this) {
            s_->timerDue = false;
            armTimer(s_, 0);
        }
        if (s_->waiting && s_->shown == this && s_->app != nullptr && !s_->app->stopped()) {
            Question q = std::move(*s_->waiting);
            s_->waiting.reset();
            ask(q);
        }
    }
    void onDisappear() override {
        stopFrames();
        if (s_->shown == this) s_->shown = nullptr;
        tellVisible(false);
        ui::ListScreen::onDisappear();
    }
    // The app was loaded while this screen was on display.
    void loaded() {
        reload();
        if (s_->shown == this) tellVisible(true);
        if (s_->shown == this && canvas_ != nullptr) startFrames();
    }
    void layout() override {
        ui::ListScreen::layout();
        if (canvas_ != nullptr) canvas_->frame = bounds();
    }
    // After any call into the app: what it asked for. False when it stopped.
    // `framed`: the call was rlcd_frame or rlcd_touch.
    bool handle(bool ok, bool framed = false);
    // Calls rlcd_timer after `ms` (0: on the next pass), replacing any pending one.
    static void armTimer(const std::shared_ptr<Session>& s, uint32_t ms);
    static void fireTimer(const std::shared_ptr<Session>& s);
    // A change of language keeps the app running: the screen on display describes
    // itself again (the app reads the language as it does); those below it do so
    // when they appear.
    void tick(uint32_t nowMs) override {
        ui::ListScreen::tick(nowMs);
        if (core::language() != language_) reload();
    }
    void build(ui::ListBuilder& b) override {
        language_ = core::language();
        App* app = s_->app.get();
        if (app == nullptr && s_->loadError.empty()) {
            // The module compiles on hal::compute's task.
            setTitle("");
            if (s_->slow) b.row({.title = L("正在载入…", "Loading…")});
            return;
        }
        if (app == nullptr || app->stopped()) return;
        Page page;
        rebuildOwed_ = false;
        if (!app->build(screen_, page, inFrameSlot_)) return quit(*s_);
        if (page.canvas) {
            guardExit_ = page.guardExit;
            if (hidBar_) sys::setExitGuard(guardExit_);  // rebuilt while it shows
            return makeCanvas();
        }
        setTitle(std::move(page.title));
        for (SectionSpec& section : page.sections) {
            b.section(std::move(section.header), std::move(section.footer));
            for (RowSpec& spec : section.rows) b.row(toRow(spec));
        }
    }

private:
    std::shared_ptr<Session> s_;
    int32_t screen_;
    core::Language language_ = core::language();  // the one the rows were described in
    // Level 3: once the app made this screen a canvas, it stays one.
    std::unique_ptr<CanvasView> canvas_;
    Drawing next_;               // the frame being drawn, compared with the canvas's
    sys::TimerId frames_ = 0;    // the next frame
    uint32_t lastFrameMs_ = 0;   // 0 before the first frame since the screen appeared
    bool hidBar_ = false;        // this screen hid the status bar and set the exit guard
    bool guardExit_ = false;     // the canvas asked for RLCD_CANVAS_GUARD_EXIT
    std::optional<core::Point> pendingMove_;  // the last move not yet sent
    bool touching_ = false;    // the app has a touch's Down and not its end
    bool cancelOwed_ = false;  // the app has a touch the canvas lost
    // A reload a frame or touch asked for runs in the next frame's place, on
    // its terms (App::build): a frame that reloads each time still has one
    // budget a beat, not two.
    bool rebuildOwed_ = false;
    bool inFrameSlot_ = false;  // the rebuild in a frame's place runs
    core::Point lastTouch_;    // of the app's touch, the last event it was given or is owed

    void makeCanvas() {
        if (canvas_ != nullptr) return;
        canvas_ = std::make_unique<CanvasView>([this](TouchPhase phase, core::Point at) { canvasTouch(phase, at); },
                                               *s_->app);
        add(canvas_.get());
        navBarHidden = true;
        setNeedsLayout();
        if (s_->shown == this) startFrames();
    }
    // Frames come while the canvas is on display. The first is a timer too, not
    // a call from onAppear, which NavStack::push and pop make before they start
    // their transition: a frame may push or pop. None comes while the stack
    // moves: in a back swipe NavStack would take a push or pop as the swipe
    // given up (in a slide it would only cut the slide short).
    void startFrames() {
        if (!hidBar_) {
            sys::setStatusBarHidden(true);
            sys::setExitGuard(guardExit_);
        }
        hidBar_ = true;
        if (frames_ != 0) return;
        lastFrameMs_ = 0;
        nextFrame(0);
    }
    void stopFrames() {
        if (frames_ != 0) sys::cancel(frames_);
        frames_ = 0;
        // Up to kMaxDrawCalls and their texts in PSRAM, on each of up to kMaxDepth
        // screens: a hidden one keeps only what it shows.
        next_ = {};
        pendingMove_.reset();
        if (std::exchange(touching_, false)) cancelOwed_ = true;
        if (hidBar_) {
            sys::setStatusBarHidden(false);
            sys::setExitGuard(false);
        }
        hidBar_ = false;
    }
    bool still() const { return s_->shown == this && (nav() == nullptr || !nav()->transitioning()); }
    // A touch goes to the app whole or not at all, decided at its Down: only
    // while the canvas shows and the stack is still, as a frame does (one that
    // pushed with the finger down would get the rest of it while covered). A
    // touch the canvas loses that way ends with a Cancel before the next frame
    // it shows. Moves wait for the next frame, or the next touch, and only the
    // last is sent: a pass of the UI loop takes up to 32 samples, and each call
    // has a frame's budget.
    void canvasTouch(TouchPhase phase, core::Point at) {
        if (phase == TouchPhase::Down) {
            if (!still() || !sendCancel() || !still()) return;
            touching_ = true;
        } else if (!touching_) {
            return;
        } else if (!still()) {
            touching_ = false;
            cancelOwed_ = true;
            return;
        } else if (phase == TouchPhase::Move) {
            pendingMove_ = at;
            lastTouch_ = at;
            return;
        } else {
            if (!sendMove() || !touching_) return;  // the move navigated: stopFrames owes the Cancel
            touching_ = false;
        }
        lastTouch_ = at;
        handle(s_->app->touch(screen_, static_cast<int32_t>(phase), at.x, at.y), true);
    }
    // The Cancel owed for a touch the canvas lost, at its last point; before the
    // next frame or the next touch, whichever comes first. False when the app has stopped.
    bool sendCancel() {
        App* app = s_->app.get();
        if (app == nullptr || app->stopped()) return false;
        if (!std::exchange(cancelOwed_, false)) return true;
        auto cancel = static_cast<int32_t>(TouchPhase::Cancel);
        return handle(app->touch(screen_, cancel, lastTouch_.x, lastTouch_.y), true);
    }
    // False when the app has stopped.
    bool sendMove() {
        App* app = s_->app.get();
        if (app == nullptr || app->stopped()) return false;
        if (!pendingMove_) return true;
        core::Point at = *std::exchange(pendingMove_, std::nullopt);
        return handle(app->touch(screen_, static_cast<int32_t>(TouchPhase::Move), at.x, at.y), true);
    }
    void nextFrame(uint32_t delayMs) {
        frames_ = sys::after(delayMs, [this] {
            frames_ = 0;
            frame();
        });
    }
    void frame() {
        App* app = s_->app.get();
        if (app == nullptr || app->stopped() || canvas_ == nullptr) return;
        if (nav() != nullptr && nav()->transitioning()) return nextFrame(sys::kFrameMs);
        if (!sendCancel() || !still() || !sendMove() || !still()) return;
        uint32_t start = hal::millis();
        if (rebuildOwed_) {
            // The drawing stays; the next frame's ms counts this beat too.
            inFrameSlot_ = true;
            reload();
            inFrameSlot_ = false;
            if (app->stopped() || s_->shown != this || frames_ != 0) return;
        } else {
            auto ms = static_cast<int32_t>(lastFrameMs_ == 0 ? 0 : start - lastFrameMs_);
            lastFrameMs_ = start == 0 ? 1 : start;
            bool ok = app->frame(screen_, ms, next_);
            // A frame like the last draws nothing new: no present, and the panel may idle.
            if (next_ != canvas_->drawing) {
                std::swap(next_, canvas_->drawing);
                canvas_->invalidate();
                sys::keepActive();
            }
            if (!handle(ok, true) || s_->shown != this || frames_ != 0) return;
        }
        // On the beat the app asked for, counted from this frame's start.
        uint32_t period = sys::kFrameMs * static_cast<uint32_t>(app->frameBeats());
        uint32_t spent = hal::millis() - start;
        nextFrame(spent < period ? period - spent : 0);
    }

    void tellVisible(bool shown) {
        App* app = s_->app.get();
        if (app == nullptr || app->stopped()) return;
        handle(app->visible(screen_, shown));
    }

    ui::Row toRow(RowSpec& spec) {
        ui::Row row{.icon = spec.icon > 0 ? kRowIcons[spec.icon - 1] : nullptr,
                    .title = std::move(spec.title),
                    .subtitle = std::move(spec.subtitle),
                    .value = std::move(spec.value)};
        int32_t id = spec.id;
        switch (spec.accessory) {
        case Accessory::None:
            break;
        case Accessory::Chevron:
            row.accessory = ui::Accessory::chevron();
            break;
        case Accessory::SwitchOff:
        case Accessory::SwitchOn:
            row.accessory = ui::Accessory::toggle(spec.accessory == Accessory::SwitchOn,
                                                  [this, id](bool on) {
                                                      // An id-0 switch only shows a state: put it back.
                                                      if (id != 0) send(id, on ? 1 : 0);
                                                      else reload();
                                                  });
            return row;  // the switch is the control; the row itself does not tap
        case Accessory::Checkmark:
            row.accessory = ui::Accessory::checkmark(true);
            break;
        }
        if (id != 0) row.onTap = [this, id] { send(id, 0); };
        return row;
    }

    // The app's title, or on the root without one the app's name in the
    // current language.
    void setTitle(std::string given) {
        if (given.empty() && screen_ == 0) given = L(s_->package->nameZh.c_str(), s_->package->nameEn.c_str());
        if (given.empty() || given == title) return;
        title = std::move(given);
        invalidate();
    }

    void send(int32_t id, int32_t value) {
        App* app = s_->app.get();
        if (app == nullptr || app->stopped()) return;
        handle(app->event(screen_, id, value));
    }

    void ask(const Question& q);
};

bool AppScreen::handle(bool ok, bool framed) {
    App* app = s_->app.get();
    if (!ok) {
        quit(*s_);
        return false;
    }
    std::optional<Question> question = app->takeQuestion();
    // Reloads are merged into one rebuild at the end: each rebuild has a budget of its own.
    bool rebuild = false;
    for (const Request& r : app->takeRequests()) {
        if (app->stopped()) return false;  // a Pop's rebuild of the screen below stopped the app
        switch (r.kind) {
        case Request::Kind::Push:
            if (nav() == nullptr) break;  // not on a stack: the app is closing
            if (nav()->depth() >= kMaxDepth) {
                app->stop("more than " + std::to_string(kMaxDepth) + " screens");
                quit(*s_);
                return false;
            }
            nav()->push(std::make_unique<AppScreen>(s_, r.screen));
            break;
        case Request::Kind::Pop:
            // Popped after its transition, never inside this call.
            if (nav() != nullptr) nav()->pop();
            break;
        case Request::Kind::Reload:
            rebuild = true;
            break;
        }
    }
    if (rebuild && framed && canvas_ != nullptr) rebuildOwed_ = true;
    else if (rebuild && !app->stopped()) reload();
    if (question && !app->stopped()) ask(*question);
    return !app->stopped();
}

// Puts the question to the user; the answer goes to whichever screen is on
// display by then. Leaving the app dismisses it, which answers Cancel.
void AppScreen::ask(const Question& q) {
    struct Asked {
        std::weak_ptr<Session> session;
        int32_t tag;
        int32_t cancel;
        bool answered = false;
    };
    auto asked = std::make_shared<Asked>(Asked{s_, q.tag, q.kind == Question::Kind::Confirm ? 0 : -1});
    auto answer = [asked](int32_t choice, std::string text) {
        if (asked->answered) return;
        asked->answered = true;
        std::shared_ptr<Session> s = asked->session.lock();
        if (s == nullptr || s->app == nullptr || s->app->stopped()) return;
        bool ok = s->app->answer(asked->tag, choice, std::move(text));
        if (s->shown != nullptr) {
            s->shown->handle(ok);
        } else if (!ok) {
            quit(*s);
        } else {
            // The user has left the app (going Home answers Cancel): it may not
            // move its screens behind Home, and a new question waits for its return.
            s->app->takeRequests();
            s->waiting = s->app->takeQuestion();
        }
    };
    ui::Modal* modal = nullptr;
    switch (q.kind) {
    case Question::Kind::Confirm:
        modal = ui::Alert::show(q.title, q.message,
                                {{.label = L("取消", "Cancel"), .role = ui::AlertButton::Role::Cancel},
                                 {.label = q.text.empty() ? L("好", "OK") : q.text,
                                  .role = q.destructive ? ui::AlertButton::Role::Destructive
                                                        : ui::AlertButton::Role::Default,
                                  .action = [answer] { answer(1, {}); }}});
        break;
    case Question::Kind::Menu: {
        std::vector<ui::AlertButton> options;
        for (size_t i = 0; i < q.options.size(); ++i) {
            options.push_back({.label = q.options[i],
                               .action = [answer, i] { answer(static_cast<int32_t>(i), {}); }});
        }
        modal = ui::ActionSheet::show(q.title, std::move(options));
        break;
    }
    case Question::Kind::Input:
        // The field counts characters, the app bytes: the text is cut to its bytes.
        modal = ui::presentTextEntry({.title = q.title, .text = clampBytes(q.text, q.maxBytes), .maxLength = q.maxBytes},
                                     [answer, max = q.maxBytes](const std::string& typed) {
                                         std::string text = clampBytes(typed, max);
                                         auto length = static_cast<int32_t>(text.size());  // before the move
                                         answer(length, std::move(text));
                                     });
        break;
    }
    // Posted: an app that asks again on Cancel would otherwise recurse here.
    if (modal == nullptr) return sys::post([answer, cancel = asked->cancel] { answer(cancel, {}); });
    modal->onDismiss = [answer, asked] { answer(asked->cancel, {}); };
}

void AppScreen::fireTimer(const std::shared_ptr<Session>& s) {
    s->timerDue = false;
    if (s->app == nullptr || s->app->stopped()) return;
    if (s->shown == nullptr) {
        s->timerDue = true;  // comes when the app is back
        return;
    }
    // While the stack moves it waits, as a frame does (see startFrames).
    if (!s->shown->still()) return armTimer(s, sys::kFrameMs);
    s->shown->handle(s->app->timer());
}

void AppScreen::armTimer(const std::shared_ptr<Session>& s, uint32_t ms) {
    if (s->timer != 0) sys::cancel(s->timer);
    std::weak_ptr<Session> weak = s;
    s->timer = sys::after(ms, [weak] {
        std::shared_ptr<Session> s = weak.lock();
        if (s == nullptr) return;
        s->timer = 0;
        fireTimer(s);
    });
}

// What the app reaches beyond its screens.
Services servicesFor(const std::shared_ptr<Session>& session, uint32_t dataEpoch) {
    std::weak_ptr<Session> weak = session;
    std::string id = session->package->id;
    Services services;
    // Read when the app was opened: one opened before the store removed it
    // saves nothing more.
    services.save = [id, epoch = dataEpoch](std::vector<uint8_t> data) {
        return svc::appdata::save(id, std::move(data), epoch);
    };
    services.load = [id](std::vector<uint8_t>& out) { return svc::appdata::load(id, out); };
    services.timer = [weak](uint32_t ms) {
        std::shared_ptr<Session> s = weak.lock();
        if (s == nullptr) return;
        if (s->timer != 0) sys::cancel(s->timer);
        s->timer = 0;
        s->timerDue = false;
        if (ms != 0) AppScreen::armTimer(s, ms);
    };
    services.banner = [weak](std::string title, std::string message) {
        std::shared_ptr<Session> s = weak.lock();
        if (s == nullptr) return;
        // Always names the app, so that none can pass its banner off as the system's.
        std::string name = L(s->package->nameZh.c_str(), s->package->nameEn.c_str());
        if (!title.empty() && title != name) name += " · " + title;
        svc::notify::post({.icon = "bell_fill", .title = std::move(name), .message = std::move(message)});
    };
    services.time = [] { return svc::clock::valid() ? svc::clock::now() : 0; };
    services.utcOffset = [](int64_t utc) { return core::utcOffsetSeconds(svc::clock::zone(), utc); };
    return services;
}

}  // namespace

void registerConsole() {
    sys::console::addStateHook([](sys::console::Fields& f) { f.text("wasmError", gLastError); });
    // After a package was copied into or removed from /data/apps. Answers when
    // the read has started; `state` shows appsScanning until it is done.
    sys::console::registerCommand("rescan", [](const sys::console::Args&, sys::console::Writer& out) {
        rescanApps();
        out.line("OK");
    });
}

void openRoute(ui::NavStack& nav, const char* route) {
    std::shared_ptr<Session> s = gCurrent.lock();
    if (s == nullptr || s->root == nullptr || nav.rootScreen() != s->root || route == nullptr) return;
    for (const auto& [name, screen] : s->package->routes) {
        if (name != route) continue;
        nav.popToRoot(false);
        nav.push(std::make_unique<AppScreen>(s, screen), false);
        return;
    }
    // A route of a newer package than the one running (an update came while it
    // ran): start that one, as the assistant was offered its routes.
    const sys::AppInfo* app = sys::findApp(s->package->id.c_str());
    if (app == nullptr) return;
    for (const char* name : app->routes) {
        if (std::string_view(name) != route) continue;
        sys::post([id = s->package->id, r = std::string(route)] {
            sys::quitApp(id.c_str());
            sys::openApp(id.c_str(), r.c_str());
        });
        return;
    }
}

std::unique_ptr<ui::Screen> makeRoot(std::shared_ptr<const Package> package) {
    auto session = std::make_shared<Session>();
    session->package = package;
    auto root = std::make_unique<AppScreen>(session, 0);
    session->root = root.get();
    gCurrent = session;
    // The file is read on a worker, then compiled on hal::compute's task, whose
    // stack is in PSRAM and so must not touch the flash. A module of
    // kMaxModuleBytes took 90 ms to read on the board, a stall of the opening
    // zoom on the UI thread. The read goes ahead of the work already waiting
    // for a worker (a photo decode, a save), which the user is not watching.
    // Until both are done the root shows the app's name, and a "Loading…" row
    // once that takes a while.
    struct Compiled {
        std::vector<uint8_t> bytes;
        std::unique_ptr<App> app;
        std::string error;
    };
    auto compiled = std::make_shared<Compiled>();
    sys::after(kLoadingRowDelayMs, [weak = std::weak_ptr<Session>(session)] {
        std::shared_ptr<Session> s = weak.lock();
        if (s == nullptr || s->app != nullptr || !s->loadError.empty() || s->root == nullptr) return;
        s->slow = true;
        s->root->reload();
    });
    uint32_t launch = ++gLaunches;
    auto compile = [session, compiled, launch, dataEpoch = svc::appdata::open(package->id)] {
        sys::compute(
            [compiled, launch] {
                if (!compiled->error.empty() || gLaunches != launch) return;
                compiled->app = App::compile(std::move(compiled->bytes), compiled->error);
            },
            [session, compiled, dataEpoch] {
                // Destroyed here, on the UI thread, if the user has left meanwhile.
                std::unique_ptr<App> app = std::move(compiled->app);
                if (session->root == nullptr || gCurrent.lock() != session) return;
                // An app's level-2 imports are missing from a level-1 firmware: its
                // manifest must say so, or the store would offer it there.
                if (app != nullptr && app->importLevel() > session->package->api) {
                    compiled->error = "imports API level " + std::to_string(app->importLevel()) +
                                      " but its manifest says api " + std::to_string(session->package->api);
                    app.reset();
                }
                if (app == nullptr || !app->instantiate(compiled->error)) {
                    session->loadError = compiled->error;
                    return quit(*session);
                }
                session->app = std::move(app);
                session->app->setServices(servicesFor(session, dataEpoch));
                // A route may have pushed a screen over the root meanwhile.
                if (session->shown != nullptr) session->shown->loaded();
                if (session->root != nullptr && session->root != session->shown) session->root->reload();
            });
    };
    sys::asyncFirst(
        [compiled, launch, id = package->id, path = package->dir + "/app.wasm"] {
            if (gLaunches != launch) return;  // another app opened meanwhile
            svc::appdata::measure(id);  // in this job, so the app cannot save before it
            if (!svc::files::read(path, kMaxModuleBytes, compiled->bytes)) {
                compiled->error = "app.wasm missing or larger than " + std::to_string(kMaxModuleBytes / 1024) + " KiB";
            }
        },
        std::move(compile));
    return root;
}

}  // namespace wasm
