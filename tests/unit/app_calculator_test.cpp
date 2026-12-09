// The calculator's decimal arithmetic and key logic.
#include <string>

#include "apps/calculator/engine.h"
#include "test.h"

namespace {

using namespace app::calculator;

// Presses keys: digits, '.', + - * /, '=', '%', 'n' (+/-), 'c' (clear), '<' (backspace).
void press(Engine& e, const char* keys) {
    for (const char* k = keys; *k != '\0'; ++k) {
        switch (*k) {
            case '+': e.op(Op::Add); break;
            case '-': e.op(Op::Subtract); break;
            case '*': e.op(Op::Multiply); break;
            case '/': e.op(Op::Divide); break;
            case '=': e.equals(); break;
            case '%': e.percent(); break;
            case 'n': e.negate(); break;
            case 'c': e.clear(); break;
            case '<': e.backspace(); break;
            case '.': e.point(); break;
            default: e.digit(*k - '0');
        }
    }
}

std::string run(const char* keys) {
    Engine e;
    press(e, keys);
    return e.error() ? "error" : e.display();
}

std::string text(const Decimal& d, int digits = 16) { return formatDecimal(d, digits); }
Decimal dec(const char* s) { return parseDecimal(s); }

}  // namespace

TEST(calc_decimal_is_canonical) {
    CHECK(dec("1.50") == dec("1.5"));
    CHECK(dec("-0") == Decimal{});
    CHECK(dec("100") == makeDecimal(1, 2));
    CHECK_EQ(dec("0.001").exponent, -3);
    CHECK_EQ(text(dec("-12.50")), "-12.5");
    // More digits than a mantissa holds: rounded, not wrapped.
    CHECK_EQ(text(dec("12345678901234567890123"), 30), "12,345,678,901,234,570,000,000");
}

TEST(calc_decimal_adds_exactly) {
    CHECK_EQ(text(add(dec("0.1"), dec("0.2"))), "0.3");
    CHECK_EQ(text(add(dec("0.7"), dec("0.1"))), "0.8");
    CHECK_EQ(text(subtract(dec("1"), dec("0.9"))), "0.1");
    CHECK_EQ(text(subtract(dec("0.3"), dec("0.1"))), "0.2");
    CHECK_EQ(text(add(dec("999999999999"), dec("1"))), "1,000,000,000,000");
    CHECK_EQ(text(subtract(dec("5"), dec("8"))), "-3");
    CHECK_EQ(text(add(dec("-5"), dec("5"))), "0");
    CHECK(!add(dec("-5"), dec("5")).negative);
    CHECK_EQ(text(add(dec("123456789012"), dec("0.0001"))), "123,456,789,012.0001");
    // Far apart: the small one is below the sixteenth digit and rounds away.
    CHECK_EQ(text(add(makeDecimal(1, 30), dec("1")), 40), text(makeDecimal(1, 30), 40));
}

TEST(calc_decimal_multiplies_and_divides) {
    CHECK_EQ(text(multiply(dec("1.1"), dec("1.1"))), "1.21");
    CHECK_EQ(text(multiply(dec("0.1"), dec("3"))), "0.3");
    CHECK_EQ(text(multiply(dec("-4"), dec("2.5"))), "-10");
    CHECK_EQ(text(multiply(dec("99999999"), dec("99999999"))), "9,999,999,800,000,001");
    // 32 digits of product rounded to 16.
    CHECK_EQ(text(multiply(dec("9999999999999999"), dec("9999999999999999")), 40),
             "99,999,999,999,999,980,000,000,000,000,000");
    CHECK_EQ(text(multiply(dec("0"), dec("-7"))), "0");

    Decimal q;
    CHECK(divide(dec("1"), dec("8"), q));
    CHECK_EQ(text(q), "0.125");
    CHECK(divide(dec("1"), dec("3"), q));
    CHECK_EQ(text(q, 17), "0.3333333333333333");
    CHECK(divide(dec("2"), dec("3"), q));
    CHECK_EQ(text(q, 17), "0.6666666666666667");
    CHECK(divide(dec("-10"), dec("4"), q));
    CHECK_EQ(text(q), "-2.5");
    CHECK(divide(dec("1000000"), dec("0.001"), q));
    CHECK_EQ(text(q), "1,000,000,000");
    CHECK(!divide(dec("1"), dec("0"), q));
    CHECK(divide(dec("0"), dec("5"), q));
    CHECK(q.isZero());
}

