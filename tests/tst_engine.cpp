#include "core/Environment.h"
#include "core/Expression.h"
#include "core/Lexer.h"

#include <QTest>

#include <cmath>
#include <numbers>

using namespace Qt::StringLiterals;

class TestEngine : public QObject
{
    Q_OBJECT

    Environment env;

    // As a double, which QCOMPARE compares to a few digits; exact() keeps
    // all of them.
    double eval(const QString &text) { return num::toDouble(value(text).number()); }
    Number exact(const QString &text) { return value(text).number(); }

    Value value(const QString &text) { return parseStatement(text, env.callPredicate()).expr->evaluate(env); }

    // The elements of a vector the text gives.
    QList<Number> vec(const QString &text)
    {
        const Value result = value(text);
        if (!result.isArray())
            qWarning() << text << "is not a vector";
        return result.elements();
    }

    QString errorOf(const QString &text, int *position = nullptr)
    {
        try {
            value(text);
        } catch (const CalcError &error) {
            if (position)
                *position = error.position;
            return error.message;
        }
        return {};
    }

private slots:
    void init()
    {
        env = Environment();
    }

    void lexesNumbers()
    {
        const QList<Token> tokens = tokenize(u"1.5e3 .5 0x1F 0b101 0o17 2e"_s);
        QCOMPARE(tokens.size(), 8);
        QCOMPARE(tokens[0].value, 1500.0);
        QCOMPARE(tokens[1].value, 0.5);
        QCOMPARE(tokens[2].value, 31.0);
        QCOMPARE(tokens[3].value, 5.0);
        QCOMPARE(tokens[4].value, 15.0);
        // "2e" is 2 times e, not an exponent without digits.
        QCOMPARE(tokens[5].value, 2.0);
        QCOMPARE(tokens[6].type, Token::Identifier);
        QCOMPARE(tokens[6].text, u"e"_s);
        QCOMPARE(tokens[7].type, Token::End);
    }

    void lexesOperatorsAndKeywords()
    {
        const QList<Token> tokens = tokenize(u"a ** b << 1 mod 2 != x"_s);
        QCOMPARE(tokens[1].text, u"^"_s);
        QCOMPARE(tokens[3].text, u"<<"_s);
        QCOMPARE(tokens[5].type, Token::Operator);
        QCOMPARE(tokens[5].text, u"mod"_s);
        QCOMPARE(tokens[7].text, u"!="_s);
    }

    void lexesEntryNames()
    {
        const QList<Token> tokens = tokenize(u"$12x + $3"_s);
        QCOMPARE(tokens[0].type, Token::Identifier);
        QCOMPARE(tokens[0].text, u"$12"_s);
        QCOMPARE(tokens[1].text, u"x"_s);
        QCOMPARE(tokens[3].text, u"$3"_s);
        QCOMPARE(errorOf(u"$3 = 1"_s), u"$3 cannot be assigned"_s);
        QCOMPARE(errorOf(u"$1(x) = x"_s), u"$1 cannot be defined"_s);
        QCOMPARE(errorOf(u"f($1) = 1"_s), u"$1 cannot be a parameter"_s);
        QCOMPARE(errorOf(u"2 $"_s), u"Expected an entry number after $"_s);
        // The assignments at the start, and what they assign.
        const Statement statement = parseStatement(u"a = b = 2 + 1"_s);
        QCOMPARE(statement.targets.size(), 2);
        QCOMPARE(statement.targets[1].name, u"b"_s);
        QCOMPARE(statement.targets[1].position, 4);
        Environment env;
        QCOMPARE(statement.value->evaluate(env).number(), 3.0);
        QVERIFY(!env.hasVariable(u"a"_s));
        QCOMPARE(statement.expr->evaluate(env).number(), 3.0);
        QCOMPARE(env.variable(u"a"_s).number(), 3.0);
    }

    void lenientLexingMarksUnknownCharacters()
    {
        QVERIFY_THROWS_EXCEPTION(CalcError, tokenize(u"1 $ 2"_s));
        const QList<Token> tokens = tokenize(u"1 $ 2"_s, true);
        QCOMPARE(tokens[1].type, Token::Unknown);
        QCOMPARE(tokens[1].position, 2);
        // A prefix without digits, as while typing 0xFF.
        QVERIFY_THROWS_EXCEPTION(CalcError, tokenize(u"0x"_s));
        const QList<Token> half = tokenize(u"0x + 1"_s, true);
        QCOMPARE(half[0].type, Token::Unknown);
        QCOMPARE(half[0].length, 2);
        QCOMPARE(half[1].text, u"+"_s);
    }

    void arithmetic()
    {
        QCOMPARE(eval(u"1 + 2 * 3"_s), 7.0);
        QCOMPARE(eval(u"(1 + 2) * 3"_s), 9.0);
        QCOMPARE(eval(u"7 / 2"_s), 3.5);
        QCOMPARE(eval(u"2 ^ 10"_s), 1024.0);
        QCOMPARE(eval(u"10 mod 3"_s), 1.0);
        QCOMPARE(eval(u"10 % 3"_s), 1.0);
        QCOMPARE(eval(u"7 div 2"_s), 3.0);
        QCOMPARE(eval(u"-7 div 2"_s), -3.0);
        QCOMPARE(eval(u"3 × 4 ÷ 2"_s), 6.0);
    }

