#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

#include "core/json.h"
#include "test.h"

using core::Json;

namespace {

bool parses(std::string_view text) {
    bool ok = false;
    Json::parse(text, &ok);
    return ok;
}

}  // namespace

TEST(json_parses_document) {
    bool ok = false;
    const Json doc = Json::parse(
        R"( {"name":"天气","temp":-3.5,"days":[1,2,3],"ok":true,"none":null,"nested":{"k":"v"}} )", &ok);
    CHECK(ok);
    CHECK(doc.isObject());
    CHECK_EQ(doc.size(), size_t{6});
    CHECK_EQ(doc["name"].asString(), std::string("天气"));
    CHECK_EQ(doc["temp"].asDouble(), -3.5);
    CHECK_EQ(doc["days"].size(), size_t{3});
    CHECK_EQ(doc["days"][1].asInt(), int64_t{2});
    CHECK(doc["ok"].asBool());
    CHECK(doc["none"].isNull());
    CHECK(doc.has("none"));
    CHECK_EQ(doc["nested"]["k"].asString(), std::string("v"));
    CHECK_EQ(doc.members()[1].first, std::string("temp"));
}

TEST(json_readers_fall_back) {
    const Json doc = Json::parse(R"({"n":7,"s":"x","a":[1]})");
    CHECK(doc["missing"].isNull());
    CHECK(!doc.has("missing"));
    CHECK(doc["a"][5].isNull());
    CHECK(doc["missing"]["deeper"][3].isNull());
    CHECK_EQ(doc["s"].asInt(42), int64_t{42});
    CHECK_EQ(doc["n"].asString(), std::string());
    CHECK_EQ(doc["s"].asDouble(1.5), 1.5);
    CHECK(doc["n"].asBool(true));
    CHECK_EQ(doc["n"].size(), size_t{0});
    CHECK_EQ(Json::parse("1e300").asInt(), INT64_MAX);
    CHECK_EQ(Json::parse("-1e300").asInt(), INT64_MIN);
}

TEST(json_rejects_malformed_input) {
    bool ok = true;
    CHECK(Json::parse("{", &ok).isNull());
    CHECK(!ok);
    for (const char* bad : {"", " ", "nul", "tru", "[1,]", "[1 2]", "{\"a\":1,}", "{a:1}", "{\"a\" 1}",
                            "01", "1.", ".5", "-", "+1", "1e", "1e+", "0x10", "NaN", "Infinity",
                            "\"abc", "\"a\nb\"", "\"\\x\"", "\"\\u12\"", "\"\\ud83d\"", "\"\\ude00\"",
                            "\"\\ud83d\\u0041\"", "1 2", "[1]]", "'a'", "1e999"}) {
        if (parses(bad)) test::fail(__FILE__, __LINE__, std::string("accepted: ") + bad);
    }
    for (const char* good : {"0", "-0", "1.5e-3", "1E+2", "[]", "{}", " [ ] ", "\"\"", "true", "null",
                             "\"\\/\\b\\f\\n\\r\\t\\\"\\\\\""}) {
        if (!parses(good)) test::fail(__FILE__, __LINE__, std::string("rejected: ") + good);
    }
}

TEST(json_limits_nesting_to_32) {
    CHECK(parses(std::string(32, '[') + std::string(32, ']')));
    CHECK(!parses(std::string(33, '[') + std::string(33, ']')));
    std::string objects;
    for (int i = 0; i < 33; ++i) objects += "{\"a\":";
    objects += "1" + std::string(33, '}');
    CHECK(!parses(objects));
}

TEST(json_decodes_unicode_escapes) {
    CHECK_EQ(Json::parse(R"("\u0041\u00e9\u4e2d")").asString(), std::string("A\xC3\xA9\xE4\xB8\xAD"));
    CHECK_EQ(Json::parse(R"("\ud83d\ude00")").asString(), std::string("\xF0\x9F\x98\x80"));
    CHECK_EQ(Json::parse("\"\xE4\xB8\xAD\"").asString(), std::string("\xE4\xB8\xAD"));
}

TEST(json_integers_round_trip_exactly) {
    for (int64_t value : {int64_t{0}, int64_t{-1}, int64_t{1765152000}, int64_t{9007199254740992},
                          int64_t{-9007199254740992}, int64_t{9007199254740991}}) {
        const std::string text = Json(value).dump();
        CHECK_EQ(text, std::to_string(value));
        CHECK_EQ(Json::parse(text).asInt(), value);
    }
    CHECK_EQ(Json(31.2304).dump(), std::string("31.2304"));
    CHECK_EQ(Json::parse("121.4737").dump(), std::string("121.4737"));
    CHECK_EQ(Json(-0.5).dump(), std::string("-0.5"));
    CHECK_EQ(Json(1.0 / 0.0).dump(), std::string("null"));
}

TEST(json_doubles_round_trip_exactly_in_few_digits) {
    CHECK_EQ(Json(0.1).dump(), std::string("0.1"));
    CHECK_EQ(Json(0.1 + 0.2).dump(), std::string("0.30000000000000004"));
    CHECK_EQ(Json(1e-7).dump(), std::string("1e-07"));
    CHECK_EQ(Json(2.5e20).dump(), std::string("2.5e+20"));
    for (double value : {0.1 + 0.2, 1.0 / 3.0, 2.0 / 3.0, 1e-300, 1.7976931348623157e308, 5e-324,
                         -123.456789012345678, 9007199254740993.0}) {
        CHECK_EQ(Json::parse(Json(value).dump()).asDouble(), value);
    }
    // Every bit pattern of a finite double reads back as itself.
    uint64_t state = 0x9E3779B97F4A7C15;
    for (int i = 0; i < 100000; ++i) {
        state = state * 6364136223846793005 + 1442695040888963407;
        double value;
        std::memcpy(&value, &state, sizeof(value));
        if (!std::isfinite(value)) continue;
        CHECK_EQ(Json::parse(Json(value).dump()).asDouble(), value);
    }
}

TEST(json_builds_and_dumps) {
    Json doc = Json::object();
    doc.set("type", "hello").set("version", 1).set("ok", true).set("none", Json());
    Json list = Json::array();
    list.push(1).push("two").push(2.5);
    doc.set("list", std::move(list));
    doc.set("text", std::string("a\"b\\c\n\x01中"));
    doc.set("version", 2);  // replaces, keeps its place
    CHECK_EQ(doc.dump(), std::string("{\"type\":\"hello\",\"version\":2,\"ok\":true,\"none\":null,"
                                     "\"list\":[1,\"two\",2.5],\"text\":\"a\\\"b\\\\c\\n\\u0001中\"}"));
    bool ok = false;
    const Json again = Json::parse(doc.dump(), &ok);
    CHECK(ok);
    CHECK_EQ(again.dump(), doc.dump());
    CHECK_EQ(again["text"].asString(), std::string("a\"b\\c\n\x01中"));

    // Builders ignore values of the wrong kind instead of corrupting them.
    Json number(5);
    number.push(1).set("a", 1);
    CHECK_EQ(number.dump(), std::string("5"));
}
