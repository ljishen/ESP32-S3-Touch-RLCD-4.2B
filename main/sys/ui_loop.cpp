#include "sys/ui_loop.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "sys/runtime.h"
#include "ui/animation.h"
#include "ui/sheet.h"
#include "ui/touch_dispatch.h"

namespace sys {

namespace {

// The panel stays in its fast refresh mode this long after the last activity, so
// a burst of taps does not flip modes between each.
constexpr uint32_t kIdleHysteresisMs = 400;
// More samples than the panel can produce in a frame: bounds the input loop even
// if a platform never reports "nothing new".
constexpr int kMaxSamplesPerFrame = 32;

struct Loop {
    ui::View* root = nullptr;
    ui::TouchDispatcher dispatcher;
    std::function<void(const hal::buttons::Event&)> onButton;
    bool dark = false;
    bool fast = false;  // the panel is in its Active mode
    uint32_t lastActive = 0;
    bool keepActive = false;  // keepActive() since the last frame
    FrameStats stats;
};

Loop& loop() {
    static Loop instance;
    return instance;
}

// Puts the panel in its Active mode before the frame that answers input is
// presented: in Idle that frame would show at the next refresh, up to a second later.
void markActive(Loop& l, uint32_t now) {
    l.lastActive = now;
    if (l.fast) return;
    l.fast = true;
    hal::display::setMode(hal::display::Mode::Active);
}

uint32_t microsSince(std::chrono::steady_clock::time_point start) {
    auto elapsed = std::chrono::steady_clock::now() - start;
    return static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
}

}  // namespace

void setRoot(ui::View* root) {
    loop().root = root;
    loop().dispatcher.setRoot(root);
    ui::invalidateScreen();
}

gfx::Canvas& screenCanvas() {
    static gfx::Canvas canvas(hal::kScreenWidth, hal::kScreenHeight);
    return canvas;
}

void setDarkMode(bool dark) {
    if (dark == loop().dark) return;
    loop().dark = dark;
    ui::setDimForDarkAppearance(dark);
    ui::invalidateScreen();
}

bool darkMode() {
    return loop().dark;
}

void setButtonHandler(std::function<void(const hal::buttons::Event&)> handler) {
    loop().onButton = std::move(handler);
}

void setTouchFilter(std::function<bool(const hal::touch::Sample&)> filter) {
    loop().dispatcher.preFilter = std::move(filter);
}

void cancelTouch() {
    loop().dispatcher.cancel();
}

bool touching() {
    return loop().dispatcher.touching();
}

void keepActive() {
    loop().keepActive = true;
}

bool uiActive() {
    return ui::animator::active() || loop().dispatcher.touching() || ui::screenInvalid();
}

const FrameStats& frameStats() {
    return loop().stats;
}

void resetFrameStats() {
    loop().stats = FrameStats{};
}

bool runFrame() {
    Loop& l = loop();

    bool input = false;
    hal::touch::Sample sample;
    for (int i = 0; i < kMaxSamplesPerFrame && hal::touch::read(sample); ++i) {
        l.dispatcher.feed(sample);
        input = true;
    }
    hal::buttons::Event event;
    while (hal::buttons::poll(event)) {
        if (l.onButton) l.onButton(event);
        input = true;
    }

    runPending();

    uint32_t now = hal::millis();
    ui::animator::step(now);
    if (l.root != nullptr) l.root->tickTree(now);
    // Not a redraw alone: the minute changing on StandBy may show a little late.
    bool keep = std::exchange(l.keepActive, false);
    if (input || ui::animator::active() || ui::animator::scheduled() || l.dispatcher.touching() || keep) {
        markActive(l, now);
    }

    if (!ui::screenInvalid()) return false;
    gfx::Canvas& canvas = screenCanvas();
    auto drawStart = std::chrono::steady_clock::now();
    canvas.resetState();
    canvas.clear();
    if (l.root != nullptr) {
        l.root->layoutIfNeeded();
        // Cleared before drawing: a draw that invalidates asks for the next frame.
        ui::clearScreenInvalid();
        l.root->render(canvas);
    } else {
        ui::clearScreenInvalid();
    }
    uint32_t drawUs = microsSince(drawStart);

    auto presentStart = std::chrono::steady_clock::now();
    hal::display::present(canvas.data(), l.dark);
    uint32_t presentUs = microsSince(presentStart);

    FrameStats& s = l.stats;
    ++s.frames;
    s.drawUs = drawUs;
    s.presentUs = presentUs;
    s.maxDrawUs = std::max(s.maxDrawUs, drawUs);
    s.maxPresentUs = std::max(s.maxPresentUs, presentUs);
    s.worstFrameUs = std::max(s.worstFrameUs, drawUs + presentUs);
    s.totalDrawUs += drawUs;
    s.totalPresentUs += presentUs;
    return true;
}

void run() {
    Loop& l = loop();
    markActive(l, hal::millis());
    for (;;) {
        uint32_t frameStart = hal::millis();
        bool drew = runFrame();
        uint32_t now = hal::millis();
        // A pass as long as a beat (a game whose frames and touches overrun it)
        // would find its next timer due and never block, also not in waitForUi
        // with a wake pending: the idle task would not run, and the task
        // watchdog resets the device. A tick's sleep lets it.
        if (now - frameStart >= kFrameMs) {
            hal::sleep(1);
            now = hal::millis();
        }
        if (uiActive() || drew) {
            if (uiActive()) markActive(l, now);
            // Frames on a steady beat: a wake from a service, the microphone
            // level or a post waits for the next frame instead of drawing one
            // early, which made motion uneven. Input waits at most one frame.
            // A view that redraws on every pass (a running stopwatch) is held
            // to the beat too, however often other wakes come.
            while (now - frameStart < kFrameMs) {
                hal::waitForUi(kFrameMs - (now - frameStart));
                now = hal::millis();
            }
            continue;
        }
        uint32_t idleFor = now - l.lastActive;
        uint32_t wait = std::min(nextTimerDelayMs(), ui::animator::untilDueMs(now));
        if (l.fast && idleFor >= kIdleHysteresisMs) {
            l.fast = false;
            hal::display::setMode(hal::display::Mode::Idle);
        } else if (l.fast) {
            wait = std::min(wait, kIdleHysteresisMs - idleFor);
        }
        hal::waitForUi(wait);
    }
}

}  // namespace sys
