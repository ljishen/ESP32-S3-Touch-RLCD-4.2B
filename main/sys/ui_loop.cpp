#include "sys/ui_loop.h"

#include <algorithm>
#include <chrono>

#include "sys/runtime.h"
#include "ui/animation.h"
#include "ui/sheet.h"
#include "ui/touch_dispatch.h"

namespace sys {

namespace {

constexpr uint32_t kFrameMs = 20;          // 50 Hz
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
    FrameStats stats;
};

Loop& loop() {
    static Loop instance;
    return instance;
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

ui::View* root() {
    return loop().root;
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

    hal::touch::Sample sample;
    for (int i = 0; i < kMaxSamplesPerFrame && hal::touch::read(sample); ++i) {
        l.dispatcher.feed(sample);
    }
    hal::buttons::Event event;
    while (hal::buttons::poll(event)) {
        if (l.onButton) l.onButton(event);
    }

    runPending();

    uint32_t now = hal::millis();
    ui::animator::step(now);
    if (l.root != nullptr) l.root->tickTree(now);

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
    uint32_t lastActive = hal::millis();
    bool fast = true;
    hal::display::setMode(hal::display::Mode::Active);
    for (;;) {
        uint32_t frameStart = hal::millis();
        runFrame();
        uint32_t now = hal::millis();
        if (uiActive()) {
            lastActive = now;
            if (!fast) {
                fast = true;
                hal::display::setMode(hal::display::Mode::Active);
            }
            // Sleep out the rest of the frame period; input may cut it short,
            // which only makes the next frame come sooner.
            uint32_t spent = now - frameStart;
            if (spent < kFrameMs) hal::waitForUi(kFrameMs - spent);
            continue;
        }
        uint32_t idleFor = now - lastActive;
        uint32_t wait = nextTimerDelayMs();
        if (fast && idleFor >= kIdleHysteresisMs) {
            fast = false;
            hal::display::setMode(hal::display::Mode::Idle);
        } else if (fast) {
            wait = std::min(wait, kIdleHysteresisMs - idleFor);
        }
        hal::waitForUi(wait);
    }
}

}  // namespace sys
