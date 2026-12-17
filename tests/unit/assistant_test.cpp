#include <algorithm>
#include <string>
#include <vector>

#include "core/datetime.h"
#include "core/json.h"
#include "hal/audio.h"
#include "hal/device.h"
#include "hal/storage.h"
#include "platform/host/host.h"
#include "svc/alarms.h"
#include "svc/assistant.h"
#include "svc/assistant_protocol.h"
#include "svc/audio.h"
#include "svc/battery.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "sys/runtime.h"
#include "sim_run.h"
#include "test.h"

namespace {

namespace assistant = svc::assistant;
namespace protocol = svc::assistant::protocol;
namespace key = svc::settings::key;
using assistant::State;
using core::Json;
using protocol::Activation;

void run(uint32_t ms) {
    sys::runPending();
    while (ms > 0) {
        const uint32_t step = std::max<uint32_t>(1, std::min(ms, sys::nextTimerDelayMs()));
        host::advance(step);
        ms -= step;
        sys::runPending();
    }
}

std::string boundReply(const char* token = "token-1", int version = 1) {
    Json ws = Json::object();
    ws.set("url", "wss://voice.example/xiaozhi/v1/").set("token", token).set("version", version);
    return Json::object().set("websocket", ws).set("server_time", Json::object()).dump();
}

std::string codeReply(const char* code) {
    Json activation = Json::object();
    activation.set("code", code).set("message", "请到控制台绑定").set("challenge", "abc");
    // The service also sends socket parameters to unbound devices.
    Json ws = Json::object();
    ws.set("url", "wss://temporary.example/").set("token", "temporary");
    return Json::object().set("activation", activation).set("websocket", ws).dump();
}

// What the fake service saw and how it answers.
struct Service {
    std::string activationReply;  // empty = HTTP failure
    std::vector<hal::http::Request> posts;
    std::string acceptToken;      // the upgrade is refused unless this token is presented; empty = any
    std::vector<hal::http::Headers> upgrades;
    std::vector<hal::ws::Message> sent;  // from the device

    std::vector<Json> texts(const char* type) const {
        std::vector<Json> out;
        for (const hal::ws::Message& m : sent) {
            if (m.binary) continue;
            Json j = Json::parse(m.data);
            if (j["type"].asString() == type) out.push_back(std::move(j));
        }
        return out;
    }
    std::vector<std::string> binaries() const {
        std::vector<std::string> out;
        for (const hal::ws::Message& m : sent) {
            if (m.binary) out.push_back(m.data);
        }
        return out;
    }
};
Service service;

void push(const Json& message) { host::pushIncoming({false, message.dump()}); }
void pushTts(const char* state, const char* text = nullptr) {
    Json m = Json::object();
    m.set("type", "tts").set("state", state);
    if (text != nullptr) m.set("text", text);
    push(m);
}
void pushStt(const char* text) { push(Json::object().set("type", "stt").set("text", text)); }
void pushHello(int sampleRate = 24000) {
    push(Json::object().set("type", "hello").set("transport", "websocket").set("session_id", "sess-1")
             .set("audio_params", Json::object().set("sample_rate", sampleRate)));
}

// Starts every service on a device that is online (unless `online` is false).
// `prepare` runs after the stores are empty and before the services read them.
void boot(const std::string& activationReply, bool online = true, void (*prepare)() = nullptr) {
    host::reset();
    service = Service{};
    service.activationReply = activationReply;
    host::setHttpHandler([](const hal::http::Request& request) {
        service.posts.push_back(request);
        hal::http::Response response;
        if (service.activationReply.empty()) {
            response.error = "unreachable";
        } else {
            response.status = 200;
            response.body = service.activationReply;
        }
        return response;
    });
    host::setWsPeer({[](const std::string&, const hal::http::Headers& headers) {
                         service.upgrades.push_back(headers);
                         return service.acceptToken.empty() || header(headers, "Authorization") == "Bearer " + service.acceptToken;
                     },
                     [](const hal::ws::Message& message) { service.sent.push_back(message); }});
    if (online) {
        host::setNetworks({{"Home", "secret", -50}});
        hal::kv::setString("wifi", "known", R"([{"ssid":"Home","password":"secret"}])");
    }
    if (prepare != nullptr) prepare();
    svc::settings::begin();
    svc::clock::begin();
    svc::notify::begin();
    svc::battery::begin();
    svc::network::begin();
    svc::audio::begin();
    svc::alarms::begin();
    assistant::begin();
    run(3000);
}

void storeBinding() {
    hal::kv::setString("xiaozhi", "ws_url", "wss://voice.example/xiaozhi/v1/");
    hal::kv::setString("xiaozhi", "ws_token", "token-0");
    hal::kv::setInt("xiaozhi", "ws_ver", 1);
    hal::kv::setInt("xiaozhi", "bound_v1", 1);
    hal::kv::setString("xiaozhi", "client_id", "11111111-2222-4333-8444-555555555555");
}

std::string stored(const char* key) {
    std::string value;
    hal::kv::getString("xiaozhi", key, value);
    return value;
}

// Summons the assistant and completes the hello exchange.
void converse() {
    assistant::summon();
    run(40);
    pushHello();
    run(40);
}

}  // namespace