    void precedence()
    {
        QCOMPARE(eval(u"-2^2"_s), -4.0);
        QCOMPARE(eval(u"2^3^2"_s), 512.0);
        QCOMPARE(eval(u"2^-1"_s), 0.5);
        QCOMPARE(eval(u"2^3!"_s), 64.0);
        QCOMPARE(eval(u"1 + 2 == 3"_s), 1.0);
        QCOMPARE(eval(u"1 < 2 and 2 < 3"_s), 1.0);
        QCOMPARE(eval(u"1 + 1 << 2"_s), 8.0);
    }

    void implicitMultiplication()
    {
        env.setVariable(u"x"_s, 3);
        QCOMPARE(eval(u"2(3 + 4)"_s), 14.0);
        QCOMPARE(eval(u"2x"_s), 6.0);
        QCOMPARE(eval(u"(1 + 1)(2 + 2)"_s), 8.0);
        QCOMPARE(eval(u"2 pi"_s), 2 * std::numbers::pi);
        // A variable before a parenthesis multiplies; a function calls.
        QCOMPARE(eval(u"x(2)"_s), 6.0);
        QCOMPARE(eval(u"2 sin(0)"_s), 0.0);
    }

    void factorial()
    {
        QCOMPARE(eval(u"5!"_s), 120.0);
        QCOMPARE(eval(u"3!!"_s), 720.0);
        QCOMPARE(eval(u"0!"_s), 1.0);
        QVERIFY(num::fabs(eval(u"0.5!"_s) - num::sqrt(std::numbers::pi) / 2) < 1e-12);
        QCOMPARE(errorOf(u"(-1)!"_s), u"Factorial of a negative integer"_s);
    }

    void bitwise()
    {
        QCOMPARE(eval(u"0xF0 and 0x0F"_s), 0.0);
        QCOMPARE(eval(u"0xF0 | 0x0F"_s), 255.0);
        QCOMPARE(eval(u"0b1100 xor 0b1010"_s), 6.0);
        QCOMPARE(eval(u"1 shl 3"_s), 8.0);
        QCOMPARE(eval(u"256 >> 4"_s), 16.0);
        QCOMPARE(eval(u"~0"_s), -1.0);
        QCOMPARE(eval(u"not 5"_s), -6.0);
        QCOMPARE(errorOf(u"1.5 and 1"_s), u"Bitwise operations need integers"_s);
        // All 64 bits, exactly, where doubles stopped at 2^53.
        QCOMPARE(exact(u"0xffffffffffffffff and 0xff00000000000001"_s), num::fromText("18374686479671623681"));
        QCOMPARE(exact(u"1 << 63"_s), num::fromText("9223372036854775808"));
        QCOMPARE(exact(u"(2^53 + 1) xor 1"_s), num::fromText("9007199254740992"));
        QCOMPARE(exact(u"-1 >> 4"_s), Number(-1));
        QCOMPARE(exact(u"~0xffffffffffffffff"_s), Number(0));
        QCOMPARE(errorOf(u"2^64 or 1"_s), u"Bitwise operations need integers from -2^63 up to 2^64"_s);
    }

    void precision()
    {
        // Decimals as written: 0.1 is a tenth.
        QCOMPARE(exact(u"0.1 + 0.2 == 0.3"_s), Number(1));
        QCOMPARE(exact(u"1 - 0.9"_s), num::fromText("0.1"));
        // Whole numbers far past 2^53, and 50 digits of pi.
        QCOMPARE(exact(u"2^100"_s), num::fromText("1267650600228229401496703205376"));
        QCOMPARE(exact(u"25!"_s), num::fromText("15511210043330985984000000"));
        QCOMPARE(num::exactText(exact(u"pi"_s)).left(52), u"3.14159265358979323846264338327950288419716939937510"_s);
        QCOMPARE(num::exactText(exact(u"sqrt(2)"_s)).left(43), u"1.41421356237309504880168872420969807856967"_s);
        // What the digits of pi leave over is no result: sin(pi) is 0.
        QCOMPARE(exact(u"sin(pi)"_s), Number(0));
        QCOMPARE(exact(u"cos(pi / 2)"_s), Number(0));
        QCOMPARE(exact(u"tan(3 pi)"_s), Number(0));
        QCOMPARE(exact(u"sin(1e-70)"_s), num::fromText("1e-70"));
    }

    void variablesAndAssignment()
    {
        QCOMPARE(eval(u"x = 5"_s), 5.0);
        QCOMPARE(env.variable(u"x"_s).number(), 5.0);
        QCOMPARE(eval(u"a = b = 2"_s), 2.0);
        QCOMPARE(env.variable(u"a"_s).number(), 2.0);
        QCOMPARE(env.variable(u"b"_s).number(), 2.0);
        QCOMPARE(eval(u"x * 2 + a"_s), 12.0);
        QCOMPARE(eval(u"(y = 3) + y"_s), 6.0);
        QCOMPARE(errorOf(u"pi = 3"_s), u"pi is a constant"_s);
        QCOMPARE(errorOf(u"sin = 3"_s), u"sin is a function"_s);
        int position = -1;
        QCOMPARE(errorOf(u"1 + unknown"_s, &position), u"Unknown variable unknown"_s);
        QCOMPARE(position, 4);
    }

