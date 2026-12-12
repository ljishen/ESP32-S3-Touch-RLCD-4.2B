// Wire format of the XiaoZhi service: activation request and response, WebSocket
// text messages and binary audio framing. Pure functions, no I/O.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "core/json.h"

namespace svc::assistant::protocol {

inline constexpr const char* kActivationUrl = "https://api.tenclass.net/xiaozhi/ota/";
inline constexpr const char* kBoardName = "esp32-s3-touch-rlcd-4.2b";

struct Device {
    std::string deviceId;  // station MAC
    std::string clientId;  // UUID kept across unbinding
    std::string version;
    std::string buildDate;
    std::string model;
    size_t freeHeap = 0;
};
std::string activationBody(const Device& device);

struct Activation {
    enum class Kind : uint8_t { Malformed, NeedsBinding, Bound };
    Kind kind = Kind::Malformed;
    std::string code;     // NeedsBinding
    std::string message;  // NeedsBinding, may be empty
    std::string url;      // Bound
    std::string token;
    int version = 1;      // binary protocol version, 1..3
};
Activation parseActivation(std::string_view body);

std::string clientHello(int version);
std::string listenStart(const std::string& sessionId);
// Asks the service to stop the reply it is speaking: the user woke the device over it.
std::string abortSpeaking(const std::string& sessionId);
std::string mcpReply(const std::string& sessionId, const core::Json& payload);

struct ServerHello {
    bool ok = false;
    std::string sessionId;
    int sampleRate = 16000;
};
ServerHello parseServerHello(const core::Json& message);

// One Opus packet per binary WebSocket frame, with a header that depends on the
// protocol version. unwrap returns false on a malformed frame and leaves `opus`
// empty for a well-formed frame that does not carry audio.
std::string wrapAudio(int version, std::string_view opus);
bool unwrapAudio(int version, std::string_view frame, std::string_view& opus);

// Whether what the user said asks to end the conversation.
bool isExitPhrase(std::string_view spoken);

}  // namespace svc::assistant::protocol
