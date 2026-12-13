// The assistant: a plate that rises over whatever is on screen while a
// conversation runs, or when the user summons an assistant that is not ready.
#include <algorithm>
#include <cmath>

#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "sys/shell/parts.h"
#include "ui/controls/draw_util.h"
#include "ui/metrics.h"
#include "ui/motion.h"

namespace sys::shell {

namespace {

namespace m = ui::metrics;
namespace type = gfx::type;
using State = svc::assistant::State;

constexpr int kPlateHeight = 142;
// Close enough to the edge that the plate and its halo cover the home indicator.
constexpr int kPlateInset = 6;
constexpr int kPlateRadius = 22;
constexpr int kPad = 16;
constexpr int kWaveHeight = 28;
constexpr int kBarPitch = 6;
constexpr int kReplyLines = 3;
constexpr uint32_t kWaveMs = 50;  // 20 frames a second
// A plate that only reports a failure leaves by itself: nobody may be there to tap it away.
constexpr uint32_t kNoticeMs = 6000;

bool conversing(State state) {
    return state == State::Connecting || state == State::Listening || state == State::Thinking ||
           state == State::Speaking;
}

const char* caption(State state) {
    switch (state) {
        case State::Connecting: return L("正在连接…", "Connecting…");
        case State::Listening: return L("正在聆听", "Listening");
        case State::Thinking: return L("正在思考", "Thinking");
        case State::Speaking: return L("正在回答", "Speaking");
        case State::Activating: return L("正在准备…", "Getting Ready…");
        case State::NeedsNetwork: return L("需要连接网络", "No Network Connection");
        case State::NeedsBinding: return L("绑定设备", "Link This Device");
        case State::Error: return L("出了点问题", "Something Went Wrong");
        case State::Off: case State::Idle: break;
    }
    return "";
}

}  // namespace

AssistantOverlay::~AssistantOverlay() {
    sys::cancel(leave_);
}

AssistantOverlay::AssistantOverlay() : ui::View({0, 0, m::kScreenWidth, m::kScreenHeight}) {
    hidden = true;
    rise_.onFinish = [this] {
        if (!shown_) hidden = true;
    };
}

core::Rect AssistantOverlay::plateRect() const {
    int travel = kPlateHeight + kPlateInset + 2;
    int y = frame.h - kPlateInset - kPlateHeight + static_cast<int>(std::lround((1 - rise_.value()) * travel));
    return {kPlateInset, y, frame.w - 2 * kPlateInset, kPlateHeight};
}

void AssistantOverlay::summoned() {
    summoned_ = true;
    seen_ = svc::assistant::version();
    sync();
}

void AssistantOverlay::dismiss() {
    summoned_ = false;
    svc::assistant::dismiss();
    seen_ = svc::assistant::version();
    sync();
}

void AssistantOverlay::sync() {
    snap_ = svc::assistant::snapshot();
    bool ready = snap_.state == State::Idle || snap_.state == State::Off;
    if (ready) summoned_ = false;
    bool show = conversing(snap_.state) || (summoned_ && !ready);
    if (show != shown_) {
        shown_ = show;
        if (show) {
            hidden = false;
            std::fill(std::begin(bars_), std::end(bars_), 0.0f);
            rise_.springTo(1, {ui::motion::kSheetSpring.response, ui::motion::kSheetSpring.damping, 0.002f});
        } else {
            rise_.animateTo(0, ui::Curve::EaseIn, 200);
        }
    }
    if (shown_ && conversing(snap_.state)) {
        if (!wave_.running()) wave_.start(kWaveMs, [this] { stepWave(); });
    } else {
        wave_.stop();
    }
    bool notice = shown_ && (snap_.state == State::Error || snap_.state == State::NeedsNetwork);
    if (!notice) {
        sys::cancel(leave_);
        leave_ = 0;
    } else if (leave_ == 0) {
        leave_ = sys::after(kNoticeMs, [this] {
            leave_ = 0;
            dismiss();
        });
    }
    // Hidden, it shows none of it: a change of the service's state while no one
    // talks to it (switched off, Wi-Fi gone, a binding check) must not draw a frame.
    if (!hidden) invalidate();
}

void AssistantOverlay::stepWave() {
    State state = snap_.state;
    ++phase_;
    if (state == State::Listening || state == State::Speaking) {
        // A scrolling history of the level, newest at the right.
        std::copy(std::begin(bars_) + 1, std::end(bars_), std::begin(bars_));
        bars_[kBars - 1] = std::clamp(svc::assistant::snapshot().level, 0.0f, 1.0f);
    } else {
        // Nothing to measure: a slow ripple shows that work is going on.
        for (int i = 0; i < kBars; ++i) bars_[i] = 0.18f + 0.14f * std::sin(phase_ * 0.35f - i * 0.6f);
    }
    invalidate();
}

void AssistantOverlay::follow() {
    if (uint32_t seen = svc::assistant::version(); seen != seen_) {
        seen_ = seen;
        sync();
    }
}

void AssistantOverlay::tick(uint32_t) {
    follow();
}

void AssistantOverlay::draw(gfx::Canvas& c) {
    core::Rect plate = plateRect();
    c.fillRoundRect(plate.inset(-2), kPlateRadius + 2, gfx::kPaper);
    c.strokeRoundRect(plate, kPlateRadius);
    core::Rect inner = plate.inset(kPad, 0);
    const char* state = caption(snap_.state);

    if (conversing(snap_.state)) {
        // Waveform at the left, the state at the right, the words below.
        int mid = plate.y + 14 + kWaveHeight / 2;
        for (int i = 0; i < kBars; ++i) {
            float half = 1.5f + bars_[i] * (kWaveHeight / 2.0f - 1.5f);
            float x = inner.x + 1.5f + i * kBarPitch;
            c.line(x, mid - half + 1.5f, x, mid + half - 1.5f, gfx::kInk, 3);
        }
        ui::draw::text(c, {inner.x + kBars * kBarPitch + 8, plate.y + 14, inner.w - kBars * kBarPitch - 8, kWaveHeight},
                       state, type::caption, gfx::Align::Right);
        ui::draw::text(c, {inner.x, plate.y + 48, inner.w, 18}, snap_.userText, type::footnote);
        // The newest lines of the reply: a long answer scrolls up as it is spoken.
        core::Rect box{inner.x, plate.y + 70, inner.w, kReplyLines * type::body.lineHeight};
        int height = gfx::Canvas::measureTextBox(box.w, snap_.replyText, type::body);
        c.save();
        c.clip(box);
        c.drawTextBox({box.x, box.y + std::min(0, box.h - height), box.w, std::max(height, box.h)}, snap_.replyText,
                      type::body, gfx::Align::Left, gfx::kInk, 0, false);
        c.restore();
        return;
    }

    auto centred = [&](std::string_view text, const gfx::Font& font, int y, int lines = 1) {
        c.drawTextBox({inner.x, plate.y + y, inner.w, lines * font.lineHeight}, text, font, gfx::Align::Center,
                      gfx::kInk, lines, false);
    };
    if (snap_.state == State::NeedsBinding) {
        centred(state, type::headline, 16);
        // The code, spaced out so it can be read across the room and typed digit by digit.
        std::string spaced;
        for (char digit : snap_.code) {
            if (!spaced.empty()) spaced += ' ';
            spaced += digit;
        }
        centred(spaced, type::largeTitle, 44);
        std::string_view message = snap_.message.empty()
                                       ? L("在小智控制台 xiaozhi.me 添加设备并输入此验证码", "Add a device at xiaozhi.me and enter this code")
                                       : std::string_view(snap_.message);
        centred(message, type::footnote, 88, 2);
        return;
    }
    const gfx::Bitmap& icon = snap_.state == State::NeedsNetwork ? gfx::icon::wifi_24
                              : snap_.state == State::Error      ? gfx::icon::exclamationmark_triangle_fill_20
                                                                 : gfx::icon::sparkles_24;
    c.drawBitmap(icon, plate.midX() - icon.width / 2, plate.y + 26 + (24 - icon.height) / 2);
    centred(state, type::headline, 60);
    std::string_view message = snap_.state == State::NeedsNetwork
                                   ? L("连接无线局域网后即可使用语音助手", "Join a Wi-Fi network to use the assistant")
                                   : std::string_view(snap_.message);
    centred(message, type::footnote, 86, 2);
}

void AssistantOverlay::touch(const ui::TouchEvent& e) {
    using Phase = ui::TouchEvent::Phase;
    core::Rect plate = plateRect();
    // Tap outside the plate, or push the plate down.
    bool pushedDown = plate.contains(e.start) && e.delta().y > 24;
    bool tappedOutside = e.phase == Phase::Up && !plate.contains(e.start) && !plate.contains(e.pos);
    if (shown_ && (pushedDown || tappedOutside)) dismiss();
}

}  // namespace sys::shell