    void userFunctions()
    {
        const Statement definition = parseStatement(u"f(x, y) = x^2 + y"_s);
        QVERIFY(definition.isDefinition());
        QCOMPARE(definition.functionName, u"f"_s);
        QCOMPARE(definition.parameters, (QStringList{u"x"_s, u"y"_s}));
        QCOMPARE(definition.bodySource, u"x^2 + y"_s);
        env.defineFunction(u"f"_s, {definition.parameters, definition.expr, definition.bodySource});
        QCOMPARE(eval(u"f(3, 1)"_s), 10.0);
        // The parameter hides the variable of the same name, and only while called.
        env.setVariable(u"x"_s, 100);
        QCOMPARE(eval(u"f(2, 0) + x"_s), 104.0);
        QCOMPARE(errorOf(u"f(1)"_s), u"f takes 2 arguments"_s);
        env.setVariable(u"g"_s, 1);
        try {
            env.defineFunction(u"g"_s, {{u"x"_s}, definition.expr, {}});
            QFAIL("A variable's name was taken for a function");
        } catch (const CalcError &error) {
            QCOMPARE(error.message, u"g is a variable"_s);
        }

        const Statement recursive = parseStatement(u"r(n) = r(n + 1)"_s);
        env.defineFunction(u"r"_s, {recursive.parameters, recursive.expr, recursive.bodySource});
        QCOMPARE(errorOf(u"r(1)"_s), u"r calls itself too deeply"_s);
        QVERIFY_THROWS_EXCEPTION(CalcError, env.defineFunction(u"sin"_s, {{u"x"_s}, definition.expr, {}}));
        QVERIFY_THROWS_EXCEPTION(CalcError, parseStatement(u"f(x, x) = x"_s));
    }

    void builtinFunctions()
    {
        QCOMPARE(eval(u"sqrt(16)"_s), 4.0);
        QCOMPARE(eval(u"abs(-3)"_s), 3.0);
        QCOMPARE(eval(u"round(pi, 2)"_s), 3.14);
        QCOMPARE(eval(u"log(1000)"_s), 3.0);
        QCOMPARE(eval(u"log(2, 8)"_s), 3.0);
        QCOMPARE(eval(u"min(3, 1, 2)"_s), 1.0);
        QCOMPARE(eval(u"max(3, 1, 2)"_s), 3.0);
        QCOMPARE(eval(u"average(1, 2, 3, 4)"_s), 2.5);
        QCOMPARE(eval(u"median(5, 1, 3)"_s), 3.0);
        QCOMPARE(eval(u"gcd(12, 18)"_s), 6.0);
        QCOMPARE(eval(u"lcm(4, 6)"_s), 12.0);
        QCOMPARE(eval(u"binomial(5, 2)"_s), 10.0);
        QCOMPARE(eval(u"npr(5, 2)"_s), 20.0);
        QCOMPARE(eval(u"mask(0xABCD, 8)"_s), 0xCD);
        QCOMPARE(eval(u"hypot(3, 4)"_s), 5.0);
        QCOMPARE(errorOf(u"sin()"_s), u"sin takes one argument"_s);
        QCOMPARE(errorOf(u"log(1, 2, 3)"_s), u"log takes 1 to 2 arguments"_s);
        QCOMPARE(errorOf(u"nothing(1)"_s), u"Unknown function nothing"_s);
        QCOMPARE(errorOf(u"sqrt(-1)"_s), u"sqrt is not defined here"_s);
    }

    void angleUnits()
    {
        QVERIFY(num::fabs(eval(u"sin(pi / 2)"_s) - 1) < 1e-12);
        env.angleUnit = AngleUnit::Degrees;
        QVERIFY(num::fabs(eval(u"sin(90)"_s) - 1) < 1e-12);
        QVERIFY(num::fabs(eval(u"acos(0)"_s) - 90) < 1e-12);
        QVERIFY(num::fabs(eval(u"atan2(1, 1)"_s) - 45) < 1e-12);
    }

    void errors()
    {
        int position = -1;
        QCOMPARE(errorOf(u"1 / 0"_s, &position), u"Division by zero"_s);
        QCOMPARE(position, 2);
        QCOMPARE(errorOf(u"2 +"_s), u"Expression is incomplete"_s);
        QCOMPARE(errorOf(u"(1 + 2"_s), u"Expected )"_s);
        QCOMPARE(errorOf(u"1 + 2)"_s), u"Unexpected ')'"_s);
        QCOMPARE(errorOf(u"2 3"_s), u"Unexpected '3'"_s);
        QCOMPARE(errorOf(u"0 ^ -1"_s), u"Division by zero"_s);
    }

