#include "core/json.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace core {

namespace {

constexpr int kMaxDepth = 32;
// Integers up to 2^53 are exact in a double, so they print and read back unchanged.
constexpr double kExactIntegerLimit = 9007199254740992.0;

const Json& nullValue() {
    static const Json value;
    return value;
}

void appendUtf8(std::string& out, uint32_t codePoint) {
    if (codePoint < 0x80) {
        out += static_cast<char>(codePoint);
    } else if (codePoint < 0x800) {
        out += static_cast<char>(0xC0 | (codePoint >> 6));
        out += static_cast<char>(0x80 | (codePoint & 0x3F));
    } else if (codePoint < 0x10000) {
        out += static_cast<char>(0xE0 | (codePoint >> 12));
        out += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (codePoint & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (codePoint >> 18));
        out += static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (codePoint & 0x3F));
    }
}

class Parser {
public:
    explicit Parser(std::string_view text) : p_(text.data()), end_(text.data() + text.size()) {}

    bool document(Json& out) {
        skipSpace();
        if (!value(out, 0)) return false;
        skipSpace();
        return p_ == end_;
    }

private:
    static bool isDigit(char c) { return c >= '0' && c <= '9'; }

    void skipSpace() {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) ++p_;
    }

    bool take(char c) {
        if (p_ < end_ && *p_ == c) {
            ++p_;
            return true;
        }
        return false;
    }

    bool literal(std::string_view word) {
        if (static_cast<size_t>(end_ - p_) < word.size()) return false;
        if (std::string_view(p_, word.size()) != word) return false;
        p_ += word.size();
        return true;
    }

    bool value(Json& out, int depth) {
        if (p_ == end_) return false;
        switch (*p_) {
            case '{': return object(out, depth);
            case '[': return array(out, depth);
            case '"': {
                std::string text;
                if (!string(text)) return false;
                out = Json(std::move(text));
                return true;
            }
            case 't': out = Json(true); return literal("true");
            case 'f': out = Json(false); return literal("false");
            case 'n': out = Json(); return literal("null");
            default: return number(out);
        }
    }

    bool object(Json& out, int depth) {
        if (depth >= kMaxDepth) return false;
        ++p_;
        out = Json::object();
        skipSpace();
        if (take('}')) return true;
        for (;;) {
            skipSpace();
            std::string key;
            if (p_ == end_ || *p_ != '"' || !string(key)) return false;
            skipSpace();
            if (!take(':')) return false;
            skipSpace();
            Json member;
            if (!value(member, depth + 1)) return false;
            out.set(std::move(key), std::move(member));
            skipSpace();
            if (take('}')) return true;
            if (!take(',')) return false;
        }
    }

    bool array(Json& out, int depth) {
        if (depth >= kMaxDepth) return false;
        ++p_;
        out = Json::array();
        skipSpace();
        if (take(']')) return true;
        for (;;) {
            skipSpace();
            Json item;
            if (!value(item, depth + 1)) return false;
            out.push(std::move(item));
            skipSpace();
            if (take(']')) return true;
            if (!take(',')) return false;
        }
    }

    bool hex4(uint32_t& out) {
        if (end_ - p_ < 4) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = *p_++;
            uint32_t digit;
            if (c >= '0' && c <= '9') digit = static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') digit = static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') digit = static_cast<uint32_t>(c - 'A' + 10);
            else return false;
            out = out * 16 + digit;
        }
        return true;
    }

    bool unicodeEscape(std::string& out) {
        uint32_t unit;
        if (!hex4(unit)) return false;
        if (unit >= 0xDC00 && unit <= 0xDFFF) return false;  // low surrogate on its own
        if (unit >= 0xD800 && unit <= 0xDBFF) {
            uint32_t low;
            if (!take('\\') || !take('u') || !hex4(low)) return false;
            if (low < 0xDC00 || low > 0xDFFF) return false;
            unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
        }
        appendUtf8(out, unit);
        return true;
    }

    bool string(std::string& out) {
        ++p_;  // opening quote
        while (p_ < end_) {
            const char c = *p_++;
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (p_ == end_) return false;
            switch (*p_++) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u':
                    if (!unicodeEscape(out)) return false;
                    break;
                default: return false;
            }
        }
        return false;
    }

    // Checks the JSON grammar first: strtod alone would accept "01", ".5", "0x10" or "inf".
    bool number(Json& out) {
        const char* start = p_;
        take('-');
        if (p_ == end_ || !isDigit(*p_)) return false;
        if (*p_ == '0') {
            ++p_;
        } else {
            while (p_ < end_ && isDigit(*p_)) ++p_;
        }
        if (take('.')) {
            if (p_ == end_ || !isDigit(*p_)) return false;
            while (p_ < end_ && isDigit(*p_)) ++p_;
        }
        if (p_ < end_ && (*p_ == 'e' || *p_ == 'E')) {
            ++p_;
            if (p_ < end_ && (*p_ == '+' || *p_ == '-')) ++p_;
            if (p_ == end_ || !isDigit(*p_)) return false;
            while (p_ < end_ && isDigit(*p_)) ++p_;
        }
        // strtod rather than std::from_chars: the latter's tables take over 100 KB of
        // flash. It wants a terminated string, and the input need not have one here.
        // strtod and snprintf (dumpNumber) assume the "C" locale; nothing sets another.
        const std::string text(start, p_);
        char* stop = nullptr;
        errno = 0;
        const double number = std::strtod(text.c_str(), &stop);
        // Out of range is beyond a double or below its least subnormal (a subnormal
        // also sets ERANGE but reads correctly).
        if (stop != text.c_str() + text.size() || (errno == ERANGE && (std::isinf(number) || number == 0))) {
            return false;
        }
        out = Json(number);
        return true;
    }

    const char* p_;
    const char* end_;
};

