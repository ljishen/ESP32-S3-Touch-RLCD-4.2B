#include "sys/shell/shell.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core/l10n.h"
#include "hal/hal.h"
#include "svc/alarms.h"
#include "svc/assistant.h"
#include "svc/audio.h"
#include "svc/clock.h"
#include "svc/mcp.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "svc/sounds.h"
#include "svc/weather.h"
#include "sys/app.h"
#include "sys/shell/gestures.h"
#include "sys/shell/parts.h"
#include "sys/shell/rules.h"
#include "sys/ui_loop.h"
#include "ui/metrics.h"
#include "ui/motion.h"

namespace sys {

namespace {

namespace m = ui::metrics;
using shell::Edge;
using shell::EdgePan;

constexpr core::Rect kScreen{0, 0, m::kScreenWidth, m::kScreenHeight};
// Below this width the shrinking app is drawn as its icon: scaled further, a
// screen is only noise.
constexpr int kCardAsIconWidth = 76;
constexpr int kCardRadius = 18;
// The home swipe and the StandBy lift complete after a quarter of the screen.
constexpr float kSwipeFraction = 0.25f;
// Under the home gesture the app's card loses kCardPullShrink of its size over
// the first kCardPullPx of finger travel.
constexpr float kCardPullPx = 220.0f;
constexpr float kCardPullShrink = 0.62f;

core::Rect lerp(core::Rect a, core::Rect b, float t) {
    auto mix = [t](int from, int to) { return from + static_cast<int>(std::lround((to - from) * t)); };
    int x = mix(a.x, b.x), y = mix(a.y, b.y);
    return {x, y, mix(a.right(), b.right()) - x, mix(a.bottom(), b.bottom()) - y};
}

class Shell : public ui::View {
public:
    Shell();

    // --- sys/app.h ---
    bool open(const AppInfo& app, const char* route);
    void goHome(float speed = 0);  // the card's shrink speed at release, px of width/s
    void quit(const char* id);
    void appsChanged();
    const char* foreground() const { return !locked_ && front_ == Front::App && app_ != nullptr ? app_->id : ""; }
    ui::ModalHost& modals() { return modals_; }
    const shell::HomeLayout& homeLayout() const { return home_.homeLayout(); }
    void onHomeLayoutChanged(std::function<void()> changed) { home_.onLayoutChanged = std::move(changed); }
    void setChromeHidden(bool hidden);
    void setStatusBarHidden(bool hidden);
    void setExitGuard(bool guarded);
    void noteActivity() { lastInput_ = hal::millis(); }

    // --- shell.h ---
    void lock(float speed = 0);    // the finger's release speed upward, px/s
    void unlock(float speed = 0);  // the same
    void settleLift(float target, float speed);
    void toggleControlCenter();
    void setStandByPage(int page, int face);
    void describe(console::Fields& f);
    ui::Screen* appScreen() const { return inApp() && setup_ == nullptr && nav_ != nullptr ? nav_->top() : nullptr; }
    uint32_t lastInput() const { return lastInput_; }
    void finishSetup();
    void summon();

    bool filterTouch(const hal::touch::Sample& sample);
    void onButton(const hal::buttons::Event& event);

    void tick(uint32_t nowMs) override;

private:
    enum class Front : uint8_t { Home, App };  // what is under StandBy

    // The app's navigation stack, and the zoom between its icon and the screen.
    class AppLayer : public ui::View {
    public:
        explicit AppLayer(Shell& shell) : ui::View(kScreen), shell_(shell) {
            stage.frame = kScreen;
            add(&stage);
        }
        ui::View stage;  // parent of the app's stack; hidden while the app is drawn as a card
        void tick(uint32_t nowMs) override {
            if (stage.hidden && shell_.nav_ != nullptr) shell_.nav_->tickTree(nowMs);
        }
        void draw(gfx::Canvas& c) override {
            if (shell_.zooming_) shell_.drawCard(c);
        }

    private:
        Shell& shell_;
    };

    shell::HomeView home_;
    AppLayer appLayer_{*this};
    shell::StatusBar statusBar_;
    ui::ModalHost modals_;
    shell::HomeIndicator indicator_;
    shell::ExitHint exitHint_;
    shell::StandByView standby_;
    shell::BannerView banner_;
    shell::ControlCenter cc_;
    shell::AssistantOverlay assistant_;
    std::unique_ptr<ui::View> setup_;
    shell::RingingOverlay ringing_;