    void vectors()
    {
        using L = QList<Number>;
        // Ranges, as MATLAB's colon makes them.
        QCOMPARE(vec(u"1:5"_s), (L{1, 2, 3, 4, 5}));
        QCOMPARE(vec(u"0:0.25:1"_s), (L{0, 0.25, 0.5, 0.75, 1}));
        QCOMPARE(vec(u"5:-2:0"_s), (L{5, 3, 1}));
        QCOMPARE(vec(u"3:1"_s), L{});
        QCOMPARE(vec(u"0:0.1:1"_s).size(), 11);
        QCOMPARE(vec(u"0:0.1:1"_s).last(), 1.0);
        QCOMPARE(vec(u"1:2+2"_s), (L{1, 2, 3, 4}));
        // Brackets: commas or spaces between elements, vectors spliced in.
        QCOMPARE(vec(u"[1, 2, 3]"_s), (L{1, 2, 3}));
        QCOMPARE(vec(u"[1 2 3]"_s), (L{1, 2, 3}));
        QCOMPARE(vec(u"[1 -2]"_s), (L{1, -2}));
        QCOMPARE(vec(u"[1 - 2]"_s), L{-1});
        QCOMPARE(vec(u"[1-2]"_s), L{-1});
        QCOMPARE(vec(u"[0:2 5]"_s), (L{0, 1, 2, 5}));
        QCOMPARE(vec(u"[[1, 2], 3]"_s), (L{1, 2, 3}));
        QCOMPARE(vec(u"[]"_s), L{});
        QCOMPARE(vec(u"[(1 -2) 3]"_s), (L{-1, 3}));
        env.assign(u"a"_s, 4);
        QCOMPARE(vec(u"[2a a]"_s), (L{8, 4}));
        QCOMPARE(vec(u"[a (1)]"_s), (L{4, 1}));
        QCOMPARE(vec(u"[sqrt(a) 1]"_s), (L{2, 1}));
        // Element by element, a number going with every element.
        QCOMPARE(vec(u"[1 2 3] + 1"_s), (L{2, 3, 4}));
        QCOMPARE(vec(u"2 * [1 2]"_s), (L{2, 4}));
        QCOMPARE(vec(u"[1 2] .* [3 4]"_s), (L{3, 8}));
        QCOMPARE(vec(u"[3 8] ./ [3 4]"_s), (L{1, 2}));
        QCOMPARE(vec(u"(1:3).^2"_s), (L{1, 4, 9}));
        QCOMPARE(vec(u"2.^(1:3)"_s), (L{2, 4, 8}));
        QCOMPARE(vec(u"(1:3)^2"_s), (L{1, 4, 9}));
        QCOMPARE(vec(u"-[1 2]"_s), (L{-1, -2}));
        QCOMPARE(vec(u"[3 4]!"_s), (L{6, 24}));
        QCOMPARE(vec(u"(1:4) > 2"_s), (L{0, 0, 1, 1}));
        QCOMPARE(vec(u"(1:4) mod 2"_s), (L{1, 0, 1, 0}));
        // Division by zero in a vector is Inf, as in MATLAB.
        QVERIFY(num::isinf(vec(u"1 ./ [0 1]"_s).first()));
        QCOMPARE(errorOf(u"1 / 0"_s), u"Division by zero"_s);
        // Functions: each element, or all of them as the arguments.
        QCOMPARE(vec(u"abs([-1 2])"_s), (L{1, 2}));
        QCOMPARE(vec(u"atan2([0 1], 1)"_s).size(), 2);
        QVERIFY(num::isnan(vec(u"sqrt([-1 4])"_s).first()));
        QCOMPARE(eval(u"sum(1:10)"_s), 55.0);
        QCOMPARE(eval(u"max([3 9 2], 4)"_s), 9.0);
        QCOMPARE(eval(u"mean([1 2 3 6])"_s), 3.0);
        QCOMPARE(eval(u"sum([])"_s), 0.0);
        QCOMPARE(eval(u"prod(1:5)"_s), 120.0);
        QCOMPARE(eval(u"gcd([12 18])"_s), 6.0);
        QCOMPARE(eval(u"length(0:0.5:2)"_s), 5.0);
        QCOMPARE(eval(u"length(7)"_s), 1.0);
        QCOMPARE(vec(u"linspace(0, 1, 5)"_s), (L{0, 0.25, 0.5, 0.75, 1}));
        QCOMPARE(vec(u"linspace(0, 1)"_s).size(), 100);
        QCOMPARE(vec(u"cumsum(1:4)"_s), (L{1, 3, 6, 10}));
        QCOMPARE(vec(u"cumprod(1:4)"_s), (L{1, 2, 6, 24}));
        QCOMPARE(vec(u"diff([1 4 9])"_s), (L{3, 5}));
        QCOMPARE(vec(u"sort([3 1 2])"_s), (L{1, 2, 3}));
        QCOMPARE(vec(u"flip(1:3)"_s), (L{3, 2, 1}));
        QCOMPARE(eval(u"dot([1 2 3], [4 5 6])"_s), 32.0);
        QCOMPARE(vec(u"cross([1 0 0], [0 1 0])"_s), (L{0, 0, 1}));
        QCOMPARE(eval(u"norm([3 4])"_s), 5.0);
        // User functions take vectors through their bodies.
        env.defineFunction(u"sq"_s, {{u"t"_s}, parseExpression(u"t^2 + 1"_s), u"t^2 + 1"_s});
        QCOMPARE(vec(u"sq(1:3)"_s), (L{2, 5, 10}));
        QCOMPARE(vec(u"v = 1:3"_s), (L{1, 2, 3}));
        QCOMPARE(vec(u"v * 2"_s), (L{2, 4, 6}));

        int position = -1;
        QCOMPARE(errorOf(u"[1 2] * [3 4]"_s, &position),
                 u"The sizes do not fit, 1×2 times 1×2: use .* to multiply element by element"_s);
        QCOMPARE(position, 6);
        QCOMPARE(errorOf(u"[1 2] / [3 4]"_s), u"Use ./ to divide vectors element by element"_s);
        QCOMPARE(errorOf(u"[1 2] ^ [3 4]"_s), u"Use .^ to raise vectors element by element"_s);
        QCOMPARE(errorOf(u"[1 2] + [1 2 3]"_s), u"The vectors have different lengths, 2 and 3"_s);
        QCOMPARE(errorOf(u"[1, 2"_s), u"Expected ]"_s);
        QCOMPARE(errorOf(u"[1,]"_s), u"Element expected"_s);
        QCOMPARE(errorOf(u"1:[2 3]"_s), u"A vector where a number is needed"_s);
        QCOMPARE(errorOf(u"0:1e-9:1"_s), u"The range has more than 10000000 elements"_s);
        QCOMPARE(errorOf(u"cross([1 2], [3 4])"_s), u"cross needs two vectors of three elements"_s);
        QCOMPARE(errorOf(u"hypot([1 2], 3, 4)"_s), u"hypot takes 2 arguments"_s);
    }