TEST(assistant_activation_body_has_the_documented_fields) {
    const Json body = Json::parse(protocol::activationBody({"aa:bb:cc:dd:ee:ff", "uuid-1", "v1.0.0", "2026-12-08", "Model", 123456}));
    CHECK_EQ(body["version"].asInt(), 2);
    CHECK_EQ(body["language"].asString(), std::string("zh-CN"));
    CHECK(body["flash_size"].asInt() > 0);
    CHECK_EQ(body["minimum_free_heap_size"].asString(), std::string("123456"));  // a string on the wire
    CHECK_EQ(body["mac_address"].asString(), std::string("aa:bb:cc:dd:ee:ff"));
    CHECK_EQ(body["uuid"].asString(), std::string("uuid-1"));
    CHECK_EQ(body["chip_model_name"].asString(), std::string("esp32s3"));
    CHECK(body["chip_info"].has("model") && body["chip_info"].has("cores") && body["chip_info"].has("revision") &&
          body["chip_info"].has("features"));
    CHECK_EQ(body["application"]["version"].asString(), std::string("v1.0.0"));
    CHECK_EQ(body["application"]["compile_time"].asString(), std::string("2026-12-08T00:00:00Z"));
    CHECK(body["application"].has("name") && body["application"].has("idf_version"));
    CHECK(body["ota"]["label"].isString());
    CHECK(body["display"]["monochrome"].asBool());
    CHECK_EQ(body["display"]["width"].asInt(), 400);
    CHECK_EQ(body["display"]["height"].asInt(), 300);
    CHECK_EQ(body["board"]["type"].asString(), std::string("wifi"));
    CHECK_EQ(body["board"]["name"].asString(), std::string("esp32-s3-touch-rlcd-4.2b"));
    CHECK_EQ(body["board"]["mac"].asString(), std::string("aa:bb:cc:dd:ee:ff"));
}

