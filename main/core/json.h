// Small JSON document model: parse, read with defaults, build and serialise.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core {

class Json {
public:
    enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(bool value);
    Json(int value);
    Json(int64_t value);
    Json(double value);
    Json(const char* value);
    Json(std::string value);

    static Json array();
    static Json object();
    // Returns Null and sets *ok to false on malformed input (ok may be null).
    static Json parse(std::string_view text, bool* ok = nullptr);

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    // Readers never fail: a wrong type yields the fallback.
    bool asBool(bool fallback = false) const;
    int64_t asInt(int64_t fallback = 0) const;
    double asDouble(double fallback = 0) const;
    const std::string& asString() const;  // empty string unless a string

    // Arrays and objects. Missing members and out-of-range indexes yield a shared Null.
    size_t size() const;
    const Json& operator[](size_t index) const;
    const Json& operator[](std::string_view key) const;
    bool has(std::string_view key) const;
    const std::vector<Json>& items() const;
    const std::vector<std::pair<std::string, Json>>& members() const;

    // Builders (the value must already be an array / object).
    Json& push(Json value);
    Json& set(std::string key, Json value);

    std::string dump() const;  // compact, UTF-8 passed through, control characters escaped

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    std::vector<Json> items_;
    std::vector<std::pair<std::string, Json>> members_;
};

}  // namespace core