    void statisticsAlongDimensions()
    {
        // A matrix column by column, as MATLAB; a dimension picks.
        QCOMPARE(value(u"sum([1 2; 3 4])"_s).source(), u"[4, 6]"_s);
        QCOMPARE(value(u"sum([1 2; 3 4], 2)"_s).source(), u"[3; 7]"_s);
        QCOMPARE(eval(u"sum([1 2 3], 2)"_s), 6.0);
        QCOMPARE(value(u"sum([1 2 3], 1)"_s).source(), u"[1, 2, 3]"_s);
        QCOMPARE(value(u"max([1 5; 7 2])"_s).source(), u"[7, 5]"_s);
        QCOMPARE(value(u"max([1 5; 7 2], [], 2)"_s).source(), u"[5; 7]"_s);
        QCOMPARE(value(u"mean([1 2; 3 4])"_s).source(), u"[2, 3]"_s);
        QCOMPARE(eval(u"sum(sum([1 2; 3 4]))"_s), 10.0);
        // Values side by side still go together.
        QCOMPARE(eval(u"max([3 9 2], 4)"_s), 9.0);
        QCOMPARE(eval(u"sum(1, 2, 3)"_s), 6.0);
        QCOMPARE(eval(u"std([2 4 4 4 5 5 7 9])"_s), num::sqrt(32.0 / 7));
        QCOMPARE(eval(u"stddev([2 4 4 4 5 5 7 9])"_s), 2.0);
        QCOMPARE(eval(u"var([1 2 3 4])"_s), 5.0 / 3);
        QCOMPARE(value(u"any([0 0; 0 1])"_s).source(), u"[0, 1]"_s);
        QCOMPARE(eval(u"all([1 1 0])"_s), 0.0);
        // Column by column, too.
        QCOMPARE(value(u"cumsum([1 2; 3 4])"_s).source(), u"[1, 2; 4, 6]"_s);
        QCOMPARE(value(u"sort([3 1; 1 2])"_s).source(), u"[1, 1; 3, 2]"_s);
        QCOMPARE(value(u"diff([1 2; 4 8; 9 9])"_s).source(), u"[3, 6; 5, 1]"_s);
        QCOMPARE(value(u"flip([1 2; 3 4])"_s).source(), u"[3, 4; 1, 2]"_s);
        QCOMPARE(value(u"find([0 3 0 5])"_s).source(), u"[2, 4]"_s);
        QCOMPARE(eval(u"isequal([1 2], [1 2])"_s), 1.0);
        QCOMPARE(eval(u"isequal([1 2], [1; 2])"_s), 0.0);
    }

    void calculus()
    {
        auto close = [this](const QString &text, Number expected, Number tolerance = 1e-9) {
            const Number got = eval(text);
            if (num::fabs(got - expected) > tolerance)
                qWarning("%s gave %.17g, not %.17g", qPrintable(text), num::toDouble(got), num::toDouble(expected));
            return num::fabs(got - expected) <= tolerance;
        };
        QVERIFY(close(u"integral(@(x) x^2, 0, 3)"_s, 9));
        QVERIFY(close(u"integral(sin, 0, pi)"_s, 2));
        QVERIFY(close(u"integral(@sin, pi, 0)"_s, -2));
        QVERIFY(close(u"integral(@(t) exp(-t^2), -5, 5)"_s, num::sqrt(std::numbers::pi), 1e-9));
        QVERIFY(close(u"integral(@(x) sqrt(x), 0, 1)"_s, 2.0 / 3, 1e-8));
        const Statement cube = parseStatement(u"g(x) = x^3"_s);
        env.defineFunction(u"g"_s, {cube.parameters, cube.expr, cube.bodySource});
        QVERIFY(close(u"integral(g, 0, 2)"_s, 4));
        env.setVariable(u"k"_s, 3);
        QVERIFY(close(u"integral(@(x) k x, 0, 2)"_s, 6));
        QVERIFY(close(u"fzero(@(x) cos(x) - x, 1)"_s, 0.739085133215160641655312, 1e-12));
        QVERIFY(close(u"fzero(@(x) x^2 - 2, [0, 2])"_s, num::sqrt(2.0), 1e-12));
        QVERIFY(close(u"fzero(g, 0.5)"_s, 0, 1e-6));
        QCOMPARE(errorOf(u"fzero(@(x) x^2 + 1, [0, 1])"_s), u"fzero needs the function to change sign between 0 and 1"_s);
        QCOMPARE(errorOf(u"integral(2, 0, 1)"_s), u"integral needs a function first: integral(f, …) or integral(@(x) x^2, …)"_s);
        QCOMPARE(errorOf(u"integral(k, 0, 1)"_s), u"k is not a function"_s);
        QCOMPARE(errorOf(u"@(x) x + 1"_s), u"@(x) … is only for what takes a function, such as integral"_s);
        QCOMPARE(errorOf(u"integral(@(x) 1 / x, -1, 1)"_s), u"Division by zero"_s);

        env.setVariable(u"p"_s, value(u"polyfit([0 1 2], [1 3 5], 1)"_s));
        QVERIFY(close(u"p(1)"_s, 2));
        QVERIFY(close(u"p(2)"_s, 1));
        env.setVariable(u"p"_s, value(u"polyfit([0 1 2 3], [0 1 4 9], 2)"_s));
        QVERIFY(close(u"p(1)"_s, 1));
        QVERIFY(close(u"p(3)"_s, 0));
        QCOMPARE(value(u"polyval([1 0 -1], [2 3])"_s).source(), u"[3, 8]"_s);
        QCOMPARE(value(u"roots([1 -3 2])"_s).source(), u"[2; 1]"_s);
        QCOMPARE(value(u"roots([1 0 0])"_s).source(), u"[0; 0]"_s);
        QCOMPARE(errorOf(u"roots([1 0 1])"_s), u"The polynomial has complex roots, which reckon cannot show"_s);
        QCOMPARE(value(u"interp1([1 2 3], [10 20 40], [1.5 2.5])"_s).source(), u"[15, 30]"_s);
        QVERIFY(num::isnan(eval(u"interp1([1 2], [1 2], 5)"_s)));
        QCOMPARE(eval(u"trapz([1 2 3])"_s), 4.0);
        QCOMPARE(eval(u"trapz([0 2], [1 3])"_s), 4.0);
    }