TEST(assistant_activation_parsing) {
    Activation a = protocol::parseActivation(boundReply("tok", 3));
    CHECK(a.kind == Activation::Kind::Bound);
    CHECK_EQ(a.url, std::string("wss://voice.example/xiaozhi/v1/"));
    CHECK_EQ(a.token, std::string("tok"));
    CHECK_EQ(a.version, 3);
    a = protocol::parseActivation(R"({"websocket":{"url":"wss://x/"}})");
    CHECK(a.kind == Activation::Kind::Bound);
    CHECK_EQ(a.token, std::string(""));
    CHECK_EQ(a.version, 1);
    CHECK_EQ(protocol::parseActivation(R"({"websocket":{"url":"wss://x/","version":9}})").version, 1);

    // A code wins over socket parameters, or an unbound device would look bound.
    a = protocol::parseActivation(codeReply("123456"));
    CHECK(a.kind == Activation::Kind::NeedsBinding);
    CHECK_EQ(a.code, std::string("123456"));
    CHECK_EQ(a.message, std::string("请到控制台绑定"));
    CHECK_EQ(a.url, std::string(""));

    for (const char* bad : {"", "not json", "[]", "{}", R"({"websocket":{}})", R"({"websocket":{"token":"t"}})",
                            R"({"activation":{"code":""}})", R"({"websocket":{"url":"wss://x/")"}) {
        CHECK(protocol::parseActivation(bad).kind == Activation::Kind::Malformed);
    }
}

TEST(assistant_audio_framing) {
    const std::string opus("\x01\x02\x00\xff payload", 12);
    CHECK_EQ(protocol::wrapAudio(1, opus), opus);
    const std::string v2 = protocol::wrapAudio(2, opus);
    CHECK_EQ(v2.size(), 16 + opus.size());
    CHECK_EQ(v2.substr(0, 16), std::string("\x00\x02\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x0c", 16));
    const std::string v3 = protocol::wrapAudio(3, opus);
    CHECK_EQ(v3.substr(0, 4), std::string("\x00\x00\x00\x0c", 4));
    for (int version = 1; version <= 3; ++version) {
        const std::string frame = protocol::wrapAudio(version, opus);
        std::string_view out;
        CHECK(protocol::unwrapAudio(version, frame, out));
        CHECK_EQ(std::string(out), opus);
    }
    std::string_view out;
    // Malformed: short header, or a length that does not match the frame.
    CHECK(!protocol::unwrapAudio(2, v2.substr(0, 10), out));
    CHECK(!protocol::unwrapAudio(2, v2.substr(0, v2.size() - 1), out));
    CHECK(!protocol::unwrapAudio(3, v3 + "x", out));
    CHECK(!protocol::unwrapAudio(3, "ab", out));
    // Well-formed but not audio (type 1 = JSON): accepted and skipped.
    std::string json = v3;
    json[0] = 1;
    CHECK(protocol::unwrapAudio(3, json, out));
    CHECK(out.empty());
}

TEST(assistant_exit_phrases) {
    for (const char* yes : {"关闭小智", "请你退出对话吧", "停止", "退出。", "结束！", "退下吧", "你退下吧？", "关闭",
                            "再见。", "拜拜", "再见了！", "拜拜啦。", "晚安。"}) {
        CHECK(protocol::isExitPhrase(yes));
    }
    for (const char* no : {"", "停止播放音乐", "关闭闹钟", "今天天气怎么样", "我想退出登录", "不要结束",
                           "跟我说再见", "播放再见的歌", "晚安曲"}) {
        CHECK(!protocol::isExitPhrase(no));
    }
}

TEST(assistant_hello_messages) {
    const Json hello = Json::parse(protocol::clientHello(3));
    CHECK_EQ(hello["type"].asString(), std::string("hello"));
    CHECK_EQ(hello["version"].asInt(), 3);
    CHECK(hello["features"]["mcp"].asBool());
    CHECK_EQ(hello["transport"].asString(), std::string("websocket"));
    CHECK_EQ(hello["audio_params"].dump(), std::string(R"({"format":"opus","sample_rate":16000,"channels":1,"frame_duration":60})"));
    CHECK_EQ(protocol::listenStart("s1"), std::string(R"({"session_id":"s1","type":"listen","state":"start","mode":"auto"})"));
    CHECK_EQ(protocol::abortSpeaking("s1"), std::string(R"({"session_id":"s1","type":"abort","reason":"wake_word_detected"})"));

    protocol::ServerHello h = protocol::parseServerHello(Json::parse(R"({"type":"hello","transport":"websocket","session_id":"s","audio_params":{"sample_rate":24000}})"));
    CHECK(h.ok);
    CHECK_EQ(h.sessionId, std::string("s"));
    CHECK_EQ(h.sampleRate, 24000);
    h = protocol::parseServerHello(Json::parse(R"({"type":"hello","transport":"websocket","audio_params":{"sample_rate":48000}})"));
    CHECK(h.ok);
    CHECK_EQ(h.sampleRate, 16000);
    CHECK(!protocol::parseServerHello(Json::parse(R"({"type":"hello","transport":"udp"})")).ok);
}

TEST(assistant_states_before_activation) {
    boot(boundReply(), false);
    CHECK(assistant::snapshot().state == State::NeedsNetwork);
    CHECK(service.posts.empty());
    svc::settings::setBool(key::kAssistantEnabled, false);
    CHECK(assistant::snapshot().state == State::Off);
    assistant::summon();
    run(2000);
    CHECK(!assistant::inConversation());
}

TEST(assistant_activates_at_boot_and_stores_the_binding) {
    boot(boundReply("token-1", 3));
    CHECK(assistant::snapshot().state == State::Idle);
    CHECK_EQ(service.posts.size(), 1u);
    const hal::http::Request& post = service.posts[0];
    CHECK_EQ(post.method, std::string("POST"));
    CHECK_EQ(post.url, std::string("https://api.tenclass.net/xiaozhi/ota/"));
    CHECK_EQ(header(post.headers, "Device-Id"), hal::sys::deviceId());
    CHECK_EQ(header(post.headers, "Client-Id"), stored("client_id"));
    CHECK_EQ(header(post.headers, "Activation-Version"), std::string("1"));
    CHECK_EQ(header(post.headers, "Content-Type"), std::string("application/json"));
    CHECK_EQ(header(post.headers, "User-Agent"), std::string("esp32-s3-touch-rlcd-4.2b/") + hal::sys::version());
    const Json body = Json::parse(post.body);
    CHECK_EQ(body["uuid"].asString(), stored("client_id"));
    CHECK_EQ(body["board"]["mac"].asString(), hal::sys::deviceId());

    // A version-4 UUID, created once.
    const std::string id = stored("client_id");
    CHECK_EQ(id.size(), 36u);
    CHECK(id[8] == '-' && id[13] == '-' && id[14] == '4' && id[18] == '-' && id[23] == '-');
    CHECK_EQ(stored("ws_url"), std::string("wss://voice.example/xiaozhi/v1/"));
    CHECK_EQ(stored("ws_token"), std::string("token-1"));
    int64_t number = 0;
    CHECK(hal::kv::getInt("xiaozhi", "ws_ver", number) && number == 3);
    CHECK(hal::kv::getInt("xiaozhi", "bound_v1", number) && number == 1);

    run(120000);
    CHECK_EQ(service.posts.size(), 1u);  // confirmed: no more polling
    assistant::begin();
    run(2000);
    CHECK_EQ(stored("client_id"), id);
    CHECK_EQ(service.posts.size(), 2u);  // but again at every boot
}

TEST(assistant_shows_the_binding_code_and_polls_until_bound) {
    boot(codeReply("246810"));
    assistant::Snapshot snap = assistant::snapshot();
    CHECK(snap.state == State::NeedsBinding);
    CHECK_EQ(snap.code, std::string("246810"));
    CHECK_EQ(snap.message, std::string("请到控制台绑定"));
    CHECK_EQ(stored("ws_url"), std::string(""));  // nothing temporary is kept
    const size_t before = service.posts.size();
    run(30000);
    CHECK_EQ(service.posts.size(), before + 3);  // every 10 s
    assistant::summon();
    run(100);
    CHECK(!assistant::inConversation());
    CHECK(assistant::snapshot().state == State::NeedsBinding);

    const uint32_t version = assistant::version();
    service.activationReply = boundReply();
    run(11000);
    snap = assistant::snapshot();
    CHECK(snap.state == State::Idle);
    CHECK_EQ(snap.code, std::string(""));
    CHECK(assistant::version() != version);
    CHECK_EQ(stored("ws_token"), std::string("token-1"));
}

TEST(assistant_reports_a_malformed_activation_and_retries) {
    boot("<html>502</html>");
    assistant::Snapshot snap = assistant::snapshot();
    CHECK(snap.state == State::Error);
    CHECK(!snap.message.empty());
    CHECK_EQ(stored("ws_url"), std::string(""));
    service.activationReply = boundReply();
    run(16000);
    CHECK(assistant::snapshot().state == State::Idle);
}

TEST(assistant_bound_device_stays_bound_when_the_service_is_unreachable) {
    boot("", true, storeBinding);
    CHECK_EQ(service.posts.size(), 1u);
    CHECK(assistant::snapshot().state == State::Idle);
    CHECK_EQ(stored("ws_token"), std::string("token-0"));
    CHECK_EQ(stored("client_id"), std::string("11111111-2222-4333-8444-555555555555"));
    converse();
    CHECK(assistant::snapshot().state == State::Listening);
    CHECK_EQ(header(service.upgrades[0], "Client-Id"), std::string("11111111-2222-4333-8444-555555555555"));
}

TEST(assistant_refreshes_the_token_after_a_refused_upgrade) {
    boot(boundReply("token-1"));
    // The service rotates the token while the device is running.
    service.acceptToken = "token-2";
    service.activationReply = boundReply("token-2");
    const size_t posts = service.posts.size();
    converse();
    CHECK_EQ(service.upgrades.size(), 2u);
    CHECK_EQ(header(service.upgrades[0], "Authorization"), std::string("Bearer token-1"));
    CHECK_EQ(header(service.upgrades[1], "Authorization"), std::string("Bearer token-2"));
    CHECK_EQ(service.posts.size(), posts + 1);
    CHECK_EQ(stored("ws_token"), std::string("token-2"));
    CHECK(assistant::snapshot().state == State::Listening);
    assistant::dismiss();
    run(40);

    // Still refused with the fresh token: an error, not a loop.
    service.acceptToken = "token-3";
    assistant::summon();
    run(40);
    CHECK_EQ(service.upgrades.size(), 4u);
    CHECK(!assistant::inConversation());
    CHECK(assistant::snapshot().state == State::Error);
    assistant::dismiss();
    CHECK(assistant::snapshot().state == State::Idle);

    // Unbound at the service: the refusal leads to a new code.
    service.activationReply = codeReply("777");
    assistant::summon();
    run(40);
    CHECK(assistant::snapshot().state == State::NeedsBinding);
    CHECK_EQ(assistant::snapshot().code, std::string("777"));
    CHECK_EQ(stored("ws_url"), std::string(""));
}

// A firmware download keeps the transfers waiting for minutes: neither a refused upgrade nor a
// search may wait there on the worker that runs the conversation.
TEST(assistant_goes_on_while_another_transfer_runs) {
    boot(boundReply("token-1"));
    converse();
    host::holdWorkers(true);
    sys::transfer([] {});  // the download: its worker does not come back yet
    host::holdWorkers(false);
    host::pushIncoming({false, R"({"session_id":"sess-1","type":"mcp","payload":{"jsonrpc":"2.0","id":2,"method":"tools/call",
                                   "params":{"name":"self.weather.set_location","arguments":{"place":"Oslo"}}}})"});
    run(40);
    CHECK(service.texts("mcp").empty());
    pushStt("你好");  // still heard while the search waits
    run(40);
    CHECK(assistant::snapshot().state == State::Thinking);
    host::runHeldWorker();
    run(40);
    const std::vector<Json> replies = service.texts("mcp");
    CHECK_EQ(replies.size(), 1u);
    CHECK_EQ(replies[0]["payload"]["id"].asInt(), 2);
    CHECK(!replies[0]["payload"]["result"]["content"][0]["text"].asString().empty());
    assistant::dismiss();
    run(40);

    // The token was rotated: asking for the new one waits, but not for ever.
    service.acceptToken = "token-2";
    service.activationReply = boundReply("token-2");
    host::holdWorkers(true);
    sys::transfer([] {});
    host::holdWorkers(false);
    assistant::summon();
    run(23000);
    CHECK(assistant::snapshot().state == State::Connecting);
    run(1100);
    CHECK(assistant::snapshot().state == State::Error);
    host::runHeldWorker();
    CHECK_EQ(stored("ws_token"), std::string("token-2"));
    converse();
    CHECK(assistant::snapshot().state == State::Listening);
}

TEST(assistant_summoned_while_a_conversation_fails_starts_the_next) {
    boot(boundReply("token-1"));
    int upgrades = 0;
    host::setWsPeer({.onConnect = [&](const std::string&, const hal::http::Headers&) {
                         // Refused, and refused again with the fresh binding, as the user presses.
                         if (++upgrades == 2) assistant::summon();
                         return upgrades > 2;
                     },
                     .onSend = {}});
    assistant::summon();
    run(100);
    CHECK_EQ(upgrades, 3);
    pushHello();
    run(40);
    CHECK(assistant::snapshot().state == State::Listening);
}

TEST(assistant_full_conversation_in_each_protocol_version) {
    for (int version = 1; version <= 3; ++version) {
        boot(boundReply("token-1", version));
        svc::audio::playStation(3);
        run(300);
        assistant::summon();
        CHECK(assistant::snapshot().state == State::Connecting);
        CHECK_EQ(host::activePcmVoices(), 1);  // the "listening" sound
        CHECK_EQ(host::mediaSource(), std::string(""));  // music makes way
        run(40);
        CHECK_EQ(service.upgrades.size(), 1u);
        CHECK_EQ(header(service.upgrades[0], "Protocol-Version"), std::to_string(version));
        CHECK_EQ(header(service.upgrades[0], "Device-Id"), hal::sys::deviceId());
        CHECK_EQ(header(service.upgrades[0], "Client-Id"), stored("client_id"));
        CHECK_EQ(header(service.upgrades[0], "Authorization"), std::string("Bearer token-1"));
        CHECK_EQ(service.sent.size(), 1u);
        CHECK_EQ(service.sent[0].data, protocol::clientHello(version));
        CHECK(assistant::snapshot().state == State::Connecting);

        // Hello, then the device listens.
        host::pushMicFrame("early");  // captured before the session: must not leak
        pushHello();
        run(40);
        CHECK(assistant::snapshot().state == State::Listening);
        CHECK_EQ(service.texts("listen").size(), 1u);
        CHECK_EQ(service.sent[1].data, protocol::listenStart("sess-1"));
        host::pushMicFrame("mic-1");
        host::pushMicFrame("mic-2");
        run(40);
        std::vector<std::string> uplink = service.binaries();
        CHECK_EQ(uplink.size(), 3u);
        CHECK_EQ(uplink[1], protocol::wrapAudio(version, "mic-1"));
        CHECK_EQ(uplink[2], protocol::wrapAudio(version, "mic-2"));
        CHECK(assistant::snapshot().level > 0);

        // The service recognises speech and answers.
        pushStt("今天天气怎么样");
        run(40);
        CHECK(assistant::snapshot().state == State::Thinking);
        CHECK_EQ(assistant::snapshot().userText, std::string("今天天气怎么样"));
        push(Json::object().set("type", "llm").set("emotion", "happy"));
        pushTts("start");
        run(40);
        CHECK(assistant::snapshot().state == State::Speaking);
        CHECK_EQ(assistant::snapshot().emotion, std::string("happy"));
        host::pushMicFrame("echo");  // half-duplex: nothing goes up while it speaks
        pushTts("sentence_start", "% get_weather");
        run(40);
        CHECK_EQ(assistant::snapshot().replyText, std::string(""));  // tool progress is not speech
        pushTts("sentence_start", "今天晴，二十度。");
        for (int i = 0; i < 5; ++i) host::pushIncoming({true, protocol::wrapAudio(version, "tts-" + std::to_string(i))});
        run(40);
        CHECK_EQ(assistant::snapshot().replyText, std::string("今天晴，二十度。"));
        CHECK_EQ(host::playedFrames(), 5u);
        CHECK_EQ(service.binaries().size(), 3u);

        // "stop" can overtake the last audio: frames after it still play, and the
        // microphone opens only after the grace period and the speech has drained.
        pushTts("stop");
        host::pushIncoming({true, protocol::wrapAudio(version, "tts-late")});
        run(40);
        CHECK_EQ(host::playedFrames(), 6u);
        run(600);
        CHECK(assistant::snapshot().state == State::Speaking);
        CHECK_EQ(service.texts("listen").size(), 1u);
        run(200);
        CHECK(assistant::snapshot().state == State::Listening);
        CHECK_EQ(service.texts("listen").size(), 2u);
        CHECK_EQ(assistant::snapshot().replyText, std::string("今天晴，二十度。"));

        // An exit phrase: the farewell is spoken, then the conversation ends by itself.
        pushStt("退出。");
        pushTts("start");
        pushTts("sentence_start", "再见");
        host::pushIncoming({true, protocol::wrapAudio(version, "bye")});
        pushTts("stop");
        run(100);
        CHECK(assistant::inConversation());
        CHECK(assistant::snapshot().state == State::Speaking);
        run(800);
        CHECK(!assistant::inConversation());
        CHECK(assistant::snapshot().state == State::Idle);
        CHECK_EQ(service.texts("listen").size(), 2u);
        CHECK_EQ(host::playedFrames(), 7u);
        CHECK_EQ(host::activePcmVoices(), 1);  // the closing sound
        run(300);
        CHECK_EQ(host::mediaSource(), std::string("http://ngcdn001.cnr.cn/live/wyzs/index.m3u8"));  // music is back
    }
}

TEST(assistant_long_speech_keeps_the_microphone_closed_until_it_has_drained) {
    boot(boundReply());
    converse();
    pushStt("讲个故事");
    pushTts("start");
    // 3 s of speech delivered at once; the service says stop right away.
    for (int i = 0; i < 50; ++i) host::pushIncoming({true, "frame"});
    pushTts("stop");
    run(200);
    CHECK_EQ(host::playedFrames(), 50u);
    run(2600);
    CHECK(assistant::snapshot().state == State::Speaking);
    run(400);
    CHECK(assistant::snapshot().state == State::Listening);
    // A sentence after "stop" means the reply goes on: no listening in between.
    pushStt("继续");
    pushTts("start");
    pushTts("stop");
    run(400);
    pushTts("sentence_start", "还有一句");
    run(2000);
    CHECK(assistant::snapshot().state == State::Speaking);
    pushTts("stop");
    run(800);
    CHECK(assistant::snapshot().state == State::Listening);
}

TEST(assistant_ends_after_twenty_seconds_of_silence) {
    boot(boundReply());
    converse();
    run(19000);
    CHECK(assistant::snapshot().state == State::Listening);
    run(1100);
    CHECK(!assistant::inConversation());
    CHECK(assistant::snapshot().state == State::Idle);

    // The same after a reply; an empty reply just listens again.
    converse();
    run(15000);
    pushStt("嗯");
    pushTts("start");
    pushTts("stop");
    run(900);
    CHECK(assistant::snapshot().state == State::Listening);
    run(19000);
    CHECK(assistant::inConversation());
    run(1100);
    CHECK(!assistant::inConversation());
    CHECK(assistant::snapshot().state == State::Idle);
}

TEST(assistant_dismiss_and_failures) {
    boot(boundReply("token-1", 2));
    converse();
    pushStt("你好");
    pushTts("start");
    host::pushIncoming({true, protocol::wrapAudio(2, "a")});
    run(40);
    assistant::dismiss();
    run(40);
    CHECK(!assistant::inConversation());
    CHECK(assistant::snapshot().state == State::Idle);
    CHECK_EQ(assistant::snapshot().userText, std::string(""));

    // The service hangs up mid-conversation.
    converse();
    host::closeWsFromPeer();
    run(40);
    CHECK(assistant::snapshot().state == State::Error);
    CHECK(!assistant::snapshot().message.empty());

    // Summoning again clears the error. A malformed audio frame ends the session.
    converse();
    CHECK(assistant::snapshot().state == State::Listening);
    host::pushIncoming({true, "short"});
    run(40);
    CHECK(assistant::snapshot().state == State::Error);

    // No hello within the timeout.
    assistant::summon();
    run(11000);
    CHECK(assistant::snapshot().state == State::Connecting);
    run(1100);
    CHECK(assistant::snapshot().state == State::Error);

    // The service stops answering after it has heard the user.
    converse();
    pushStt("喂");
    run(29000);
    CHECK(assistant::snapshot().state == State::Thinking);
    run(1100);
    CHECK(assistant::snapshot().state == State::Error);
}

// Dismissed while the connection is being opened, which takes seconds on the board: it is
// over for the user at once, and summoned again it is one conversation.
TEST(assistant_dismissed_while_connecting) {
    boot(boundReply("token-1", 2));
    host::holdWorkers(true);
    assistant::summon();
    run(40);
    CHECK(assistant::snapshot().state == State::Connecting);
    assistant::dismiss();
    CHECK(assistant::snapshot().state == State::Idle);
    assistant::summon();
    CHECK(assistant::snapshot().state == State::Connecting);
    service.upgrades.clear();
    host::holdWorkers(false);
    while (host::heldWorkers() > 0) host::runHeldWorker();
    run(40);
    pushHello();
    run(40);
    CHECK(assistant::snapshot().state == State::Listening);
    CHECK_EQ(service.upgrades.size(), size_t{1});
}

TEST(assistant_hang_up_after_a_reply_ends_without_an_error) {
    boot(boundReply());
    converse();
    // A farewell isExitPhrase does not know: the service says goodbye, then hangs up.
    pushStt("小智，再见。");
    pushTts("start");
    pushTts("sentence_start", "拜拜啦，下次再聊！");
    host::pushIncoming({true, "bye"});
    pushTts("stop");
    host::closeWsFromPeer();
    run(100);
    CHECK(assistant::snapshot().state == State::Speaking);  // the goodbye plays out
    run(800);
    CHECK(!assistant::inConversation());
    CHECK(assistant::snapshot().state == State::Idle);
    CHECK(assistant::snapshot().message.empty());

    // A hang-up in the middle of a reply is still an error.
    converse();
    pushStt("讲个故事");
    pushTts("start");
    host::pushIncoming({true, "story"});
    host::closeWsFromPeer();
    run(100);
    CHECK(assistant::snapshot().state == State::Error);
}

TEST(assistant_wake_word) {
    boot(boundReply());
    // Not before setup is finished.
    host::triggerWakeWord();
    run(150);
    CHECK(!assistant::inConversation());
    svc::settings::setBool(key::kSetupDone, true);
    host::triggerWakeWord();
    run(150);
    CHECK(assistant::inConversation());
    // During a conversation the wake word does not start another one.
    host::triggerWakeWord();
    assistant::dismiss();
    run(150);
    CHECK(!assistant::inConversation());
    run(1000);
    CHECK(!assistant::inConversation());
    host::triggerWakeWord();
    run(150);
    CHECK(assistant::inConversation());
    assistant::dismiss();
    run(100);

    // Off by setting, and in low power mode.
    svc::settings::setBool(key::kWakeWord, false);
    run(1100);
    host::triggerWakeWord();
    run(300);
    CHECK(!assistant::inConversation());
    svc::settings::setBool(key::kWakeWord, true);
    svc::settings::setBool(key::kLowPower, true);
    run(1100);
    host::triggerWakeWord();
    run(300);
    CHECK(!assistant::inConversation());
    assistant::summon();  // the button still works
    run(40);
    CHECK(assistant::inConversation());
    assistant::dismiss();
    run(100);

    // Not while an alarm or timer rings.
    svc::settings::setBool(key::kLowPower, false);
    run(1100);
    svc::alarms::begin();
    svc::alarms::timer::start(1);
    run(1200);
    CHECK(svc::alarms::ringing().active);
    host::triggerWakeWord();
    run(300);
    CHECK(!assistant::inConversation());
    svc::alarms::stopRinging();
}

// Starts a reply of `frames` 60 ms frames and lets it play for a while.
void speak(const char* heard, int frames) {
    pushStt(heard);
    pushTts("start");
    pushTts("sentence_start", "从前有座山");
    for (int i = 0; i < frames; ++i) host::pushIncoming({true, "story"});
    run(1000);
    CHECK(assistant::snapshot().state == State::Speaking);
}

TEST(assistant_wake_word_in_standby_needs_external_power) {
    boot(boundReply());
    svc::settings::setBool(key::kSetupDone, true);
    const auto heard = [] {
        host::triggerWakeWord();
        run(300);
        return assistant::inConversation();
    };
    const auto reads = [](int millivolts) {
        host::setBatteryMillivolts(millivolts);
        svc::battery::begin();
        run(1100);
    };
    assistant::setAwake(false);
    reads(3900);
    CHECK(!heard());  // StandBy on battery
    reads(4140);
    CHECK(heard());  // StandBy on USB
    // Power goes away during the conversation: the wake word still cuts a reply short, until the end.
    reads(3900);
    pushHello();
    run(40);
    speak("讲个故事", 100);
    CHECK(heard());
    run(1000);
    CHECK(assistant::snapshot().state != assistant::State::Speaking);
    assistant::dismiss();
    run(1100);
    CHECK(!heard());
    assistant::setAwake(true);
    CHECK(heard());  // past StandBy on battery
    assistant::dismiss();
    run(100);
}

TEST(assistant_wake_word_interrupts_the_reply) {
    boot(boundReply());
    svc::settings::setBool(key::kSetupDone, true);
    converse();
    // Not heard while the user has the turn, and the button does nothing then either.
    host::triggerWakeWord();
    assistant::summon();
    run(300);
    CHECK(assistant::snapshot().state == State::Listening);
    CHECK(service.texts("abort").empty());

    speak("讲个故事", 16);
    const size_t played = host::playedFrames();
    host::triggerWakeWord();
    run(150);
    const std::vector<Json> aborts = service.texts("abort");
    CHECK_EQ(aborts.size(), 1u);
    CHECK_EQ(aborts[0].dump(), protocol::abortSpeaking("sess-1"));
    CHECK(assistant::snapshot().state == State::Listening);
    CHECK_EQ(service.texts("listen").size(), 2u);
    CHECK(!hal::voice::speaking());          // what was queued is gone
    CHECK_EQ(host::activePcmVoices(), 1);  // the "listening" sound
    host::pushMicFrame("换一首");
    run(40);
    CHECK_EQ(service.binaries().back(), protocol::wrapAudio(1, "换一首"));

    // What is left of the cut reply, even after its "stop", neither plays nor closes the microphone.
    pushTts("sentence_start", "山里有座庙");
    host::pushIncoming({true, "story"});
    pushTts("stop");
    host::pushIncoming({true, "story"});
    pushTts("sentence_start", "庙里有个老和尚");
    run(1000);
    CHECK_EQ(host::playedFrames(), played);
    CHECK(assistant::snapshot().state == State::Listening);
    CHECK_EQ(assistant::snapshot().replyText, std::string("从前有座山"));
    CHECK_EQ(service.texts("listen").size(), 2u);
    // The answer to the new words plays.
    speak("换一首", 3);
    CHECK_EQ(host::playedFrames(), played + 3);

    // The side button does the same.
    assistant::summon();
    run(40);
    CHECK_EQ(service.texts("abort").size(), 2u);
    CHECK(assistant::snapshot().state == State::Listening);

    // Over a farewell the conversation goes on.
    speak("退出", 5);
    pushTts("stop");
    host::triggerWakeWord();
    run(150);
    CHECK(assistant::snapshot().state == State::Listening);
    run(16000);
    CHECK(assistant::inConversation());

    // The service hangs up after the user talked over its goodbye: connect again.
    speak("退出", 30);
    host::triggerWakeWord();
    run(150);
    CHECK(assistant::snapshot().state == State::Listening);
    host::closeWsFromPeer();
    run(100);
    CHECK(assistant::inConversation());
    CHECK(assistant::snapshot().state == State::Connecting);
    CHECK_EQ(assistant::snapshot().userText, std::string(""));
    pushHello();
    run(40);
    CHECK(assistant::snapshot().state == State::Listening);

    // Once the service has hung up, the wake word connects again.
    speak("退出", 30);
    host::closeWsFromPeer();
    run(100);
    CHECK(assistant::snapshot().state == State::Speaking);  // the farewell plays out
    const size_t upgrades = service.upgrades.size();
    host::triggerWakeWord();
    run(150);
    CHECK(assistant::inConversation());
    CHECK(assistant::snapshot().state == State::Connecting);
    CHECK(!hal::voice::speaking());
    CHECK_EQ(service.upgrades.size(), upgrades + 1);
    pushHello();
    run(40);
    CHECK(assistant::snapshot().state == State::Listening);
    run(20000);  // and leaves after the usual silence, once
    CHECK(!assistant::inConversation());
}

TEST(assistant_unbind_keeps_the_client_id) {
    boot(boundReply());
    const std::string id = stored("client_id");
    converse();
    service.activationReply = codeReply("135790");
    assistant::unbind();
    run(1100);
    CHECK(!assistant::inConversation());
    CHECK_EQ(stored("ws_url"), std::string(""));
    CHECK_EQ(stored("ws_token"), std::string(""));
    int64_t number = 0;
    CHECK(!hal::kv::getInt("xiaozhi", "bound_v1", number));
    CHECK_EQ(stored("client_id"), id);
    CHECK(assistant::snapshot().state == State::NeedsBinding);
    CHECK_EQ(assistant::snapshot().code, std::string("135790"));
    CHECK_EQ(header(service.posts.back().headers, "Client-Id"), id);
}

TEST(assistant_serves_mcp_requests_during_a_conversation) {
    boot(boundReply());
    converse();
    const char* list = R"({"session_id":"sess-1","type":"mcp","payload":{"jsonrpc":"2.0","id":1,"method":"tools/list"}})";
    const char* call = R"({"session_id":"sess-1","type":"mcp","payload":{"jsonrpc":"2.0","id":2,"method":"tools/call",
                           "params":{"name":"self.timer.start","arguments":{"seconds":300}}}})";
    const char* note = R"({"type":"mcp","payload":{"jsonrpc":"2.0","method":"notifications/initialized"}})";
    host::pushIncoming({false, list});
    host::pushIncoming({false, note});
    host::pushIncoming({false, call});
    run(40);
    const std::vector<Json> replies = service.texts("mcp");
    CHECK_EQ(replies.size(), 2u);  // the notification is not answered
    CHECK_EQ(replies[0]["session_id"].asString(), std::string("sess-1"));
    CHECK_EQ(replies[0]["payload"]["id"].asInt(), 1);
    CHECK(replies[0]["payload"]["result"]["tools"].size() >= 11);
    CHECK_EQ(replies[1]["payload"]["id"].asInt(), 2);
    CHECK(!replies[1]["payload"]["result"]["isError"].asBool(true));
    CHECK(svc::alarms::snapshot().timer.state == svc::alarms::TimerState::Running);
    CHECK(assistant::snapshot().state == State::Listening);
}

