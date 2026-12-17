// The voice assistant (XiaoZhi cloud service): device activation and binding, one
// WebSocket conversation at a time, and the device tools it may call (svc/mcp.h).
// Thread-safe. begin() must run after svc::network::begin().
#pragma once

#include <cstdint>
#include <string>

namespace svc::assistant {

enum class State : uint8_t {
    Off,           // disabled in settings
    NeedsNetwork,
    Activating,    // asking the service whether this device is bound
    NeedsBinding,  // `code` must be entered in the service's console
    Idle,          // ready: summon() or the wake word starts a conversation
    Connecting,
    Listening,
    Thinking,      // the user's words are recognised, the reply has not started
    Speaking,
    Error,         // `message` says why; summon() tries again
};

struct Snapshot {
    State state = State::Off;
    std::string code;       // NeedsBinding
    std::string message;    // NeedsBinding: instructions from the service; Error: reason
    std::string userText;   // what the service heard last
    std::string replyText;  // the sentence being spoken
    std::string emotion;    // as named by the service, e.g. "happy"; "neutral" by default
    float level = 0;        // 0..1, microphone while listening, speech while speaking
};

void begin();
// Whether someone may be using the device: past StandBy. On battery the wake word is
// heard only then, as listening keeps the chip out of light sleep.
void setAwake(bool awake);
Snapshot snapshot();
uint32_t version();

// Starts a conversation (side button, home indicator, wake word). When the device
// is not ready it retries activation instead, and the snapshot says what is missing.
// During a conversation it cuts the assistant's reply short and listens.
void summon();
// Ends the conversation, or clears a displayed error.
void dismiss();
bool inConversation();
// Forgets the binding; the device keeps its client id and asks for a new code.
void unbind();

}  // namespace svc::assistant