    const AppInfo* app_ = nullptr;
    std::unique_ptr<ui::NavStack> nav_;
    std::vector<std::unique_ptr<ui::View>> trash_;  // replaced stacks and views, destroyed on the next tick
    Front front_ = Front::Home;
    bool locked_ = true;       // StandBy is the scene
    bool appActive_ = false;   // the app's top screen has been told it is visible
    bool chromeHidden_ = false;
    bool statusBarHidden_ = false;  // the app's: the indicator stays
    // A game's guard on the home and back pulls: a pull while the hint shows goes
    // through, any other only shows the hint.
    bool exitGuard_ = false;
    sys::TimerId exitHintTimer_ = 0;  // while the hint shows
    bool guardHolds(Edge edge);

    // StandBy: 0 = covering the screen, 1 = lifted away above it, -1 = below it.
    ui::Animated lift_;
    bool lifting_ = false;     // the finger holds StandBy, lifting it away
    bool raising_ = false;     // the finger holds StandBy, raising it from below Home
    float raiseBase_ = 0;      // share of the screen it had risen when the finger took it
    float liftBase_ = 0;       // share of the screen it was lifted when the finger took it

    // One offscreen frame for the app while it is shown as a card, kept for the
    // life of the shell so a transition allocates nothing.
    gfx::Canvas card_{m::kScreenWidth, m::kScreenHeight};
    core::Rect cardFrom_ = kScreen;
    core::Rect cardTo_ = kScreen;
    ui::Animated cardT_;
    bool zooming_ = false;

    shell::EdgeRecognizer edges_;
    int backBase_ = 0;         // finger x when the back swipe was claimed
    ui::NavStack* backNav_ = nullptr;  // the stack that swipe is scrubbing
    TimerId longPress_ = 0;
    bool contact_ = false;
    uint32_t lastInput_ = 0;
    TimerId lockTimer_ = 0;

    uint32_t seenAlarms_ = 0;
    uint32_t seenNotify_ = 0;
    uint32_t seenAppearance_ = 0;
    int lockSeconds_ = -1;
    core::Language language_;
    bool bannerDue_ = true;