TEST(assistant_ends_after_the_reply_when_music_is_lined_up) {
    boot(boundReply());
    converse();
    pushStt("播放电台");
    pushTts("start");
    pushTts("sentence_start", "% self.music.control");
    host::pushIncoming({false, R"({"session_id":"sess-1","type":"mcp","payload":{"jsonrpc":"2.0","id":3,
        "method":"tools/call","params":{"name":"self.music.control","arguments":{"action":"play_radio","station":1}}}})"});
    pushTts("sentence_start", "好的，经济之声。");
    host::pushIncoming({true, "reply"});
    run(100);
    CHECK_EQ(host::mediaSource(), std::string(""));  // the station waits for the reply
    // A long reply is not cut short: the farewell's time limit does not apply.
    run(10000);
    pushTts("sentence_start", "接下来介绍一下这个节目。");
    host::pushIncoming({true, "more"});
    run(10000);
    CHECK(assistant::inConversation());
    CHECK(assistant::snapshot().state == State::Speaking);
    pushTts("stop");
    run(900);
    CHECK(!assistant::inConversation());
    CHECK_EQ(service.texts("listen").size(), 1u);  // no second turn
    run(300);
    CHECK_EQ(host::mediaSource(), std::string("http://ngcdn001.cnr.cn/live/jjzs/index.m3u8"));
}

