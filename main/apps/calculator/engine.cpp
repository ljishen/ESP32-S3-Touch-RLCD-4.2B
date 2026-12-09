#include "apps/calculator/engine.h"

#include <algorithm>

namespace app::calculator {

namespace {

constexpr int kPrecision = 16;  // significant digits kept
// Numbers this far below one are zero for a twelve-digit display, and stopping
// there keeps the exponent bounded however long a chain of divisions runs.
constexpr int kMinMagnitude = -40;

constexpr uint64_t pow10(int n) {
    uint64_t p = 1;
    while (n-- > 0) p *= 10;
    return p;
}
constexpr uint64_t kLimit = pow10(kPrecision);

int digitCount(uint64_t m) {
    int n = 0;
    for (; m != 0; m /= 10) ++n;
    return n;
}

// Drops the last `count` digits of m, rounding half up. m may be any uint64.
uint64_t dropDigits(uint64_t m, int count) {
    if (count <= 0) return m;
    if (count > 19) return 0;
    uint64_t unit = pow10(count);
    return m / unit + (m % unit >= unit / 2 ? 1 : 0);
}

// Brings any mantissa (below 2^64) into canonical form.
Decimal normalized(uint64_t m, int exponent, bool negative) {
    int extra = digitCount(m) - kPrecision;
    if (extra > 0) {
        m = dropDigits(m, extra);
        exponent += extra;
    }
    if (m == 0 || digitCount(m) + exponent < kMinMagnitude) return {};
    while (m % 10 == 0) {
        m /= 10;
        ++exponent;
    }
    return {m, exponent, negative};
}

// The integer part's digits with a comma before every third from the right.
std::string grouped(std::string_view digits) {
    std::string out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return out;
}

}  // namespace

Decimal makeDecimal(int64_t value, int exponent) {
    bool negative = value < 0;
    uint64_t magnitude = negative ? 0 - static_cast<uint64_t>(value) : static_cast<uint64_t>(value);
    return normalized(magnitude, exponent, negative);
}

Decimal add(const Decimal& a, const Decimal& b) {
    if (a.isZero()) return b;
    if (b.isZero()) return a;
    const Decimal& hi = a.exponent >= b.exponent ? a : b;
    const Decimal& lo = a.exponent >= b.exponent ? b : a;
    // Bring both to one exponent: scale the coarser one up as far as 18 digits
    // allow, and round the finer one down by whatever gap is left.
    int gap = hi.exponent - lo.exponent;
    int up = std::min(gap, 18 - digitCount(hi.mantissa));
    uint64_t x = hi.mantissa * pow10(up);
    uint64_t y = dropDigits(lo.mantissa, gap - up);
    int exponent = hi.exponent - up;
    if (hi.negative == lo.negative) return normalized(x + y, exponent, hi.negative);
    if (x >= y) return normalized(x - y, exponent, hi.negative);
    return normalized(y - x, exponent, lo.negative);
}

Decimal subtract(const Decimal& a, const Decimal& b) {
    Decimal negated = b;
    negated.negative = !b.negative && !b.isZero();
    return add(a, negated);
}

Decimal multiply(const Decimal& a, const Decimal& b) {
    // The product has up to 32 digits: built in two base-10^16 halves from
    // base-10^8 limbs, none of which can overflow 64 bits.
    constexpr uint64_t kHalf = pow10(8);
    uint64_t a1 = a.mantissa / kHalf, a0 = a.mantissa % kHalf;
    uint64_t b1 = b.mantissa / kHalf, b0 = b.mantissa % kHalf;
    uint64_t mid = a1 * b0 + a0 * b1;
    uint64_t low = a0 * b0 + mid % kHalf * kHalf;
    uint64_t high = a1 * b1 + mid / kHalf + low / kLimit;
    low %= kLimit;
    bool negative = a.negative != b.negative;
    int exponent = a.exponent + b.exponent;
    if (high == 0) return normalized(low, exponent, negative);
    int shift = digitCount(high);  // digits of `low` that fall off the end
    uint64_t unit = pow10(shift);
    uint64_t m = high * pow10(kPrecision - shift) + low / unit;
    if (low % unit * 2 >= unit) ++m;
    return normalized(m, exponent + shift, negative);
}

bool divide(const Decimal& a, const Decimal& b, Decimal& out) {
    if (b.isZero()) return false;
    // Long division to 18 digits: two more than are kept, which is enough to
    // round on.
    uint64_t q = a.mantissa / b.mantissa;
    uint64_t r = a.mantissa % b.mantissa;
    int exponent = a.exponent - b.exponent;
    while (r != 0 && q < pow10(17)) {
        r *= 10;
        q = q * 10 + r / b.mantissa;
        r %= b.mantissa;
        --exponent;
    }
    out = normalized(q, exponent, a.negative != b.negative);
    return true;
}

Decimal parseDecimal(std::string_view text) {
    uint64_t m = 0;
    int exponent = 0;
    bool negative = false, fraction = false;
    for (char ch : text) {
        if (ch == '-') {
            negative = true;
        } else if (ch == '.') {
            fraction = true;
        } else if (ch >= '0' && ch <= '9') {
            if (m < pow10(18)) {
                m = m * 10 + static_cast<uint64_t>(ch - '0');
                if (fraction) --exponent;
            } else if (!fraction) {
                ++exponent;  // past eighteen digits a digit only scales the number
            }
        }
    }
    return normalized(m, exponent, negative);
}

std::string formatDecimal(const Decimal& value, int maxDigits) {
    Decimal v = value;
    int integerDigits = digitCount(v.mantissa) + v.exponent;
    if (integerDigits > maxDigits) return {};
    // "0" before the point takes a place too.
    int places = maxDigits - std::max(integerDigits, 1);
    if (-v.exponent > places) {
        v = normalized(dropDigits(v.mantissa, -v.exponent - places), -places, v.negative);
        // Rounding 999,999,999,999.9 carries into a thirteenth digit.
        if (digitCount(v.mantissa) + v.exponent > maxDigits) return {};
    }
    if (v.isZero()) return "0";

    std::string digits = std::to_string(v.mantissa);
    int count = static_cast<int>(digits.size());
    std::string whole, fraction;
    if (v.exponent >= 0) {
        whole = digits + std::string(static_cast<size_t>(v.exponent), '0');
    } else if (count > -v.exponent) {
        whole = digits.substr(0, static_cast<size_t>(count + v.exponent));
        fraction = digits.substr(static_cast<size_t>(count + v.exponent));
    } else {
        whole = "0";
        fraction = std::string(static_cast<size_t>(-v.exponent - count), '0') + digits;
    }
    std::string out = v.negative ? "-" : "";
    out += grouped(whole);
    if (!fraction.empty()) out += "." + fraction;
    return out;
}

Decimal Engine::current() const {
    return entering_ ? parseDecimal(entry_) : value_;
}

bool Engine::apply(Op op, const Decimal& a, const Decimal& b, Decimal& out) const {
    switch (op) {
        case Op::Add: out = add(a, b); break;
        case Op::Subtract: out = subtract(a, b); break;
        case Op::Multiply: out = multiply(a, b); break;
        case Op::Divide:
            if (!divide(a, b, out)) return false;
            break;
        case Op::None: out = b; break;
    }
    return !formatDecimal(out, kMaxDigits).empty();
}

void Engine::show(const Decimal& value) {
    value_ = value;
    entering_ = false;
    operand_ = false;
}

void Engine::fail() {
    *this = Engine{};
    error_ = true;
}

void Engine::beginEntry() {
    if (error_) *this = Engine{};
    if (!entering_) {
        entry_ = "0";
        entering_ = true;
    }
}

void Engine::digit(int d) {
    beginEntry();
    auto digits = std::count_if(entry_.begin(), entry_.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
    if (entry_ == "0" || entry_ == "-0") {
        entry_.back() = static_cast<char>('0' + d);
    } else if (digits < kMaxDigits) {
        entry_ += static_cast<char>('0' + d);
    }
}

void Engine::point() {
    beginEntry();
    if (entry_.find('.') == std::string::npos) entry_ += '.';
}

void Engine::op(Op op) {
    if (error_) return;
    if (pending_ == Op::None) {
        acc_ = current();
    } else if (operandReady()) {
        if (!apply(pending_, acc_, current(), acc_)) return fail();
    }
    show(acc_);
    pending_ = op;
    lastOp_ = Op::None;
}

void Engine::equals() {
    if (error_) return;
    Decimal result = current();
    if (pending_ != Op::None) {
        // "5 + =" uses the first operand twice: it is still what the display shows.
        lastOperand_ = current();
        lastOp_ = pending_;
        pending_ = Op::None;
        if (!apply(lastOp_, acc_, lastOperand_, result)) return fail();
    } else if (lastOp_ != Op::None) {
        if (!apply(lastOp_, current(), lastOperand_, result)) return fail();
    }
    show(result);
}

void Engine::percent() {
    if (error_) return;
    Decimal hundredth = multiply(current(), makeDecimal(1, -2));
    bool ofFirst = pending_ == Op::Add || pending_ == Op::Subtract;
    Decimal result;
    if (!apply(Op::None, {}, ofFirst ? multiply(acc_, hundredth) : hundredth, result)) return fail();
    show(result);
    operand_ = pending_ != Op::None;
}

void Engine::negate() {
    if (error_) return;
    if (entering_) {
        if (entry_.front() == '-') {
            entry_.erase(0, 1);
        } else {
            entry_.insert(0, 1, '-');
        }
    } else if (pending_ != Op::None && !operand_) {
        // The sign of the operand about to be typed, not of the first one.
        entry_ = "-0";
        entering_ = true;
    } else {
        value_.negative = !value_.negative && !value_.isZero();
    }
}

void Engine::clear() {
    if (!clearsEntry()) {
        *this = Engine{};
        return;
    }
    show({});
}

void Engine::backspace() {
    if (!entering_) return;
    entry_.pop_back();
    if (entry_.empty() || entry_ == "-") entry_ = "0";
}

bool Engine::clearsEntry() const {
    return !error_ && (operandReady() || !value_.isZero());
}

std::string Engine::display() const {
    if (error_) return {};
    if (!entering_) return formatDecimal(value_, kMaxDigits);
    size_t point = entry_.find('.');
    size_t start = entry_.front() == '-' ? 1 : 0;
    std::string_view whole = std::string_view(entry_).substr(start, point == std::string::npos ? point : point - start);
    std::string out = entry_.substr(0, start) + grouped(whole);
    if (point != std::string::npos) out += entry_.substr(point);
    return out;
}

}  // namespace app::calculator