    bool atHome() const { return !locked_ && front_ == Front::Home; }
    bool inApp() const { return !locked_ && front_ == Front::App; }
    core::Rect cardRect() const { return lerp(cardFrom_, cardTo_, cardT_.value()); }
    void launch(const AppInfo& app);
    void closeApp();
    void leaveApp();
    void startZoom(core::Rect from, core::Rect to, float speed = 0);
    void drawCard(gfx::Canvas& c);
    void syncScene();
    void syncAppActive();
    ui::NavStack* backStack();
    bool canBegin(Edge edge);
    void onPan(const EdgePan& pan);
    void armAutoLock();
    void checkAutoLock();
    void applyAppearance();
    void languageChanged();
    void showNextBanner();
};

Shell* gShell = nullptr;

Shell::Shell() : ui::View(kScreen), language_(core::language()) {
    modals_.frame = kScreen;
    for (ui::View* layer : std::initializer_list<ui::View*>{&home_, &appLayer_, &statusBar_, &modals_,
                                                            &indicator_, &exitHint_, &standby_, &banner_, &cc_,
                                                            &assistant_,
                                                            &ringing_}) {
        add(layer);
    }
    modals_.makeCurrent();
    lift_.onUpdate = [this](float) { syncScene(); };
    cardT_.onFinish = [this] {
        zooming_ = false;
        syncScene();
    };
    banner_.onGone = [this] {
        bannerDue_ = true;
        syncScene();
    };
    home_.onEditingChanged = [this] {
        if (!home_.editing()) modals_.dismissAll();  // "Remove app?" asks about a badge that is gone
        syncScene();
    };
    edges_.canBegin = [this](Edge edge) { return canBegin(edge); };
    edges_.onPan = [this](const EdgePan& pan) { onPan(pan); };
    ui::setFeedbackHandler([](ui::Feedback kind) {
        svc::sounds::play(kind == ui::Feedback::Toggle ? svc::sounds::Sound::Toggle : svc::sounds::Sound::Tap);
    });

    if (!svc::settings::getBool(svc::settings::key::kSetupDone)) {
        setup_ = shell::makeSetupView();
        add(setup_.get());
        bringToFront(&ringing_);
    }
    lastInput_ = hal::millis();
    applyAppearance();
    syncScene();
}

// --- Scene ------------------------------------------------------------------------

// Derives which layers are on screen from the scene state. Cheap; called after
// every change and once per frame.
void Shell::syncScene() {
    bool lifted = lift_.value() != 0 || lifting_;  // off the screen by some way, either way
    bool covered = setup_ != nullptr || (locked_ && !lifted);
    bool appShows = front_ == Front::App && nav_ != nullptr;
    home_.setHidden(covered || (appShows && !zooming_));
    // While the app is the scene, Home is only a backdrop under its card: a tap must not reach its icons.
    home_.enabled = !appShows;
    appLayer_.hidden = covered || nav_ == nullptr || (!appShows && !zooming_);
    appLayer_.stage.hidden = zooming_;
    bool chrome = !covered && !zooming_ && !(appShows && chromeHidden_);
    // A banner takes the status bar's place: half-covered indicators at its ends are noise.
    statusBar_.hidden = !chrome || banner_.showing() || (atHome() && home_.editing()) ||
                        (appShows && statusBarHidden_);
    indicator_.hidden = !chrome;
    exitHint_.hidden = !chrome || !appShows || exitHintTimer_ == 0;
    modals_.hidden = covered;
    standby_.hidden = setup_ != nullptr || (!locked_ && std::fabs(lift_.value()) >= 1);
    // Leaving (sinking back below Home, or lifting away after an unlock), it takes no
    // new taps: they reach what is under it.
    standby_.enabled = locked_;
    svc::assistant::setAwake(!locked_);
    standby_.frame.y = -static_cast<int>(std::lround(std::clamp(lift_.value(), -1.0f, 1.0f) * m::kScreenHeight));
    invalidate();
}

// Screens start and stop their work in onAppear/onDisappear; tell the top one when
// the whole app comes and goes.
void Shell::syncAppActive() {
    bool active = inApp() && nav_ != nullptr;
    if (active == appActive_ || nav_ == nullptr) return;
    appActive_ = active;
    if (active) {
        nav_->top()->onAppear();
    } else {
        nav_->top()->onDisappear();
    }
}

void Shell::launch(const AppInfo& app) {
    closeApp();
    app_ = &app;
    nav_ = std::make_unique<ui::NavStack>(app.makeRoot());
    nav_->frame = kScreen;
    nav_->setInsets(kAppInsetTop, kAppInsetBottom);
    appLayer_.stage.add(nav_.get());
    appActive_ = true;  // the stack has told its root already
}

// Destroys the app. Deferred to the next tick: the request may come from one of
// the app's own callbacks.
void Shell::closeApp() {
    if (nav_ == nullptr) return;
    leaveApp();
    if (appActive_) nav_->top()->onDisappear();
    appActive_ = false;
    nav_->removeFromParent();
    trash_.push_back(std::move(nav_));
    app_ = nullptr;
}

// What an app loses when it stops being the foreground app.
void Shell::leaveApp() {
    modals_.dismissAll();
    chromeHidden_ = statusBarHidden_ = false;
    setExitGuard(false);
    if (nav_ != nullptr) nav_->cancelBackSwipe();
}

// The card goes the rest of the way in the share of the full zoom's time that is
// left (by its size or by how far its centre still travels, whichever is more),
// sooner when a released finger carries it (`speed`: px/s its width was changing
// toward `to`).
void Shell::startZoom(core::Rect from, core::Rect to, float speed) {
    static_assert(ui::motion::kAppOpenCurve == ui::Curve::EaseOut, "easeOutMs assumes it");
    cardFrom_ = from;
    cardTo_ = to;
    zooming_ = true;
    cardT_.set(0);
    auto travel = [](core::Rect a, core::Rect b) {
        return std::hypot(static_cast<float>(b.midX() - a.midX()), static_cast<float>(b.midY() - a.midY()));
    };
    auto distance = static_cast<float>(std::abs(to.w - from.w));
    float fullTravel = app_ != nullptr ? travel(kScreen, home_.iconRect(*app_)) : 0;
    float share = std::max(distance / (m::kScreenWidth - m::kAppIconSize),
                           fullTravel > 1 ? travel(from, to) / fullTravel : 1.0f);
    auto ms = static_cast<uint32_t>(ui::motion::kAppOpenMs * std::min(1.0f, share));
    cardT_.animateTo(1, ui::motion::kAppOpenCurve, ui::easeOutMs(distance, speed, ui::motion::kSettleMinMs, ms));
    syncScene();
}

bool Shell::open(const AppInfo& app, const char* route) {
    if (setup_ != nullptr) return false;
    cc_.close();
    home_.endEditing();
    bool fromHome = atHome();
    core::Rect from = zooming_ ? cardRect() : home_.iconRect(app);
    if (app_ != &app) launch(app);
    front_ = Front::App;
    if (locked_) {
        unlock();
    } else if (fromHome) {
        startZoom(from, kScreen);
    }
    syncAppActive();
    syncScene();
    if (route != nullptr && *route != '\0' && app.openRoute != nullptr) {
        // A sheet or an alert belongs to the page the route is about to replace.
        modals_.dismissAll();
        app.openRoute(*nav_, route);
    }
    return true;
}

void Shell::goHome(float speed) {
    if (setup_ != nullptr) return;
    cc_.close();
    bool fromApp = inApp() && nav_ != nullptr;
    core::Rect from = zooming_ ? cardRect() : kScreen;
    if (front_ == Front::App) leaveApp();
    front_ = Front::Home;
    if (locked_) {
        unlock();
    } else if (fromApp) {
        startZoom(from, home_.iconRect(*app_), speed);
    }
    syncAppActive();
    syncScene();
}

void Shell::quit(const char* id) {
    if (app_ == nullptr || std::strcmp(app_->id, id) != 0) return;
    if (front_ == Front::App) {
        if (locked_) front_ = Front::Home;
        else goHome();
    }
    closeApp();
    syncScene();
}

// The app table was rebuilt (an app installed, updated or removed): the old rows
// are still alive. The open or suspended app is found again by id, or quit when
// it is gone; an updated one keeps running on its old package until it closes.
void Shell::appsChanged() {
    home_.reload();  // first: an app that is gone zooms home to the middle, not to its old place
    if (app_ != nullptr) {
        if (const AppInfo* now = findApp(app_->id)) {
            app_ = now;
        } else {
            quit(app_->id);
        }
    }
    syncScene();
}

// StandBy rises from wherever it is below the screen (a pull at Home, or an
// unlock while it was still rising, left it there); otherwise it comes down from above.
void Shell::lock(float speed) {
    if (locked_ || setup_ != nullptr) return;
    locked_ = true;
    lifting_ = false;
    home_.endEditing();
    if (!raising_ && lift_.value() <= -1) lift_.set(1);
    raising_ = false;
    cc_.close();
    standby_.hidden = false;
    standby_.wake();
    settleLift(0, speed);
    syncAppActive();
    syncScene();
}

void Shell::unlock(float speed) {
    locked_ = false;
    lifting_ = false;
    lastInput_ = hal::millis();
    // Still rising from below Home, it goes back down the way it came.
    settleLift(lift_.value() < 0 ? -1 : 1, speed);
    armAutoLock();
    syncAppActive();
    syncScene();
}

// StandBy goes the rest of the way in the share of the full lift's time that is
// left, sooner when a flick carries it.
void Shell::settleLift(float target, float speed) {
    static_assert(ui::motion::kAppOpenCurve == ui::Curve::EaseOut, "easeOutMs assumes it");
    float remaining = std::fabs(target - std::clamp(lift_.value(), -1.0f, 1.0f));
    auto ms = static_cast<uint32_t>(ui::motion::kAppOpenMs * remaining);
    lift_.animateTo(target, ui::motion::kAppOpenCurve,
                    ui::easeOutMs(remaining * m::kScreenHeight, speed, ui::motion::kSettleMinMs, ms));
}

void Shell::setChromeHidden(bool hidden) {
    chromeHidden_ = hidden;
    syncScene();
}

void Shell::setStatusBarHidden(bool hidden) {
    statusBarHidden_ = hidden;
    syncScene();
}

void Shell::setExitGuard(bool guarded) {
    exitGuard_ = guarded;
    if (!guarded && exitHintTimer_ != 0) {
        sys::cancel(exitHintTimer_);
        exitHintTimer_ = 0;
    }
    syncScene();
}

// True when a guarded game keeps this pull: the first shows the hint, and a
// second from the same edge while it shows goes through. A pull from the
// other edge is a first one for that edge: one stray swipe back must not let
// a stray swipe up go Home.
bool Shell::guardHolds(Edge edge) {
    if (!exitGuard_ || !inApp() || (edge != Edge::Bottom && edge != Edge::Left)) return false;
    // At the app's root there is nothing to go back to: no hint for that.
    if (edge == Edge::Left && (backStack() == nullptr || backStack()->depth() < 2)) return false;
    bool back = edge == Edge::Left;
    if (exitHintTimer_ != 0) {
        sys::cancel(exitHintTimer_);
        exitHintTimer_ = 0;
        if (exitHint_.back == back) {
            syncScene();
            return false;
        }
    }
    exitHint_.back = back;
    exitHintTimer_ = sys::after(kExitHintMs, [this] {
        exitHintTimer_ = 0;
        syncScene();
    });
    syncScene();
    return true;
}

void Shell::finishSetup() {
    if (setup_ == nullptr) return;
    svc::settings::setBool(svc::settings::key::kSetupDone, true);
    setup_->removeFromParent();
    trash_.push_back(std::move(setup_));
    modals_.makeCurrent();
    front_ = Front::Home;
    locked_ = false;
    lift_.set(1);
    lastInput_ = hal::millis();
    armAutoLock();
    syncScene();
}

void Shell::summon() {
    if (setup_ != nullptr || ringing_.active()) return;
    cc_.close();
    svc::assistant::summon();
    assistant_.summoned();
}

void Shell::toggleControlCenter() {
    if (cc_.isOpen()) {
        cc_.close();
    } else if (setup_ == nullptr && !ringing_.active()) {
        cc_.open();
    }
}

void Shell::setStandByPage(int page, int face) {
    standby_.setPage(page, false);
    if (face >= 0) standby_.setFace(face, false);
    standby_.wake();
}

// The app as a card: Home (already drawn) recedes under a dim that deepens as the
// card grows, and the app's live frame is scaled into the card's rectangle.
void Shell::drawCard(gfx::Canvas& c) {
    core::Rect card = cardRect();
    float size = std::clamp(static_cast<float>(card.w - m::kAppIconSize) / (m::kScreenWidth - m::kAppIconSize), 0.0f, 1.0f);
    int dim = static_cast<int>(std::lround(size * m::kBackdropTone));
    statusBar_.hidden = false;
    if (!banner_.showing()) statusBar_.render(c);
    ui::drawDim(c, bounds(), dim);
    if (card.w <= kCardAsIconWidth || nav_ == nullptr) {
        if (app_ != nullptr) drawAppIcon(c, card, *app_);
    } else {
        card_.resetState();
        card_.clear();
        nav_->render(card_);
        if (!chromeHidden_ && !statusBarHidden_ && !banner_.showing()) statusBar_.render(card_);
        c.blitScaled(card_, kScreen, card);
        int radius = static_cast<int>(std::lround((1 - size) * kCardRadius));
        // Round the card: its corners take the tone of the dimmed paper around it
        // (in dark appearance the dim leaves paper as it is).
        shell::maskCorners(c, card, radius, sys::darkMode() ? gfx::kPaper : gfx::Paint::tone(dim));
        c.strokeRoundRect(card, radius);
    }
    statusBar_.hidden = true;
}

// --- Input ------------------------------------------------------------------------

// The stack a swipe from the left edge goes back in, or null when there is none to
// go back in now.
ui::NavStack* Shell::backStack() {
    if (setup_ != nullptr) return shell::setupBackStack(*setup_);
    bool free = inApp() && !zooming_ && modals_.count() == 0;
    return free ? nav_.get() : nullptr;
}

bool Shell::canBegin(Edge edge) {
    if (ringing_.active() || cc_.isOpen()) return false;
    if (assistant_.visible()) {
        // The home swipe sends the assistant away and does nothing more.
        if (edge == Edge::Bottom) assistant_.dismiss();
        return false;
    }
    if (setup_ != nullptr && edge != Edge::Left) return false;
    if (guardHolds(edge)) return false;
    switch (edge) {
        case Edge::Bottom:
            if (locked_) {
                // Caught springing back or coming down, it goes on from where it is.
                lifting_ = true;
                lift_.stop();
                liftBase_ = std::clamp(lift_.value(), 0.0f, 1.0f);
            } else if (atHome() && home_.editing()) {
                // The home gesture ends editing, and does no more.
                home_.endEditing();
                return false;
            } else if (atHome()) {
                // Caught sinking, it goes on from where it is; still lifting away
                // after an unlock, it is gone and a new one rises.
                raising_ = true;
                lift_.stop();
                if (lift_.value() > 0) lift_.set(1);
                raiseBase_ = lift_.value() < 0 ? lift_.value() + 1 : 0;
            }
            return true;
        case Edge::Left:
            backNav_ = backStack();
            return backNav_ != nullptr && backNav_->beginBackSwipe();
        case Edge::TopRight: return true;
        case Edge::None: break;
    }
    return false;
}

void Shell::onPan(const EdgePan& pan) {
    bool end = pan.phase == EdgePan::Phase::End;
    int dx = pan.delta().x, dy = pan.delta().y;
    switch (pan.edge) {
        case Edge::Left:
            if (pan.phase == EdgePan::Phase::Begin) backBase_ = pan.pos.x;
            // The stack may have gone meanwhile (the app was closed under the finger).
            if (backNav_ == nullptr || backNav_ != backStack()) break;
            if (end) {
                backNav_->endBackSwipe(pan.vx);
            } else {
                backNav_->updateBackSwipe(pan.pos.x - backBase_);
            }
            break;
        case Edge::TopRight:
            if (end) {
                cc_.endPull(pan.vy);
            } else {
                cc_.pull(dy);
            }
            break;
        case Edge::Bottom: {
            bool completes = shell::panCompletes(static_cast<float>(-dy), -pan.vy, m::kScreenHeight, kSwipeFraction);
            if (lifting_) {
                // StandBy follows the finger up and off the screen.
                float lifted = liftBase_ - dy / static_cast<float>(m::kScreenHeight);
                if (!end) {
                    lift_.set(std::clamp(lifted, 0.0f, 1.0f));
                } else if (shell::panCompletes(lifted * m::kScreenHeight, -pan.vy, m::kScreenHeight, kSwipeFraction)) {
                    unlock(-pan.vy);
                } else {
                    lifting_ = false;
                    settleLift(0, pan.vy);
                }
            } else if (raising_) {
                // StandBy rises from below under the finger; let go to stay on it. It
                // goes on if an app opens meanwhile (the assistant): it covers the app.
                float risen = raiseBase_ - dy / static_cast<float>(m::kScreenHeight);
                if (!end) {
                    lift_.set(std::clamp(risen, 0.0f, 1.0f) - 1.0f);
                } else if (shell::panCompletes(risen * m::kScreenHeight, -pan.vy, m::kScreenHeight, kSwipeFraction)) {
                    lock(-pan.vy);
                } else {
                    raising_ = false;
                    settleLift(-1, pan.vy);
                }
            } else if (inApp() && nav_ != nullptr) {
                // The app shrinks to a card under the finger; let go to send it Home.
                float pull = std::clamp(-dy / kCardPullPx, 0.0f, 1.0f);
                float scale = 1.0f - kCardPullShrink * pull;
                int w = static_cast<int>(std::lround(m::kScreenWidth * scale));
                int h = static_cast<int>(std::lround(m::kScreenHeight * scale));
                int cx = m::kScreenWidth / 2 + static_cast<int>(std::lround(dx * 0.6f));
                int bottom = std::min(m::kScreenHeight, m::kScreenHeight + dy / 2 + static_cast<int>(pull * 20));
                cardFrom_ = cardTo_ = {cx - w / 2, bottom - h, w, h};
                cardT_.set(0);
                zooming_ = true;
                // How fast the finger was shrinking the card, while it still could.
                float shrink = pull < 1 ? -pan.vy * m::kScreenWidth * kCardPullShrink / kCardPullPx : 0;
                if (!end) {
                    syncScene();
                } else if (completes) {
                    goHome(shrink);
                } else {
                    startZoom(cardFrom_, kScreen, -shrink);
                }
            }
            break;
        }
        case Edge::None: break;
    }
}

bool Shell::filterTouch(const hal::touch::Sample& s) {
    lastInput_ = s.timeMs;
    // The ringing overlay takes every touch; no gesture may go around it.
    if (ringing_.active() && !contact_) return false;
    bool first = s.down && !contact_;
    contact_ = s.down;
    bool consumed = edges_.feed(s);

    // A finger resting on the home indicator summons the assistant.
    bool resting = s.down && edges_.candidate() == Edge::Bottom;
    if (first && resting && !indicator_.hidden && shell::HomeIndicator::pressRect().contains({s.x, s.y})) {
        longPress_ = sys::after(ui::motion::kLongPressMs, [this] {
            longPress_ = 0;
            if (edges_.candidate() != Edge::Bottom) return;
            edges_.abandon();
            sys::cancelTouch();
            summon();
        });
    } else if (!resting && longPress_ != 0) {
        sys::cancel(longPress_);
        longPress_ = 0;
    }
    return consumed;
}

void Shell::onButton(const hal::buttons::Event& event) {
    using hal::buttons::Action;
    using hal::buttons::Button;
    lastInput_ = hal::millis();
    if (ringing_.active()) {
        // Like a bedside clock: the side button buys nine more minutes, Home ends it.
        if (event.button == Button::Side && svc::alarms::ringing().canSnooze) {
            svc::alarms::snooze();
        } else {
            svc::alarms::stopRinging();
        }
        return;
    }
    if (setup_ != nullptr) return;
    // The scene is about to change under a finger: what it was doing ends here,
    // as a gesture thrown back or a press let go, not on the scene that comes.
    edges_.cancel();
    sys::cancelTouch();
    if (event.action == Action::LongPress) {
        if (event.button == Button::Side) summon();
        return;
    }
    if (event.button == Button::Side) {
        // Back to where the user was: the app or Home under StandBy.
        if (locked_) {
            unlock();
        } else {
            lock();
        }
        return;
    }
    if (assistant_.visible()) {
        assistant_.dismiss();
    } else if (cc_.isOpen()) {
        cc_.close();
    } else if (atHome() && home_.editing()) {
        home_.endEditing();
    } else if (atHome()) {
        lock();
    } else {
        goHome();
    }
}

// --- Housekeeping -------------------------------------------------------------------

void Shell::armAutoLock() {
    sys::cancel(lockTimer_);
    lockTimer_ = 0;
    int seconds = svc::settings::getInt(svc::settings::key::kAutoLockSec);
    if (seconds <= 0 || locked_ || setup_ != nullptr) return;
    uint32_t idle = hal::millis() - lastInput_;
    uint32_t limit = static_cast<uint32_t>(seconds) * 1000u;
    // Blocked by something (a finger, a conversation): look again in a second.
    lockTimer_ = sys::after(idle < limit ? limit - idle : 1000, [this] { checkAutoLock(); });
}

void Shell::checkAutoLock() {
    shell::LockInputs in;
    in.autoLockSeconds = svc::settings::getInt(svc::settings::key::kAutoLockSec);
    in.idleMs = hal::millis() - lastInput_;
    in.touching = sys::touching();
    in.ringing = ringing_.active();
    in.assistant = assistant_.visible();
    in.setup = setup_ != nullptr;
    in.standby = locked_;
    if (shell::shouldAutoLock(in)) lock();
    armAutoLock();
}

void Shell::applyAppearance() {
    auto weather = svc::weather::snapshot();
    sys::setDarkMode(shell::resolveDark(svc::settings::getInt(svc::settings::key::kAppearance), weather.hasData,
                                        svc::weather::isDaylightNow(), svc::clock::local().hour));
}

// Screens hold their strings: an app that is not on screen is closed and starts
// fresh next time; the one on screen is rebuilt, and led back to where it was if
// it can say where that is. An app whose screens follow the language is kept.
void Shell::languageChanged() {
    const AppInfo* app = app_;
    if (app != nullptr && !app->followsLanguage) {
        bool visible = inApp();
        std::string route = visible && app->route != nullptr && app->openRoute != nullptr ? app->route(*nav_) : "";
        closeApp();
        if (visible) {
            launch(*app);
            if (!route.empty()) app->openRoute(*nav_, route.c_str());
        } else {
            front_ = Front::Home;
        }
    }
    syncScene();
}

void Shell::showNextBanner() {
    if (banner_.showing() || setup_ != nullptr || ringing_.active()) return;
    bannerDue_ = false;
    svc::notify::Banner next;
    while (svc::notify::popBanner(next)) {
        // Do Not Disturb drops what is not critical: it does not come back later.
        if (svc::notify::quietNow() && !next.critical) continue;
        banner_.show(std::move(next));
        syncScene();
        return;
    }
}

void Shell::tick(uint32_t) {
    trash_.clear();

    if (uint32_t seen = svc::alarms::version(); seen != seenAlarms_) {
        seenAlarms_ = seen;
        auto ringing = svc::alarms::ringing();
        bool was = ringing_.active();
        if (ringing.active || was) ringing_.update(ringing);
        if (ringing.active && !was) {
            // Whatever was being touched is under the overlay now.
            cc_.close();
            sys::cancelTouch();
        } else if (was && !ringing.active) {
            lastInput_ = hal::millis();
            bannerDue_ = true;
        }
    }
    if (assistant_.hidden) assistant_.follow();
    if (assistant_.visible()) lastInput_ = hal::millis();  // talking is using: auto-lock counts from its end
    if (uint32_t seen = svc::notify::version(); seen != seenNotify_ || bannerDue_) {
        seenNotify_ = seen;
        showNextBanner();
    }
    uint32_t settings = svc::settings::version();
    if (uint32_t seen = settings + svc::weather::version() + svc::clock::minuteTick(); seen != seenAppearance_) {
        seenAppearance_ = seen;
        applyAppearance();
    }
    if (int seconds = svc::settings::getInt(svc::settings::key::kAutoLockSec); seconds != lockSeconds_) {
        lockSeconds_ = seconds;
        armAutoLock();
    }
    if (core::Language language = core::language(); language != language_) {
        language_ = language;
        invalidate();
        // Not from inside the Settings screen that made the change.
        sys::post([this] { languageChanged(); });
    }
}

void Shell::describe(console::Fields& f) {
    const char* scene = setup_ != nullptr ? "setup" : locked_ ? "standby" : front_ == Front::App ? "app" : "home";
    f.text("scene", scene);
    f.text("app", foreground());
    std::string screen;
    long long depth = 0;
    if (setup_ != nullptr) {
        screen = shell::setupPageTitle(*setup_);
    } else if (inApp() && nav_ != nullptr) {
        screen = nav_->top()->title;
        depth = static_cast<long long>(nav_->depth());
    }
    f.text("screen", screen);
    f.number("depth", depth);
    const char* overlay = ringing_.active()      ? "ringing"
                          : assistant_.visible() ? "assistant"
                          : cc_.isOpen()         ? "cc"
                          : banner_.showing()    ? "banner"
                          : modals_.count() > 0  ? "modal"
                                                 : "none";
    f.text("overlay", overlay);
    f.number("ccOpen", std::lround(cc_.openness() * 100));  // percent
    f.text("suspended", !inApp() && app_ != nullptr ? app_->id : "");
    f.number("standbyPage", standby_.page());
    f.number("standbyFace", standby_.face());
    f.flag("standbyDots", standby_.dotsVisible());
    f.flag("standbyShown", !standby_.hidden);
    f.number("homePage", home_.page());
    f.number("homePages", home_.pageCount());  // grid pages; All Apps comes after them
    f.flag("homeAllApps", home_.showsAllApps());
    f.flag("homeEditing", home_.editing());
    f.number("standbyTop", standby_.frame.y);  // 0 covering, below 0 lifted away, above 0 rising from below
    f.text("standbyStatus", standby_.model().statusIcon);
    f.flag("statusBar", !statusBar_.hidden);
    f.flag("homeIndicator", !indicator_.hidden);
    f.flag("exitHint", !exitHint_.hidden);
    f.text("pill", statusBar_.pillIcon());
    auto player = svc::audio::snapshot();
    f.flag("playing", player.state == svc::audio::PlayState::Playing || player.state == svc::audio::PlayState::Loading);
    f.number("track", player.index);
    f.flag("transitioning", zooming_ || lift_.running() || (nav_ != nullptr && nav_->transitioning()));
}

}  // namespace

// --- sys/app.h ----------------------------------------------------------------------

bool openApp(const char* id, const char* route) {
    const AppInfo* app = findApp(id);
    return gShell != nullptr && app != nullptr && gShell->open(*app, route);
}

const char* foregroundApp() {
    return gShell != nullptr ? gShell->foreground() : "";
}

void quitApp(const char* id) {
    if (gShell != nullptr) gShell->quit(id);
}

ui::ModalHost& modals() {
    // Before boot there is nothing to present on; a host that is in no tree shows nothing.
    static ui::ModalHost detached;
    return gShell != nullptr ? gShell->modals() : detached;
}

void setChromeHidden(bool hidden) {
    if (gShell != nullptr) gShell->setChromeHidden(hidden);
}

void setStatusBarHidden(bool hidden) {
    if (gShell != nullptr) gShell->setStatusBarHidden(hidden);
}

void setExitGuard(bool guarded) {
    if (gShell != nullptr) gShell->setExitGuard(guarded);
}

void noteUserActivity() {
    if (gShell != nullptr) gShell->noteActivity();
}

namespace shell {

namespace {

// The assistant's self.screen.open tool, over the apps in the table: every
// built-in one, and the installed ones first on Home up to a bound.
void offerScreens() {
    std::vector<std::string> installed;
    for (const AppInfo& app : apps()) {
        if (std::strchr(app.id, '.') != nullptr) installed.emplace_back(app.id);
    }
    const std::vector<std::string> listed = shell::installedForAssistant(gShell->homeLayout(), installed);
    std::vector<svc::mcp::App> offered;
    for (const AppInfo& app : apps()) {
        if (std::strchr(app.id, '.') != nullptr) continue;  // below, in Home's order
        offered.push_back({app.id, shell::assistantAppName(app.nameZh, app.nameEn),
                           std::vector<std::string>(app.routes.begin(), app.routes.end())});
    }
    size_t routesLeft = shell::kMaxAssistantInstalledRoutes;
    for (const std::string& id : listed) {
        const AppInfo* app = findApp(id.c_str());
        if (app == nullptr) continue;
        size_t take = std::min(routesLeft, app->routes.size());
        routesLeft -= take;
        offered.push_back({app->id, shell::assistantAppName(app->nameZh, app->nameEn),
                           std::vector<std::string>(app->routes.begin(), app->routes.begin() + take)});
    }
    svc::mcp::addScreenTool(std::move(offered), installed.size() - listed.size(),
                            [](const std::string& app, const std::string& route) {
        if (app.empty()) gShell->goHome();
        else if (app == "standby") gShell->lock();
        else openApp(app.c_str(), route.c_str());
    });
}

}  // namespace

void create() {
    // On the heap, so the board puts its 4 KB in PSRAM rather than internal RAM.
    static Shell& instance = *new Shell;
    gShell = &instance;
    sys::setRoot(&instance);
    sys::setTouchFilter([](const hal::touch::Sample& sample) { return gShell->filterTouch(sample); });
    sys::setButtonHandler([](const hal::buttons::Event& event) { gShell->onButton(event); });
    offerScreens();
    // The assistant lists installed apps in Home's order.
    instance.onHomeLayoutChanged(offerScreens);
    sys::onAppsChanged([] {
        gShell->appsChanged();
        offerScreens();
    });
}

void showStandBy() {
    gShell->lock();
}

void showHome() {
    gShell->goHome();
}

void toggleControlCenter() {
    gShell->toggleControlCenter();
}

void setStandByPage(int page, int face) {
    gShell->setStandByPage(page, face);
}

void describe(console::Fields& fields) {
    gShell->describe(fields);
}

ui::Screen* appScreen() {
    return gShell != nullptr ? gShell->appScreen() : nullptr;
}

uint32_t lastInputMs() {
    // StandBy asks while the shell is being built (it may open on the analog face),
    // before gShell is set: the shell starts counting from its creation.
    return gShell != nullptr ? gShell->lastInput() : hal::millis();
}

void finishSetup() {
    gShell->finishSetup();
}

void summonAssistant() {
    gShell->summon();
}

}  // namespace shell

}  // namespace sys