TEST(calc_format_rounds_to_the_display) {
    CHECK_EQ(text(dec("1234567.891"), 12), "1,234,567.891");
    CHECK_EQ(text(dec("0.123456789012345"), 12), "0.12345678901");
    CHECK_EQ(text(dec("0.000000000004"), 12), "0");
    CHECK_EQ(text(dec("0.000000000005"), 12), "0.00000000001");
    CHECK_EQ(text(dec("-0.000000000001"), 12), "0");
    CHECK_EQ(text(dec("99999999999.95"), 12), "100,000,000,000");
    CHECK_EQ(text(dec("999999999999.4"), 12), "999,999,999,999");
    CHECK_EQ(text(dec("999999999999.5"), 12), "");   // carries into a 13th digit
    CHECK_EQ(text(dec("1000000000000"), 12), "");
    CHECK_EQ(text(dec("2.5"), 1), "3");
    CHECK_EQ(text(dec("-2.5"), 1), "-3");
}

TEST(calc_entry) {
    CHECK_EQ(run(""), "0");
    CHECK_EQ(run("007"), "7");
    CHECK_EQ(run("1234567"), "1,234,567");
    CHECK_EQ(run("."), "0.");
    CHECK_EQ(run("1.50"), "1.50");
    CHECK_EQ(run("1..5.2"), "1.52");
    CHECK_EQ(run("1234.5000"), "1,234.5000");
    CHECK_EQ(run("1234567890123456"), "123,456,789,012");  // twelve digits, the rest ignored
    CHECK_EQ(run("0.12345678901234"), "0.12345678901");
    CHECK_EQ(run("5n"), "-5");
    CHECK_EQ(run("5nn"), "5");
    CHECK_EQ(run("n"), "0");
    CHECK_EQ(run("0n5"), "-5");
    CHECK_EQ(run("1234n"), "-1,234");
}

TEST(calc_backspace) {
    CHECK_EQ(run("123<"), "12");
    CHECK_EQ(run("1.5<"), "1.");
    CHECK_EQ(run("1.5<<"), "1");
    CHECK_EQ(run("1<"), "0");
    CHECK_EQ(run("1<<<2"), "2");
    CHECK_EQ(run("5n<"), "0");
    CHECK_EQ(run("2+3=<"), "5");  // a result is not edited
    CHECK_EQ(run("12+34<="), "15");
}

TEST(calc_basic_operations) {
    CHECK_EQ(run("2+3="), "5");
    CHECK_EQ(run("2-3="), "-1");
    CHECK_EQ(run("6*7="), "42");
    CHECK_EQ(run("1/8="), "0.125");
    CHECK_EQ(run(".1+.2="), "0.3");
    CHECK_EQ(run("1.1*1.1="), "1.21");
    CHECK_EQ(run("1/3*3="), "1");
    CHECK_EQ(run("2/3="), "0.66666666667");
    CHECK_EQ(run("999999*999999="), "999,998,000,001");
    CHECK_EQ(run("5n*3="), "-15");
    CHECK_EQ(run("5*3n="), "-15");
    CHECK_EQ(run("5="), "5");
    CHECK_EQ(run("5.="), "5");
}

TEST(calc_chains_run_immediately) {
    CHECK_EQ(run("2+3*"), "5");       // the sum shows as soon as the next operator is pressed
    CHECK_EQ(run("2+3*4="), "20");    // no precedence
    CHECK_EQ(run("10-2-3-1="), "4");
    CHECK_EQ(run("2+*3="), "6");      // a second operator replaces the first
    CHECK_EQ(run("2+3=*4="), "20");   // a result is the next first operand
    CHECK_EQ(run("2+3=7"), "7");      // a digit after = starts over
    CHECK_EQ(run("2+3=7+1="), "8");
    CHECK_EQ(run("8/2/2="), "2");
}

TEST(calc_repeated_equals) {
    CHECK_EQ(run("2+3=="), "8");
    CHECK_EQ(run("2+3==="), "11");
    CHECK_EQ(run("2*3==="), "54");
    CHECK_EQ(run("100/2==="), "12.5");
    CHECK_EQ(run("5+="), "10");       // the first operand is used twice
    CHECK_EQ(run("5+=="), "15");
    CHECK_EQ(run("2+3=4="), "7");     // the last operation applied to a new number
    CHECK_EQ(run("2+3=+"), "5");
    CHECK_EQ(run("2+3=+1=="), "7");
}

