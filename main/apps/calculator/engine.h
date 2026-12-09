// The calculator's arithmetic and key logic, free of any UI so it can be tested
// on its own. Numbers are decimal floating point (16 significant digits), so
// 0.1 + 0.2 is 0.3 and 1 / 3 x 3 reads 1.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace app::calculator {

// value = (negative ? -1 : 1) x mantissa x 10^exponent. Canonical: the mantissa is
// below 10^16 and has no trailing zeros; zero is {0, 0, false}.
struct Decimal {
    uint64_t mantissa = 0;
    int exponent = 0;
    bool negative = false;

    bool isZero() const { return mantissa == 0; }
    bool operator==(const Decimal&) const = default;
};

Decimal makeDecimal(int64_t value, int exponent = 0);
Decimal add(const Decimal& a, const Decimal& b);
Decimal subtract(const Decimal& a, const Decimal& b);
Decimal multiply(const Decimal& a, const Decimal& b);
// False when b is zero.
bool divide(const Decimal& a, const Decimal& b, Decimal& out);
// Reads "-12.50": an optional sign, digits, an optional point and more digits.
Decimal parseDecimal(std::string_view text);
// "1,234.5": rounded (half away from zero) to at most maxDigits digits in all,
// with thousands separators. Empty when the integer part alone has more digits.
std::string formatDecimal(const Decimal& value, int maxDigits);

enum class Op : uint8_t { None, Add, Subtract, Multiply, Divide };

// What the keys do, as on the iOS calculator: operations run as they are chained
// (2 + 3 x 4 = is 20), = repeats the last operation, % takes a percentage of the
// first operand after + and -.
class Engine {
public:
    // The most digits a number may have, typed or shown: what fits the display.
    static constexpr int kMaxDigits = 12;

    void digit(int d);  // 0..9
    void point();
    void op(Op op);
    void equals();
    void percent();
    void negate();
    // "C" while there is an entry to clear (the pending operation survives),
    // otherwise "AC": everything.
    void clear();
    void backspace();  // removes the last digit typed; results are left alone

    // The number on the display, e.g. "-1,234.50" or "0."; empty in the error state.
    std::string display() const;
    // Division by zero, or a result with more than kMaxDigits integer digits.
    bool error() const { return error_; }
    // The operator to highlight: the pending one, until its second operand is begun.
    Op highlighted() const { return operandReady() ? Op::None : pending_; }
    bool clearsEntry() const;  // the clear key reads "C"

private:
    Decimal acc_;          // first operand of the pending operation
    Decimal value_;        // what the display shows when no digits are being typed
    std::string entry_;    // digits being typed, as typed ("-0.50")
    Decimal lastOperand_;  // for a repeated =
    Op pending_ = Op::None;
    Op lastOp_ = Op::None;
    bool entering_ = false;
    bool operand_ = false;  // value_ is the second operand (after % or +/-)
    bool error_ = false;

    bool operandReady() const { return entering_ || operand_; }
    Decimal current() const;
    bool apply(Op op, const Decimal& a, const Decimal& b, Decimal& out) const;
    void show(const Decimal& value);
    void fail();
    void beginEntry();
};

}  // namespace app::calculator
