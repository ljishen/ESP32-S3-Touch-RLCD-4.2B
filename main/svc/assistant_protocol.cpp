#include "svc/assistant_protocol.h"

#include "hal/hal.h"

namespace svc::assistant::protocol {

using core::Json;

std::string activationBody(const Device& d) {
    Json chip = Json::object();
    // ESP32-S3: model 9, two cores, Wi-Fi b/g/n and BLE feature bits.
    chip.set("model", 9).set("cores", 2).set("revision", 0).set("features", 18);
    Json app = Json::object();
    app.set("name", d.model).set("version", d.version)
        .set("compile_time", d.buildDate + "T00:00:00Z").set("idf_version", "v5.5.3");
    Json display = Json::object();
    display.set("monochrome", true).set("width", hal::kScreenWidth).set("height", hal::kScreenHeight);
    Json board = Json::object();
    board.set("type", "wifi").set("name", kBoardName).set("mac", d.deviceId);
    Json body = Json::object();
    body.set("version", 2).set("language", "zh-CN").set("flash_size", 16 * 1024 * 1024)
        // The service expects this one number as a string.
        .set("minimum_free_heap_size", std::to_string(d.freeHeap))
        .set("mac_address", d.deviceId).set("uuid", d.clientId).set("chip_model_name", "esp32s3")
        .set("chip_info", chip).set("application", app)
        .set("ota", Json::object().set("label", "ota_0"))
        .set("display", display).set("board", board);
    return body.dump();
}

Activation parseActivation(std::string_view body) {
    Activation a;
    bool ok = false;
    const Json doc = Json::parse(body, &ok);
    if (!ok || !doc.isObject()) return a;
    // An unbound device can be sent both a code and temporary socket parameters;
    // the code wins, or the device would look bound.
    a.code = doc["activation"]["code"].asString();
    if (!a.code.empty()) {
        a.kind = Activation::Kind::NeedsBinding;
        a.message = doc["activation"]["message"].asString();
        return a;
    }
    const Json& ws = doc["websocket"];
    a.url = ws["url"].asString();
    if (a.url.empty()) return a;
    a.token = ws["token"].asString();
    const int version = static_cast<int>(ws["version"].asInt(1));
    a.version = version >= 1 && version <= 3 ? version : 1;
    a.kind = Activation::Kind::Bound;
    return a;
}

std::string clientHello(int version) {
    Json audio = Json::object();
    audio.set("format", "opus").set("sample_rate", 16000).set("channels", 1).set("frame_duration", 60);
    Json hello = Json::object();
    hello.set("type", "hello").set("version", version)
        .set("features", Json::object().set("mcp", true))
        .set("transport", "websocket").set("audio_params", audio);
    return hello.dump();
}

std::string listenStart(const std::string& sessionId) {
    Json m = Json::object();
    m.set("session_id", sessionId).set("type", "listen").set("state", "start").set("mode", "auto");
    return m.dump();
}

std::string abortSpeaking(const std::string& sessionId) {
    Json m = Json::object();
    m.set("session_id", sessionId).set("type", "abort").set("reason", "wake_word_detected");
    return m.dump();
}

std::string mcpReply(const std::string& sessionId, const Json& payload) {
    Json m = Json::object();
    m.set("session_id", sessionId).set("type", "mcp").set("payload", payload);
    return m.dump();
}

ServerHello parseServerHello(const Json& m) {
    ServerHello h;
    h.ok = m["type"].asString() == "hello" && m["transport"].asString() == "websocket";
    h.sessionId = m["session_id"].asString();
    // The decoder supports these two rates; anything else falls back to 16 kHz.
    if (m["audio_params"]["sample_rate"].asInt() == 24000) h.sampleRate = 24000;
    return h;
}

namespace {
void putBe(std::string& out, uint32_t value, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) out.push_back(static_cast<char>(value >> (8 * i)));
}
uint32_t getBe(std::string_view in, size_t at, int bytes) {
    uint32_t value = 0;
    for (int i = 0; i < bytes; ++i) value = value << 8 | static_cast<uint8_t>(in[at + static_cast<size_t>(i)]);
    return value;
}
constexpr size_t kHeaderV2 = 16;  // u16 version, u16 type, u32 reserved, u32 timestamp, u32 size
constexpr size_t kHeaderV3 = 4;   // u8 type, u8 reserved, u16 size
}  // namespace

std::string wrapAudio(int version, std::string_view opus) {
    std::string out;
    const uint32_t size = static_cast<uint32_t>(opus.size());
    if (version == 2) {
        putBe(out, 2, 2);
        putBe(out, 0, 2);
        putBe(out, 0, 4);
        putBe(out, 0, 4);
        putBe(out, size, 4);
    } else if (version == 3) {
        putBe(out, 0, 2);
        putBe(out, size, 2);
    }
    out.append(opus);
    return out;
}

bool unwrapAudio(int version, std::string_view frame, std::string_view& opus) {
    opus = {};
    if (version != 2 && version != 3) {
        opus = frame;
        return true;
    }
    const size_t header = version == 2 ? kHeaderV2 : kHeaderV3;
    if (frame.size() < header) return false;
    const uint32_t type = version == 2 ? getBe(frame, 2, 2) : getBe(frame, 0, 1);
    const uint32_t size = version == 2 ? getBe(frame, 12, 4) : getBe(frame, 2, 2);
    if (size != frame.size() - header) return false;
    if (type == 0) opus = frame.substr(header);
    return true;
}

bool isExitPhrase(std::string_view spoken) {
    static constexpr std::string_view kAnywhere[] = {
        "关闭小智", "停止小智", "退出小智", "结束小智", "关闭对话", "停止对话", "退出对话", "结束对话"};
    for (std::string_view phrase : kAnywhere) {
        if (spoken.find(phrase) != std::string_view::npos) return true;
    }
    // Short words count only as the whole utterance, so "停止播放" is not an exit.
    static constexpr std::string_view kTrailing[] = {"。", "！", "？", "!", "?", ".", " "};
    for (bool trimmed = true; trimmed;) {
        trimmed = false;
        for (std::string_view mark : kTrailing) {
            if (spoken.ends_with(mark)) {
                spoken.remove_suffix(mark.size());
                trimmed = true;
            }
        }
    }
    // The service answers a farewell with its own goodbye and hangs up.
    static constexpr std::string_view kWhole[] = {"关闭", "停止", "退出", "结束", "退下", "退下吧", "你退下吧",
                                                  "再见", "再见了", "再见啦", "拜拜", "拜拜了", "拜拜啦", "晚安"};
    for (std::string_view phrase : kWhole) {
        if (spoken == phrase) return true;
    }
    return false;
}

}  // namespace svc::assistant::protocol