TEST(calc_percent) {
    CHECK_EQ(run("50%"), "0.5");
    CHECK_EQ(run("200+10%"), "20");   // ten percent of the first operand
    CHECK_EQ(run("200+10%="), "220");
    CHECK_EQ(run("200-25%="), "150");
    CHECK_EQ(run("200*10%"), "0.1");
    CHECK_EQ(run("200*10%="), "20");
    CHECK_EQ(run("200/50%="), "400");
    CHECK_EQ(run("200+%="), "600");   // 200 % of 200
    CHECK_EQ(run("50%%"), "0.005");
    CHECK_EQ(run("50%7"), "7");
    // A percentage too long for the display is an error, like any other result.
    CHECK_EQ(run("99999999+99999999%"), "error");
    CHECK_EQ(run("99999999+99999999%5"), "5");
}

TEST(calc_sign_of_second_operand) {
    CHECK_EQ(run("5+n"), "-0");
    CHECK_EQ(run("5+n3="), "2");
    CHECK_EQ(run("5+3=n"), "-8");
    CHECK_EQ(run("5+3=n+1="), "-7");
    CHECK_EQ(run("200+10%n="), "180");
}

TEST(calc_clear) {
    Engine e;
    CHECK(!e.clearsEntry());
    press(e, "5");
    CHECK(e.clearsEntry());
    press(e, "+3");
    CHECK(e.clearsEntry());
    press(e, "c");  // C: only the entry
    CHECK_EQ(e.display(), "0");
    CHECK(!e.clearsEntry());
    CHECK(e.highlighted() == Op::Add);
    press(e, "4=");
    CHECK_EQ(e.display(), "9");
    CHECK(e.clearsEntry());
    press(e, "c");
    CHECK_EQ(e.display(), "0");
    press(e, "=");  // the repeat survives C ...
    CHECK_EQ(e.display(), "4");
    press(e, "cc=");  // ... but not AC
    CHECK_EQ(e.display(), "0");

    CHECK_EQ(run("5+3cc2="), "2");
    // C after an operator stands for an operand of 0, as on iOS: the operator
    // stays lit and = completes it with that 0 (not with the 5, as "5 + =" does).
    CHECK_EQ(run("5+c="), "5");
    CHECK_EQ(run("5+="), "10");
    CHECK_EQ(run("5*c="), "0");
    CHECK_EQ(run("5+3c="), "5");
    CHECK_EQ(run("5+3c2="), "7");
    Engine pending;
    press(pending, "5+c");
    CHECK_EQ(pending.display(), "0");
    CHECK(pending.highlighted() == Op::Add);
    CHECK(!pending.clearsEntry());  // the key reads AC: once more clears everything
    CHECK_EQ(run("0"), "0");
    Engine zero;
    press(zero, "0");
    CHECK(zero.clearsEntry());
}

TEST(calc_operator_highlight) {
    Engine e;
    CHECK(e.highlighted() == Op::None);
    press(e, "5*");
    CHECK(e.highlighted() == Op::Multiply);
    press(e, "-");
    CHECK(e.highlighted() == Op::Subtract);
    press(e, "3");
    CHECK(e.highlighted() == Op::None);
    press(e, "/");
    CHECK(e.highlighted() == Op::Divide);
    CHECK_EQ(e.display(), "2");
    press(e, "%");
    CHECK(e.highlighted() == Op::None);
    press(e, "=");
    CHECK(e.highlighted() == Op::None);
}

TEST(calc_errors) {
    CHECK_EQ(run("5/0="), "error");
    CHECK_EQ(run("5/0+"), "error");
    CHECK_EQ(run("0/0="), "error");
    CHECK_EQ(run("5/0=+*="), "error");   // only a digit or AC leaves the error
    CHECK_EQ(run("5/0=+3="), "3");
    CHECK_EQ(run("5/0=n%<"), "error");
    CHECK_EQ(run("5/0=7"), "7");
    CHECK_EQ(run("5/0=.5"), "0.5");
    CHECK_EQ(run("5/0=c"), "0");
    CHECK_EQ(run("5/0=7+1="), "8");      // and nothing of the old sum is left
    CHECK_EQ(run("999999999999+1="), "error");
    CHECK_EQ(run("999999*999999*10="), "error");
    CHECK_EQ(run("999999999999n-1="), "error");
    Engine e;
    press(e, "5/0=");
    CHECK(e.error());
    CHECK(e.display().empty());
    CHECK(!e.clearsEntry());
    CHECK(e.highlighted() == Op::None);
}

TEST(calc_tiny_results_do_not_run_away) {
    Engine e;
    press(e, "1/999999999999=");
    for (int i = 0; i < 200; ++i) e.equals();
    CHECK(!e.error());
    CHECK_EQ(e.display(), "0");
}