void dumpString(const std::string& text, std::string& out) {
    out += '"';
    for (const char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char escape[8];
                    std::snprintf(escape, sizeof(escape), "\\u%04x", c);
                    out += escape;
                } else {
                    out += c;
                }
        }
    }
    out += '"';
}

void dumpNumber(double number, std::string& out) {
    if (!std::isfinite(number)) {
        out += "null";  // JSON has no way to write these
        return;
    }
    char text[32];
    if (number == std::floor(number) && std::fabs(number) <= kExactIntegerLimit) {
        std::snprintf(text, sizeof(text), "%lld", static_cast<long long>(number));
    } else {
        // The fewest significant digits (of 15, 16 and 17) that read back as the same
        // number; 17 always do. std::to_chars would find the shortest itself, at the
        // cost of the same tables as from_chars.
        for (int digits = 15; digits <= 17; ++digits) {
            std::snprintf(text, sizeof(text), "%.*g", digits, number);
            if (std::strtod(text, nullptr) == number) break;
        }
    }
    out += text;
}

void dumpValue(const Json& value, std::string& out) {
    switch (value.type()) {
        case Json::Type::Null: out += "null"; break;
        case Json::Type::Bool: out += value.asBool() ? "true" : "false"; break;
        case Json::Type::Number: dumpNumber(value.asDouble(), out); break;
        case Json::Type::String: dumpString(value.asString(), out); break;
        case Json::Type::Array: {
            out += '[';
            bool first = true;
            for (const Json& item : value.items()) {
                if (!first) out += ',';
                first = false;
                dumpValue(item, out);
            }
            out += ']';
            break;
        }
        case Json::Type::Object: {
            out += '{';
            bool first = true;
            for (const auto& [key, member] : value.members()) {
                if (!first) out += ',';
                first = false;
                dumpString(key, out);
                out += ':';
                dumpValue(member, out);
            }
            out += '}';
            break;
        }
    }
}

}  // namespace

Json::Json(bool value) : type_(Type::Bool), bool_(value) {}
Json::Json(int value) : type_(Type::Number), number_(value) {}
Json::Json(int64_t value) : type_(Type::Number), number_(static_cast<double>(value)) {}
Json::Json(double value) : type_(Type::Number), number_(value) {}
Json::Json(const char* value) : type_(Type::String), string_(value != nullptr ? value : "") {}
Json::Json(std::string value) : type_(Type::String), string_(std::move(value)) {}

Json Json::array() {
    Json value;
    value.type_ = Type::Array;
    return value;
}

Json Json::object() {
    Json value;
    value.type_ = Type::Object;
    return value;
}

Json Json::parse(std::string_view text, bool* ok) {
    Json value;
    const bool parsed = Parser(text).document(value);
    if (ok != nullptr) *ok = parsed;
    return parsed ? value : Json();
}

bool Json::asBool(bool fallback) const {
    return isBool() ? bool_ : fallback;
}

int64_t Json::asInt(int64_t fallback) const {
    if (!isNumber()) return fallback;
    // Converting an out-of-range double is undefined, so clamp. 2^63 itself does
    // not fit; every double below it does.
    constexpr double kLimit = 9223372036854775808.0;
    if (number_ >= kLimit) return INT64_MAX;
    if (number_ <= -kLimit) return INT64_MIN;
    return static_cast<int64_t>(number_);
}

double Json::asDouble(double fallback) const {
    return isNumber() ? number_ : fallback;
}

const std::string& Json::asString() const {
    return isString() ? string_ : nullValue().string_;
}

size_t Json::size() const {
    return isArray() ? items_.size() : isObject() ? members_.size() : 0;
}

const Json& Json::operator[](size_t index) const {
    return index < items_.size() ? items_[index] : nullValue();
}

const Json& Json::operator[](std::string_view key) const {
    for (const auto& member : members_) {
        if (member.first == key) return member.second;
    }
    return nullValue();
}

bool Json::has(std::string_view key) const {
    for (const auto& member : members_) {
        if (member.first == key) return true;
    }
    return false;
}

const std::vector<Json>& Json::items() const {
    return items_;
}

const std::vector<std::pair<std::string, Json>>& Json::members() const {
    return members_;
}

Json& Json::push(Json value) {
    if (isArray()) items_.push_back(std::move(value));
    return *this;
}

Json& Json::set(std::string key, Json value) {
    if (!isObject()) return *this;
    for (auto& member : members_) {
        if (member.first == key) {
            member.second = std::move(value);
            return *this;
        }
    }
    members_.emplace_back(std::move(key), std::move(value));
    return *this;
}

std::string Json::dump() const {
    std::string out;
    dumpValue(*this, out);
    return out;
}

}  // namespace core
