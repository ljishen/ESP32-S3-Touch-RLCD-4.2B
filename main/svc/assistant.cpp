#include "svc/assistant.h"

#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "core/l10n.h"
#include "hal/audio.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "hal/net.h"
#include "hal/storage.h"
#include "svc/alarms.h"
#include "svc/assistant_protocol.h"
#include "svc/audio.h"
#include "svc/battery.h"
#include "svc/mcp.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "svc/sounds.h"
#include "sys/runtime.h"

namespace svc::assistant {
namespace {

namespace key = svc::settings::key;
using protocol::Activation;

constexpr const char* kStore = "xiaozhi";  // same keys as earlier firmware, so a bound device stays bound
constexpr uint32_t kNetTimeoutMs = 12000;
constexpr uint32_t kActivationMs = 2 * kNetTimeoutMs;  // the request, and one ordinary transfer ahead of it
constexpr uint32_t kStepMs = 20;
constexpr uint32_t kReceiveMs = 10;
constexpr uint32_t kHousekeepingMs = 1000;
constexpr uint32_t kWakePollMs = 100;
constexpr uint32_t kBindingPollMs = 10000;
constexpr uint32_t kRetryMs = 15000;
constexpr uint32_t kSilenceMs = 20000;   // listening, nothing recognised: the user has left
constexpr uint32_t kStallMs = 30000;     // nothing at all from the service
constexpr uint32_t kStopGraceMs = 700;   // "tts stop" can overtake the last audio frames
constexpr uint32_t kTailMs = 120;        // quiet after the last frame before the microphone reopens
constexpr uint32_t kFarewellMs = 15000;  // longest wait for the goodbye to finish
constexpr int kMaxPerStep = 16;          // messages in, frames out: bounds one step
constexpr size_t kMaxBacklog = 8;

struct Binding {
    std::string url;
    std::string token;
    int version = 1;
    bool bound() const { return !url.empty(); }
};

// Shared between threads, guarded by gMutex.
struct Shared {
    Snapshot talk;              // state and texts while a conversation runs
    Binding binding;
    std::string clientId;
    std::string code, message;  // binding code on display
    std::string error;
    bool conversing = false;
    bool dismissed = false;
    bool bargeIn = false;  // summoned during the conversation: cut the reply short and listen
    bool activating = false;  // asking the service, or waiting behind another transfer to ask
    Activation::Kind answer = Activation::Kind::Malformed;  // the service's last
    bool wantActivation = true;  // until the service has confirmed the binding this boot
    uint32_t activationAt = 0;   // not before this time
    std::vector<std::pair<std::string, core::Json>> replies;  // session id, and what a tool answered late
    State published = State::Off;
    uint32_t version = 0;
};

// Owned by the conversation: only step() touches it, one call at a time.
struct Session {
    enum class Phase : uint8_t { Connect, Activate, Hello, Talk } phase = Phase::Connect;
    bool refused = false;      // the service refused the binding, and was asked for a new one
    std::unique_ptr<hal::ws::Socket> socket;
    std::string id;
    int version = 1;
    bool voiceOpen = false;
    bool capturing = false;
    bool heard = false;        // speech was recognised since the microphone opened
    bool stopPending = false;  // reply finished at the service, still playing here
    bool exiting = false;      // the user said goodbye: leave once the farewell is spoken
    bool endAfterReply = false;  // music lined up: leave once the reply is spoken
    bool aborted = false;      // the reply was cut short: drop what is left of it until the user is heard
    uint32_t since = 0;        // start of the wait in Activate or Hello, or of listening
    uint32_t stopAt = 0, audioAt = 0, receivedAt = 0, exitAt = 0;
    std::deque<std::string> backlog;  // audio the playback queue had no room for yet
};

std::mutex gMutex;
Shared g;
Session s;
// UI thread only.
sys::TimerId gHousekeeping = 0, gWakePoll = 0;
bool gWakeArmed = false;
bool gAwake = true;  // until the shell says otherwise
bool gPumping = false;  // pump() comes back by itself: one is enough, and two would share the session

bool reached(uint32_t since, uint32_t interval) {
    return static_cast<uint32_t>(hal::millis() - since) >= interval;
}

void bumpLocked() {
    ++g.version;
    hal::wakeUi();
}

State restStateLocked() {
    if (!settings::getBool(key::kAssistantEnabled)) return State::Off;
    if (!network::connected()) return State::NeedsNetwork;
    if (!g.code.empty()) return State::NeedsBinding;
    if (!g.error.empty()) return State::Error;
    return g.binding.bound() ? State::Idle : State::Activating;
}

void setTalk(State state) {
    std::lock_guard lock(gMutex);
    g.talk.state = state;
    bumpLocked();
}

// ---- Activation ----------------------------------------------------------

std::string makeClientId() {
    uint8_t b[16];
    hal::sys::random(b, sizeof b);
    b[6] = (b[6] & 0x0F) | 0x40;  // UUID version 4
    b[8] = (b[8] & 0x3F) | 0x80;
    char text[37];
    std::snprintf(text, sizeof text,
                  "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0], b[1],
                  b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return text;
}

std::string userAgent() { return std::string(protocol::kBoardName) + "/" + hal::sys::version(); }

void forgetBindingLocked() {
    for (const char* k : {"ws_url", "ws_token", "ws_ver", "bound_v1"}) hal::kv::erase(kStore, k);
    g.binding = {};
}

// Blocking. Asks the service for this device's status and records the answer.
void activate() {
    std::string clientId;
    {
        std::lock_guard lock(gMutex);
        clientId = g.clientId;
    }
    const std::string deviceId = hal::sys::deviceId();
    hal::http::Request request;
    request.method = "POST";
    request.url = protocol::kActivationUrl;
    request.timeoutMs = kNetTimeoutMs;
    request.headers = {{"Content-Type", "application/json"}, {"Accept-Language", "zh-CN"},
                       {"User-Agent", userAgent()},          {"Activation-Version", "1"},
                       {"Device-Id", deviceId},              {"Client-Id", clientId}};
    request.body = protocol::activationBody({deviceId, clientId, hal::sys::version(), hal::sys::buildDate(),
                                             hal::sys::model(), hal::sys::heap().internalFree});
    const hal::http::Response response = hal::http::perform(request);
    const Activation a = response.ok() ? protocol::parseActivation(response.body) : Activation{};

    std::lock_guard lock(gMutex);
    g.activating = false;
    g.answer = a.kind;
    g.activationAt = hal::millis() + (a.kind == Activation::Kind::NeedsBinding ? kBindingPollMs : kRetryMs);
    switch (a.kind) {
    case Activation::Kind::Bound:
        g.binding = {a.url, a.token, a.version};
        hal::kv::setString(kStore, "ws_url", a.url);
        hal::kv::setString(kStore, "ws_token", a.token);
        hal::kv::setInt(kStore, "ws_ver", a.version);
        hal::kv::setInt(kStore, "bound_v1", 1);
        g.code.clear();
        g.message.clear();
        g.error.clear();
        g.wantActivation = false;
        break;
    case Activation::Kind::NeedsBinding:
        if (g.binding.bound()) forgetBindingLocked();
        g.code = a.code;
        g.message = a.message.empty() ? L("请在小智控制台输入绑定码", "Enter this code in the XiaoZhi console")
                                      : a.message;
        g.error.clear();
        break;
    case Activation::Kind::Malformed:
        // A device that is already bound carries on with what it has; the next
        // refused connection asks again.
        if (g.binding.bound()) g.wantActivation = false;
        else if (g.code.empty()) g.error = L("助理服务暂时不可用", "The assistant service is unavailable");
        break;
    }
    bumpLocked();
}

// ---- Conversation --------------------------------------------------------

void applyWakeWord();

void finish(const std::string& error) {
    if (s.socket) s.socket->close();
    if (s.voiceOpen) {
        hal::voice::flushPlayback();
        hal::voice::stopSession();
    }
    s = Session{};
    hal::voice::takeWakeEvent();  // heard during the conversation: it does not start the next one
    bool again = false;
    {
        std::lock_guard lock(gMutex);
        again = std::exchange(g.bargeIn, false);  // summoned since this step began: wanted, and not heard by this one
        g.conversing = false;
        g.talk.level = 0;
        g.error = error;
        g.published = restStateLocked();
        bumpLocked();
    }
    sounds::play(sounds::Sound::AssistantEnd);
    audio::endInterruption();
    hal::sys::holdAwake(false);
    sys::post(applyWakeWord);
    if (again) sys::post(summon);
}

void setCapturing(bool capturing) {
    if (s.capturing != capturing) hal::voice::setCapturing(capturing);
    s.capturing = capturing;
}

// Opens the microphone for the user's turn.
void listen() {
    s.stopPending = false;
    s.heard = false;
    s.since = hal::millis();
    setCapturing(true);
    s.socket->sendText(protocol::listenStart(s.id));
    setTalk(State::Listening);
}

std::unique_ptr<hal::ws::Socket> openSocket() {
    Binding binding;
    std::string clientId;
    {
        std::lock_guard lock(gMutex);
        binding = g.binding;
        clientId = g.clientId;
    }
    if (!binding.bound()) return nullptr;
    s.version = binding.version;
    // Some deployments hand out the token with its scheme already attached.
    const bool hasScheme = binding.token.find(' ') != std::string::npos;
    return hal::ws::connect(binding.url,
                            {{"Protocol-Version", std::to_string(binding.version)},
                             {"Device-Id", hal::sys::deviceId()},
                             {"Client-Id", clientId},
                             {"User-Agent", userAgent()},
                             {"Authorization", (hasScheme ? "" : "Bearer ") + binding.token}},
                            kNetTimeoutMs);
}

std::string unreachable() { return L("无法连接助理服务", "Cannot reach the assistant service"); }

void connect() {
    s.socket = openSocket();
    if (!s.socket && !std::exchange(s.refused, true)) {
        // A refused upgrade usually means the token was rotated or the device was
        // unbound: ask the service again and try once more with what it returns.
        // Not here: behind a firmware download the request waits for minutes, and
        // would hold the second worker.
        s.phase = Session::Phase::Activate;
        s.since = hal::millis();
        bool asked = false;
        {
            std::lock_guard lock(gMutex);
            asked = std::exchange(g.activating, true);
        }
        if (!asked) sys::transfer(activate);
        return;
    }
    if (!s.socket || !s.socket->sendText(protocol::clientHello(s.version))) return finish(unreachable());
    s.phase = Session::Phase::Hello;
    s.since = s.receivedAt = hal::millis();
}

// Waits for the answer connect() asked for.
void awaitActivation() {
    Activation::Kind answer;
    {
        std::lock_guard lock(gMutex);
        if (g.activating && !reached(s.since, kActivationMs)) return;
        answer = g.activating ? Activation::Kind::Malformed : g.answer;
    }
    switch (answer) {
    case Activation::Kind::Bound: return connect();
    case Activation::Kind::NeedsBinding: return finish("");
    case Activation::Kind::Malformed: return finish(unreachable());
    }
}

void onHello(const core::Json& message) {
    const protocol::ServerHello hello = protocol::parseServerHello(message);
    if (!hello.ok) return;
    s.id = hello.sessionId;
    s.voiceOpen = hal::voice::startSession(hello.sampleRate);
    if (!s.voiceOpen) return finish(L("音频暂时不可用", "Audio is unavailable"));
    s.phase = Session::Phase::Talk;
    listen();
}

void onText(const std::string& text) {
    bool ok = false;
    const core::Json m = core::Json::parse(text, &ok);
    if (!ok) return;
    const std::string& type = m["type"].asString();
    if (s.phase == Session::Phase::Hello) {
        if (type == "hello") onHello(m);
        return;
    }
    if (type == "mcp") {
        bool leave = false;
        const core::Json reply = mcp::handle(m["payload"], &leave, [id = s.id](core::Json late) {
            std::lock_guard lock(gMutex);
            g.replies.emplace_back(id, std::move(late));
        });
        // Music waits for the conversation: end it once the reply has been spoken.
        if (leave) s.endAfterReply = true;
        if (!reply.isNull()) s.socket->sendText(protocol::mcpReply(s.id, reply));
        return;
    }
    std::lock_guard lock(gMutex);
    if (type == "stt") {
        s.aborted = false;  // what comes next answers the user's new words
        s.heard = true;
        if (protocol::isExitPhrase(m["text"].asString()) && !s.exiting) {
            s.exiting = true;
            s.exitAt = hal::millis();
        }
        g.talk.userText = m["text"].asString();
        g.talk.replyText.clear();
        g.talk.state = State::Thinking;
    } else if (type == "tts") {
        const std::string& state = m["state"].asString();
        // The rest of the reply the user cut short; audio can come after its "stop".
        if (s.aborted) return;
        if (state == "stop") {
            s.stopPending = true;
            s.stopAt = hal::millis();
        } else if (state == "start" || state == "sentence_start") {
            // Half-duplex: the microphone would only hear the speaker. A sentence
            // after "stop" also means the reply goes on.
            s.stopPending = false;
            setCapturing(false);
            g.talk.state = State::Speaking;
            // "% ..." lines are tool progress markers, not speech.
            const std::string& sentence = m["text"].asString();
            if (state == "sentence_start" && sentence.rfind("% ", 0) != 0) g.talk.replyText = sentence;
        }
    } else if (type == "llm") {
        g.talk.emotion = m["emotion"].asString();
    } else {
        return;
    }
    bumpLocked();
}

void drainBacklog() {
    while (!s.backlog.empty() && hal::voice::playFrame(s.backlog.front().data(), s.backlog.front().size())) {
        s.backlog.pop_front();
    }
}

void reconnect();

// Returns false when the conversation has ended or starts again.
bool receive() {
    for (int i = 0; i < kMaxPerStep && s.socket && s.backlog.size() < kMaxBacklog; ++i) {
        hal::ws::Message message;
        const int result = s.socket->receive(message, i == 0 ? kReceiveMs : 0);
        if (result == 0) break;
        if (result < 0) {
            // A hang-up after the user talked over a reply (a goodbye or music lined up, or a
            // dropped link): the conversation goes on over a new connection.
            if (s.aborted) {
                reconnect();
                return false;
            }
            // A hang-up right after a finished reply is the service ending the conversation: it says
            // goodbye to farewells kWhole cannot list ("小智，再见", or STT's "白白小智").
            if (!s.exiting && !s.endAfterReply && !s.stopPending) {
                finish(L("对话中断了", "The conversation was interrupted"));
                return false;
            }
            // The service hung up after its goodbye or the music reply: let what is queued play out.
            s.socket.reset();
            setCapturing(false);
            s.stopPending = true;
            s.stopAt = hal::millis();
            break;
        }
        s.receivedAt = hal::millis();
        if (!message.binary) {
            onText(message.data);
        } else if (s.phase == Session::Phase::Talk) {
            std::string_view opus;
            if (!protocol::unwrapAudio(s.version, message.data, opus)) {
                finish(L("对话中断了", "The conversation was interrupted"));
                return false;
            }
            if (!opus.empty() && !s.aborted) {
                s.backlog.emplace_back(opus);
                s.audioAt = s.receivedAt;
                drainBacklog();
            }
        }
        if (!inConversation()) return false;
    }
    return true;
}

void talk() {
    drainBacklog();
    if (s.stopPending && reached(s.stopAt, kStopGraceMs) && reached(s.audioAt, kTailMs) &&
        s.backlog.empty() && !hal::voice::speaking()) {
        if (s.exiting || s.endAfterReply || !s.socket) return finish("");
        listen();
    }
    if (s.exiting && reached(s.exitAt, kFarewellMs)) return finish("");
    if (s.capturing && !s.heard && reached(s.since, kSilenceMs)) return finish("");
    if (reached(s.receivedAt, kStallMs)) return finish(L("对话中断了", "The conversation was interrupted"));

    std::string frame;
    for (int i = 0; i < kMaxPerStep && s.capturing && hal::voice::readFrame(frame); ++i) {
        const std::string packet = protocol::wrapAudio(s.version, frame);
        if (!s.socket->sendBinary(packet.data(), packet.size())) {
            return finish(L("对话中断了", "The conversation was interrupted"));
        }
    }
    const float level = hal::voice::level();
    std::lock_guard lock(gMutex);
    if (level != g.talk.level) {
        g.talk.level = level;
        bumpLocked();
    }
}

// The conversation goes on over a new connection.
void reconnect() {
    if (s.voiceOpen) hal::voice::stopSession();
    s = Session{};
    std::lock_guard lock(gMutex);
    g.talk = Snapshot{};
    g.talk.state = State::Connecting;
    g.talk.emotion = "neutral";
    bumpLocked();
}

// The user woke the device while it speaks (official firmware: HandleWakeWordDetectedEvent).
// Only then: while the microphone is open the user already has the turn.
void bargeIn() {
    if (s.phase != Session::Phase::Talk || s.capturing) return;
    sounds::play(sounds::Sound::AssistantBegin);
    if (!s.socket) {
        // The service has hung up after a goodbye or a music reply.
        return reconnect();
    }
    s.socket->sendText(protocol::abortSpeaking(s.id));
    hal::voice::flushPlayback();
    s.backlog.clear();
    s.aborted = true;
    s.exiting = s.endAfterReply = false;  // the user wants to go on
    listen();
}

// One non-blocking slice of the conversation; the only waits are the socket's.
void step() {
    bool dismissed = false, interrupted = false;
    std::vector<std::pair<std::string, core::Json>> replies;
    {
        std::lock_guard lock(gMutex);
        if (!g.conversing) return;
        dismissed = std::exchange(g.dismissed, false);
        interrupted = std::exchange(g.bargeIn, false);
        replies.swap(g.replies);
    }
    if (dismissed) return finish("");
    if (interrupted) bargeIn();
    if (s.phase == Session::Phase::Connect) return connect();
    if (s.phase == Session::Phase::Activate) return awaitActivation();
    for (const auto& [session, reply] : replies) {
        if (s.socket && session == s.id) s.socket->sendText(protocol::mcpReply(s.id, reply));
    }
    if (!receive()) return;
    if (s.phase == Session::Phase::Talk) return talk();
    if (reached(s.since, kNetTimeoutMs)) finish(unreachable());
}

// Runs step() on the worker and comes back for the next one, so the same code is
// a loop on the device and a 20 ms timer on the simulator, where work is inline.
void pump() {
    sys::async(step, [] {
        gPumping = inConversation();
        if (gPumping) sys::after(kStepMs, pump);
    });
}

// ---- Housekeeping (UI thread) --------------------------------------------

void applyWakeWord() {
    bool armed = settings::getBool(key::kAssistantEnabled) && settings::getBool(key::kWakeWord) &&
                 !battery::lowPowerMode();
    const bool attended = gAwake || battery::snapshot().external;
    {
        std::lock_guard lock(gMutex);
        // Armed through a conversation too: the platform listens for the wake word
        // while the uplink is closed, so the user can talk over the reply.
        armed = armed && g.binding.bound() && (attended || g.conversing);
    }
    if (armed == gWakeArmed) return;
    gWakeArmed = armed;
    hal::voice::setWakeWordEnabled(armed);
    sys::cancel(gWakePoll);
    gWakePoll = armed ? sys::every(kWakePollMs, [] {
        // Not over first-time setup or a ringing alarm, as the button is not.
        if (hal::voice::takeWakeEvent() && settings::getBool(key::kSetupDone) && !alarms::ringing().active) summon();
    }) : 0;
}

void housekeeping() {
    applyWakeWord();
    bool startActivation = false;
    {
        std::lock_guard lock(gMutex);
        const State rest = restStateLocked();
        if (rest != g.published) {
            g.published = rest;
            bumpLocked();
        }
        const bool reachable = rest != State::Off && rest != State::NeedsNetwork;
        const bool due = static_cast<int32_t>(hal::millis() - g.activationAt) >= 0;
        if (reachable && g.wantActivation && due && !g.activating && !g.conversing) {
            g.activating = startActivation = true;
        }
    }
    if (startActivation) sys::transfer(activate);
}

}  // namespace

void begin() {
    sys::cancel(gHousekeeping);
    sys::cancel(gWakePoll);
    gWakePoll = 0;
    gWakeArmed = gPumping = false;
    hal::voice::setWakeWordEnabled(false);
    s = Session{};
    {
        std::lock_guard lock(gMutex);
        const uint32_t version = g.version;
        g = Shared{};
        g.version = version + 1;
        g.activationAt = hal::millis();
        int64_t bound = 0, protocolVersion = 1;
        hal::kv::getInt(kStore, "bound_v1", bound);
        hal::kv::getInt(kStore, "ws_ver", protocolVersion);
        if (bound == 1 && hal::kv::getString(kStore, "ws_url", g.binding.url)) {
            hal::kv::getString(kStore, "ws_token", g.binding.token);
            g.binding.version = protocolVersion >= 1 && protocolVersion <= 3 ? static_cast<int>(protocolVersion) : 1;
        } else {
            g.binding = {};
        }
        if (!hal::kv::getString(kStore, "client_id", g.clientId) || g.clientId.empty()) {
            g.clientId = makeClientId();
            hal::kv::setString(kStore, "client_id", g.clientId);
        }
    }
    mcp::addDeviceTools();
    network::onConnected(housekeeping);
    gHousekeeping = sys::every(kHousekeepingMs, housekeeping);
    housekeeping();
}

void setAwake(bool awake) {
    if (std::exchange(gAwake, awake) != awake) applyWakeWord();
}

Snapshot snapshot() {
    std::lock_guard lock(gMutex);
    // Dismissed is over for the user, though a connection being opened takes seconds to give up.
    if (g.conversing && !g.dismissed) return g.talk;
    Snapshot snap;
    snap.state = restStateLocked();
    snap.emotion = "neutral";
    if (snap.state == State::NeedsBinding) {
        snap.code = g.code;
        snap.message = g.message;
    } else if (snap.state == State::Error) {
        snap.message = g.error;
    }
    return snap;
}

uint32_t version() {
    std::lock_guard lock(gMutex);
    return g.version;
}

bool inConversation() {
    std::lock_guard lock(gMutex);
    return g.conversing;
}

void summon() {
    {
        std::lock_guard lock(gMutex);
        if (g.conversing) {
            g.bargeIn = true;
            if (std::exchange(g.dismissed, false)) bumpLocked();  // not torn down yet: it goes on
            return;
        }
        g.error.clear();
        const State rest = restStateLocked();
        if (rest != State::Idle) {
            // Not ready: ask the service right away instead of waiting for the next poll.
            g.wantActivation = true;
            g.activationAt = hal::millis();
            g.published = rest;
            bumpLocked();
            sys::post(housekeeping);
            return;
        }
        g.conversing = true;
        g.dismissed = g.bargeIn = false;
        g.talk = Snapshot{};
        g.talk.state = State::Connecting;
        g.talk.emotion = "neutral";
        bumpLocked();
    }
    hal::sys::holdAwake(true);
    audio::beginInterruption();
    sounds::play(sounds::Sound::AssistantBegin);
    sys::post([] {
        applyWakeWord();
        // The last conversation's pump may not have seen its end yet, and goes on with this one.
        if (!std::exchange(gPumping, true)) pump();
    });
}

void dismiss() {
    std::lock_guard lock(gMutex);
    if (g.conversing) g.dismissed = true;
    else g.error.clear();
    bumpLocked();
}

void unbind() {
    std::lock_guard lock(gMutex);
    forgetBindingLocked();
    hal::kv::erase(kStore, "act_chal");  // left behind by earlier firmware
    g.code.clear();
    g.message.clear();
    g.error.clear();
    g.wantActivation = true;
    g.activationAt = hal::millis();
    if (g.conversing) g.dismissed = true;
    bumpLocked();
    sys::post(housekeeping);
}

}  // namespace svc::assistant