    void matrixFunctions()
    {
        auto near = [this](const QString &text, const QString &expected) {
            const Value a = value(text);
            const Value b = value(expected);
            if (a.rows() != b.rows() || a.cols() != b.cols())
                return false;
            for (qsizetype i = 0; i < a.size(); ++i) {
                if (num::fabs(a.at(i) - b.at(i)) > 1e-9)
                    return false;
            }
            return true;
        };
        env.setVariable(u"A"_s, value(u"[4 1 2; 1 3 0; 2 0 5]"_s));
        env.setVariable(u"B"_s, value(u"[1 2; 3 4; 5 6]"_s));
        // Each decomposition puts A back together.
        auto outputs = [this](const QString &text, int count) {
            const Statement statement = parseStatement(u"[a, b, c] = "_s + text, env.callPredicate());
            Q_UNUSED(statement)
            QList<Value> values;
            const QString name = text.section(u'(', 0, 0);
            const QList<Value> arguments{value(text.section(u'(', 1).chopped(1))};
            return env.callMultiple(name, arguments, count);
        };
        const QList<Value> eig = outputs(u"eig(A)"_s, 2);
        env.setVariable(u"V"_s, eig[0]);
        env.setVariable(u"D"_s, eig[1]);
        QVERIFY(near(u"A * V"_s, u"V * D"_s));
        QVERIFY(near(u"V' * V"_s, u"eye(3)"_s));
        env.setVariable(u"N"_s, value(u"[2 1; 0 3]"_s));
        const QList<Value> eigN = outputs(u"eig(N)"_s, 2);
        env.setVariable(u"V"_s, eigN[0]);
        env.setVariable(u"D"_s, eigN[1]);
        QVERIFY(near(u"N * V"_s, u"V * D"_s));
        QCOMPARE(value(u"diag(D)"_s).source(), u"[2; 3]"_s);
        const QList<Value> svd = outputs(u"svd(B)"_s, 3);
        env.setVariable(u"U"_s, svd[0]);
        env.setVariable(u"S"_s, svd[1]);
        env.setVariable(u"W"_s, svd[2]);
        QCOMPARE(svd[0].sizeText(), u"3×3"_s);
        QCOMPARE(svd[1].sizeText(), u"3×2"_s);
        QVERIFY(near(u"U * S * W'"_s, u"B"_s));
        QVERIFY(near(u"U' * U"_s, u"eye(3)"_s));
        QVERIFY(near(u"svd(B)"_s, u"[sqrt(S(1, 1))^2; S(2, 2)]"_s));
        const QList<Value> qr = outputs(u"qr(B)"_s, 2);
        env.setVariable(u"Q"_s, qr[0]);
        env.setVariable(u"R"_s, qr[1]);
        QVERIFY(near(u"Q * R"_s, u"B"_s));
        QCOMPARE(value(u"R(3, 1:2)"_s).source(), u"[0, 0]"_s);
        const QList<Value> lu = outputs(u"lu(A)"_s, 3);
        env.setVariable(u"L"_s, lu[0]);
        env.setVariable(u"U"_s, lu[1]);
        env.setVariable(u"P"_s, lu[2]);
        QVERIFY(near(u"L * U"_s, u"P * A"_s));
        QVERIFY(near(u"null([1 1; 1 1])"_s, u"[1; -1] / sqrt(2)"_s));
        QCOMPARE(value(u"null(eye(2))"_s).sizeText(), u"2×0"_s);
        QVERIFY(near(u"pinv(B) * B"_s, u"eye(2)"_s));
        QVERIFY(near(u"pinv([1 2; 2 4])"_s, u"[1 2; 2 4] / 25"_s));
        QVERIFY(num::fabs(eval(u"cond([1 0; 0 100])"_s) - 100) < 1e-9);
        QVERIFY(num::isinf(eval(u"cond([1 2; 2 4])"_s)));
        QCOMPARE(value(u"kron([1 2], [1; 10])"_s).source(), u"[1, 2; 10, 20]"_s);
        QVERIFY(near(u"expm([0 0; 0 1])"_s, u"[1 0; 0 e]"_s));
        QVERIFY(near(u"expm([0 -pi; pi 0])"_s, u"-eye(2)"_s));
        QCOMPARE(outputs(u"max([3 9 9])"_s, 2)[1].at(0), 2.0);
        QCOMPARE(outputs(u"sort([30 10 20])"_s, 2)[1].source(), u"[2, 3, 1]"_s);
        QCOMPARE(outputs(u"find([0 1; 1 0])"_s, 2)[0].source(), u"[2; 1]"_s);
    }