TEST(assistant_gives_way_to_a_ringing_timer) {
    boot(boundReply());
    converse();
    svc::alarms::timer::start(2);
    run(2100);
    CHECK(svc::alarms::ringing().active);
    CHECK(!assistant::inConversation());
    svc::alarms::stopRinging();
}

TEST(assistant_gives_way_to_a_ring_that_takes_over_from_another) {
    // An alarm rings at 07:30 and the timer goes off behind it. A conversation
    // started over the alarm ends when the timer takes over, whether the alarm is
    // stopped, snoozed or silences itself.
    for (int how = 0; how < 3; ++how) {
        boot(boundReply(), true, [] { host::setWallClock(core::fromCivil({2026, 12, 8, 7, 29, 0, 0}, 8 * 3600)); });
        svc::alarms::Alarm alarm;
        alarm.hour = 7;
        alarm.minute = 30;
        svc::alarms::add(alarm);
        svc::alarms::timer::start(90);
        run(97 * 1000);  // 07:30:40
        CHECK(svc::alarms::snapshot().timer.state == svc::alarms::TimerState::Done);
        // A conversation left alone ends by itself: start it close to the alarm's end.
        if (how == 2) run(svc::alarms::kAutoSilenceMs - 45 * 1000);  // 07:39:55
        CHECK(svc::alarms::ringing().kind == svc::alarms::RingKind::Alarm);
        converse();
        CHECK(assistant::inConversation());
        if (how == 0) svc::alarms::stopRinging();
        if (how == 1) svc::alarms::snooze();
        run(how == 2 ? 10 * 1000 : 100);
        CHECK(svc::alarms::ringing().kind == svc::alarms::RingKind::Timer);
        CHECK(!assistant::inConversation());
    }
}