    void matrices()
    {
        using L = QList<Number>;
        auto shape = [this](const QString &text) { return value(text).sizeText(); };
        // Rows apart by semicolons; elements are kept column by column.
        QCOMPARE(shape(u"[1 2 3; 4 5 6]"_s), u"2×3"_s);
        QCOMPARE(vec(u"[1 2; 3 4]"_s), (L{1, 3, 2, 4}));
        QCOMPARE(shape(u"[1; 2; 3]"_s), u"3×1"_s);
        QCOMPARE(shape(u"[1:3; 4:6]"_s), u"2×3"_s);
        QCOMPARE(shape(u"[[1; 2] [3; 4]]"_s), u"2×2"_s);
        QCOMPARE(shape(u"[[1 2]; [], [3 4]]"_s), u"2×2"_s);
        QCOMPARE(shape(u"[]"_s), u"0×0"_s);
        QCOMPARE(value(u"[1 2; 3 4]"_s).source(), u"[1, 2; 3, 4]"_s);
        // Transposes and matrix algebra.
        QCOMPARE(shape(u"(1:3)'"_s), u"3×1"_s);
        QCOMPARE(value(u"[1 2; 3 4]'"_s).source(), u"[1, 3; 2, 4]"_s);
        QCOMPARE(eval(u"[1 2 3] * [4 5 6]'"_s), 32.0);
        QCOMPARE(value(u"[1 2; 3 4] * [5; 6]"_s).source(), u"[17; 39]"_s);
        QCOMPARE(value(u"[1 2; 3 4]^2"_s).source(), u"[7, 10; 15, 22]"_s);
        QCOMPARE(value(u"[1 2; 3 4].^2"_s).source(), u"[1, 4; 9, 16]"_s);
        QCOMPARE(value(u"[2 0; 0 4]^-1"_s).source(), u"[0.5, 0; 0, 0.25]"_s);
        QCOMPARE(value(u"[2 1; 1 3] \\ [3; 5]"_s).source(), u"[0.8; 1.4]"_s);
        QCOMPARE(value(u"[4 6] / [2 0; 0 3]"_s).source(), u"[2, 2]"_s);
        QCOMPARE(value(u"[2 0; 0 4] + 1"_s).source(), u"[3, 1; 1, 5]"_s);
        QCOMPARE(value(u"2 \\ [4 6]"_s).source(), u"[2, 3]"_s);
        // Least squares when there are more equations than unknowns.
        QCOMPARE(value(u"[1 0; 0 1; 1 1] \\ [1; 1; 2]"_s).source(), u"[1; 1]"_s);

        // Indexing: one index counts down the columns, two pick rows and
        // columns, : is all of them and end the last.
        env.assign(u"v"_s, Value::vector({10, 20, 30, 40}));
        env.assign(u"A"_s, Value::matrix(2, 3, {1, 4, 2, 5, 3, 6}));
        QCOMPARE(eval(u"v(2)"_s), 20.0);
        QCOMPARE(eval(u"v(end)"_s), 40.0);
        QCOMPARE(vec(u"v(2:3)"_s), (L{20, 30}));
        QCOMPARE(vec(u"v(end - 1:end)"_s), (L{30, 40}));
        QCOMPARE(vec(u"v([1 1])"_s), (L{10, 10}));
        QCOMPARE(eval(u"A(2, 3)"_s), 6.0);
        QCOMPARE(eval(u"A(4)"_s), 5.0);
        QCOMPARE(value(u"A(:, 2)"_s).source(), u"[2; 5]"_s);
        QCOMPARE(value(u"A(1, :)"_s).source(), u"[1, 2, 3]"_s);
        QCOMPARE(value(u"A(:, [1 end])"_s).source(), u"[1, 3; 4, 6]"_s);
        QCOMPARE(shape(u"A(:)"_s), u"6×1"_s);
        QCOMPARE(eval(u"[10 20 30](2)"_s), 20.0);
        QCOMPARE(eval(u"v(2)^2"_s), 400.0);
        // Masks pick elements.
        QCOMPARE(vec(u"v(v > 15)"_s), (L{20, 30, 40}));
        QCOMPARE(vec(u"v(v > 15 & v < 35)"_s), (L{20, 30}));
        QCOMPARE(vec(u"v(~(v > 15))"_s), L{10});
        QCOMPARE(vec(u"A(A > 3)"_s), (L{4, 5, 6}));
        // On a number, x(2) is x times 2 as ever, and x(3)^2 is x·3².
        env.assign(u"x"_s, 5);
        QCOMPARE(eval(u"x(2)"_s), 10.0);
        QCOMPARE(eval(u"x(3)^2"_s), 45.0);
        QCOMPARE(eval(u"x(3)!"_s), 30.0);
        QCOMPARE(eval(u"x (2)"_s), 10.0);

        // Functions of matrices.
        QCOMPARE(eval(u"det([1 2; 3 4])"_s), -2.0);
        QCOMPARE(value(u"inv([2 0; 0 4])"_s).source(), u"[0.5, 0; 0, 0.25]"_s);
        QCOMPARE(eval(u"trace([1 2; 3 4])"_s), 5.0);
        QCOMPARE(eval(u"rank([1 2; 2 4])"_s), 1.0);
        QCOMPARE(value(u"rref([1 2 3; 4 5 6])"_s).source(), u"[1, 0, -1; 0, 1, 2]"_s);
        QCOMPARE(value(u"eig([2 0; 0 3])"_s).source(), u"[2; 3]"_s);
        const Value eigen = value(u"eig([4 1; 2 3])"_s);
        QCOMPARE(eigen.size(), 2);
        QVERIFY(num::fabs(eigen.at(0) - 2) < 1e-12 && num::fabs(eigen.at(1) - 5) < 1e-12);
        const Value bigger = value(u"eig([2 -1 0; -1 2 -1; 0 -1 2])"_s);
        QVERIFY(num::fabs(bigger.at(0) - (2 - num::sqrt(2.0))) < 1e-12);
        const Value general = value(u"eig([1 2 3; 0 4 5; 0 0 6])"_s);
        QVERIFY(num::fabs(general.at(2) - 6) < 1e-10);
        QCOMPARE(value(u"eye(2)"_s).source(), u"[1, 0; 0, 1]"_s);
        QCOMPARE(shape(u"zeros(2, 3)"_s), u"2×3"_s);
        QCOMPARE(shape(u"ones(3)"_s), u"3×3"_s);
        QCOMPARE(value(u"size(A)"_s).source(), u"[2, 3]"_s);
        QCOMPARE(eval(u"size(A, 2)"_s), 3.0);
        QCOMPARE(eval(u"numel(A)"_s), 6.0);
        QCOMPARE(eval(u"length(A)"_s), 3.0);
        QCOMPARE(value(u"reshape(1:6, 2, 3)"_s).source(), u"[1, 3, 5; 2, 4, 6]"_s);
        QCOMPARE(value(u"diag([1 2])"_s).source(), u"[1, 0; 0, 2]"_s);
        QCOMPARE(value(u"diag([1 2; 3 4])"_s).source(), u"[1; 4]"_s);
        QCOMPARE(eval(u"norm([3 0; 0 4])"_s), 4.0);
        QCOMPARE(value(u"transpose(1:2)"_s).source(), u"[1; 2]"_s);
        QCOMPARE(value(u"sqrt([4 9; 16 25])"_s).source(), u"[2, 3; 4, 5]"_s);
        QCOMPARE(value(u"sum([1 2; 3 4])"_s).source(), u"[4, 6]"_s);

        int position = -1;
        QCOMPARE(errorOf(u"[1 2; 3]"_s), u"Rows need as many columns, not 2 and 1"_s);
        QCOMPARE(errorOf(u"[[1; 2] 3]"_s), u"Elements of one row need as many rows, not 2 and 1"_s);
        QCOMPARE(errorOf(u"[1 2; 3 4] * [1 2]"_s), u"The sizes do not fit, 2×2 times 1×2: use .* to multiply "
                                                   "element by element"_s);
        QCOMPARE(errorOf(u"[1 2; 3 4] + [1 2]"_s), u"The sizes differ, 2×2 and 1×2"_s);
        QCOMPARE(errorOf(u"inv([1 2; 2 4])"_s), u"The matrix is singular"_s);
        QCOMPARE(errorOf(u"det([1 2 3])"_s), u"det needs a square matrix, not 1×3"_s);
        QCOMPARE(errorOf(u"eig([0 -1; 1 0])"_s), u"The matrix has complex eigenvalues, which reckon cannot show"_s);
        QCOMPARE(errorOf(u"[1 2; 3 4]^0.5"_s), u"A matrix power needs a whole exponent: use .^ for element by "
                                              "element"_s);
        QCOMPARE(errorOf(u"v(5)"_s, &position), u"Index 5 is past the end: v has 4"_s);
        QCOMPARE(position, 2);
        QCOMPARE(errorOf(u"v(0)"_s), u"An index is a whole number from 1, not 0"_s);
        QCOMPARE(errorOf(u"v(1.5)"_s), u"An index is a whole number from 1, not 1.5"_s);
        QCOMPARE(errorOf(u"A(1, 2, 3)"_s), u"An array takes one index or two, row and column"_s);
        QCOMPARE(errorOf(u"x(:)"_s), u"x is a number, which has no elements to pick"_s);
        QCOMPARE(errorOf(u"end"_s), u"Unknown variable end"_s);
    }

    void evaluateWithBindsOneName()
    {
        env.setVariable(u"x"_s, 100);
        const ExprPtr expr = parseExpression(u"x^2"_s);
        QCOMPARE(env.evaluateWith(expr, u"x"_s, 3).number(), 9.0);
        QCOMPARE(env.variable(u"x"_s).number(), 100.0);
    }
};

QTEST_GUILESS_MAIN(TestEngine)
#include "tst_engine.moc"
