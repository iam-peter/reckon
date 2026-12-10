#include "Symbolic.h"

#include "Lexer.h"

#include <boost/multiprecision/cpp_int.hpp>

#include <QHash>
#include <QMap>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <complex>
#include <memory>

using namespace Qt::StringLiterals;

namespace Symbolic {
namespace {

using Integer = boost::multiprecision::number<boost::multiprecision::cpp_int_backend<>, boost::multiprecision::et_off>;
using Rational = boost::multiprecision::number<
    boost::multiprecision::rational_adaptor<boost::multiprecision::cpp_int_backend<>>, boost::multiprecision::et_off>;

// b to the power n, by squaring.
template <typename T>
T raised(T b, unsigned n)
{
    T result = 1;
    while (n > 0) {
        if (n & 1)
            result *= b;
        b *= b;
        n >>= 1;
    }
    return result;
}

struct Node;
using Ptr = std::shared_ptr<const Node>;

// A sum's terms, a product's factors, a power's base and exponent, or a
// function's arguments; a number is an exact fraction.
struct Node
{
    enum Kind { Num, Sym, Add, Mul, Pow, Call } kind = Num;
    Rational value;
    QString name;
    QList<Ptr> args;
};

QString print(const Ptr &node);

Ptr num(const Rational &value)
{
    auto node = std::make_shared<Node>();
    node->kind = Node::Num;
    node->value = value;
    return node;
}

Ptr sym(const QString &name)
{
    auto node = std::make_shared<Node>();
    node->kind = Node::Sym;
    node->name = name;
    return node;
}

bool isNum(const Ptr &node, const Rational &value)
{
    return node->kind == Node::Num && node->value == value;
}

bool isInteger(const Rational &value)
{
    return boost::multiprecision::denominator(value) == 1;
}

// The names that stand for numbers rather than unknowns.
bool isConstant(const QString &name)
{
    return name == u"pi"_s || name == u"e"_s;
}

Ptr add(QList<Ptr> terms);
Ptr mul(QList<Ptr> factors);
Ptr pow(const Ptr &base, const Ptr &exponent);
Ptr call(const QString &name, QList<Ptr> args);

Ptr neg(const Ptr &a)
{
    return mul({num(-1), a});
}
Ptr sub(const Ptr &a, const Ptr &b)
{
    return add({a, neg(b)});
}
Ptr divide(const Ptr &a, const Ptr &b)
{
    return mul({a, pow(b, num(-1))});
}

// The sum of the numeric exponents of the names in a term, to put the
// highest powers first.
Rational degree(const Ptr &term)
{
    switch (term->kind) {
    case Node::Sym:
        return isConstant(term->name) ? 0 : 1;
    case Node::Pow:
        return term->args[1]->kind == Node::Num ? degree(term->args[0]) * term->args[1]->value : Rational(1);
    case Node::Mul: {
        Rational total = 0;
        for (const Ptr &factor : term->args)
            total += degree(factor);
        return total;
    }
    case Node::Call:
        return 1;
    default:
        return 0;
    }
}

// How a product orders its factors: numbers, names, powers of names,
// functions, sums.
int rank(const Ptr &factor)
{
    switch (factor->kind) {
    case Node::Num:
        return 0;
    case Node::Sym:
        return isConstant(factor->name) ? 1 : 2;
    case Node::Pow:
        return factor->args[0]->kind == Node::Num ? 1 : factor->args[0]->kind == Node::Sym ? 2 : 3;
    case Node::Call:
        return 4;
    default:
        return 5;
    }
}

// A term as its numeric coefficient and the rest.
std::pair<Rational, Ptr> splitCoefficient(const Ptr &term)
{
    if (term->kind == Node::Num)
        return {term->value, nullptr};
    if (term->kind == Node::Mul && term->args.first()->kind == Node::Num) {
        QList<Ptr> rest = term->args.mid(1);
        auto product = std::make_shared<Node>();
        product->kind = Node::Mul;
        product->args = rest;
        return {term->args.first()->value, rest.size() == 1 ? rest.first() : Ptr(product)};
    }
    return {1, term};
}

Ptr add(QList<Ptr> terms)
{
    QList<Ptr> flat;
    while (!terms.isEmpty()) {
        const Ptr term = terms.takeFirst();
        if (term->kind == Node::Add)
            terms = term->args + terms;
        else
            flat.append(term);
    }
    Rational constant = 0;
    QStringList keys;
    QHash<QString, std::pair<Rational, Ptr>> like;
    for (const Ptr &term : std::as_const(flat)) {
        const auto [coefficient, rest] = splitCoefficient(term);
        if (!rest) {
            constant += coefficient;
            continue;
        }
        const QString key = print(rest);
        if (!like.contains(key)) {
            keys.append(key);
            like.insert(key, {coefficient, rest});
        } else {
            like[key].first += coefficient;
        }
    }
    QList<Ptr> result;
    for (const QString &key : std::as_const(keys)) {
        const auto &[coefficient, rest] = like[key];
        if (coefficient != 0)
            result.append(coefficient == 1 ? rest : mul({num(coefficient), rest}));
    }
    std::stable_sort(result.begin(), result.end(), [](const Ptr &a, const Ptr &b) {
        const Rational da = degree(a);
        const Rational db = degree(b);
        if (da != db)
            return da > db;
        return print(splitCoefficient(a).second) < print(splitCoefficient(b).second);
    });
    if (constant != 0 || result.isEmpty())
        result.append(num(constant));
    if (result.size() == 1)
        return result.first();
    auto node = std::make_shared<Node>();
    node->kind = Node::Add;
    node->args = result;
    return node;
}

Ptr mul(QList<Ptr> factors)
{
    Rational coefficient = 1;
    QStringList keys;
    QHash<QString, std::pair<Ptr, QList<Ptr>>> bases; // base, exponents
    while (!factors.isEmpty()) {
        const Ptr factor = factors.takeFirst();
        if (factor->kind == Node::Mul) {
            factors = factor->args + factors;
            continue;
        }
        if (factor->kind == Node::Num) {
            coefficient *= factor->value;
            continue;
        }
        const Ptr base = factor->kind == Node::Pow ? factor->args[0] : factor;
        const Ptr exponent = factor->kind == Node::Pow ? factor->args[1] : num(1);
        const QString key = print(base);
        if (!bases.contains(key)) {
            keys.append(key);
            bases.insert(key, {base, {exponent}});
        } else {
            bases[key].second.append(exponent);
        }
    }
    if (coefficient == 0)
        return num(0);
    QList<Ptr> result;
    bool again = false;
    for (const QString &key : std::as_const(keys)) {
        const auto &[base, exponents] = bases[key];
        const Ptr power = pow(base, add(exponents));
        if (power->kind == Node::Num) {
            coefficient *= power->value;
        } else {
            again = again || power->kind == Node::Mul;
            result.append(power);
        }
    }
    if (again) {
        result.prepend(num(coefficient));
        return mul(result);
    }
    if (coefficient == 0)
        return num(0);
    std::stable_sort(result.begin(), result.end(), [](const Ptr &a, const Ptr &b) {
        if (rank(a) != rank(b))
            return rank(a) < rank(b);
        return print(a) < print(b);
    });
    if (coefficient != 1 || result.isEmpty())
        result.prepend(num(coefficient));
    if (result.size() == 1)
        return result.first();
    auto node = std::make_shared<Node>();
    node->kind = Node::Mul;
    node->args = result;
    return node;
}

// n as k² m with m free of squares, for √n = k √m; trial division up to a
// limit, which leaves larger factors where they are.
std::pair<Integer, Integer> squareFree(Integer n)
{
    Integer outside = 1;
    for (Integer p = 2; p * p <= n && p < 100000; ++p) {
        while (n % (p * p) == 0) {
            n /= p * p;
            outside *= p;
        }
    }
    return {outside, n};
}

// The exact root `degree` of a whole number, if it has one.
std::optional<Integer> exactRoot(const Integer &n, unsigned degree)
{
    if (n < 0)
        return std::nullopt;
    if (n < 2)
        return n;
    Integer guess = Integer(std::llround(std::pow(n.convert_to<double>(), 1.0 / degree)));
    for (Integer candidate = guess > 2 ? guess - 2 : Integer(0); candidate <= guess + 2; ++candidate) {
        if (raised(candidate, degree) == n)
            return candidate;
    }
    return std::nullopt;
}

Ptr powerNode(const Ptr &base, const Ptr &exponent)
{
    auto node = std::make_shared<Node>();
    node->kind = Node::Pow;
    node->args = {base, exponent};
    return node;
}

Ptr pow(const Ptr &base, const Ptr &exponent)
{
    if (isNum(exponent, 0))
        return num(1);
    if (isNum(exponent, 1))
        return base;
    if (isNum(base, 1))
        return num(1);
    if (base->kind == Node::Sym && base->name == u"e"_s)
        return call(u"exp"_s, {exponent});
    if (base->kind == Node::Call && base->name == u"exp"_s)
        return call(u"exp"_s, {mul({base->args[0], exponent})});
    if (exponent->kind == Node::Num) {
        const Rational &e = exponent->value;
        if (base->kind == Node::Num) {
            const Rational &b = base->value;
            if (b == 0) {
                if (e < 0)
                    throw CalcError{u"Division by zero"_s};
                return num(0);
            }
            const Integer p = boost::multiprecision::numerator(e);
            const Integer q = boost::multiprecision::denominator(e);
            if (q == 1 && boost::multiprecision::abs(p) <= 1000) {
                const unsigned n = unsigned(boost::multiprecision::abs(p).convert_to<long long>());
                const Rational power = raised(b, n);
                return num(p < 0 ? 1 / power : power);
            }
            if (q <= 12 && b > 0 && boost::multiprecision::abs(p) <= 1000) {
                // The whole part of the exponent outside: 2^(3/2) is 2 √2.
                const Integer whole = p >= 0 ? p / q : -((-p + q - 1) / q);
                if (whole != 0)
                    return mul({pow(base, num(Rational(whole))), pow(base, num(e - Rational(whole)))});
                const unsigned degree = unsigned(q.convert_to<long long>());
                const auto top = exactRoot(boost::multiprecision::numerator(b), degree);
                const auto bottom = exactRoot(boost::multiprecision::denominator(b), degree);
                if (top && bottom)
                    return pow(num(Rational(*top, *bottom)), num(Rational(p)));
                if (degree == 2 && p == 1) {
                    // √(a/b) is √(ab)/b; and k² m under it gives k √m.
                    const Integer a = boost::multiprecision::numerator(b) * boost::multiprecision::denominator(b);
                    const auto [outside, inside] = squareFree(a);
                    const Rational factor = Rational(outside, boost::multiprecision::denominator(b));
                    if (factor != 1 || inside != a)
                        return mul({num(factor), powerNode(num(Rational(inside)), exponent)});
                }
            }
            return powerNode(base, exponent);
        }
        if (isInteger(e)) {
            if (base->kind == Node::Pow && base->args[1]->kind == Node::Num)
                return pow(base->args[0], num(base->args[1]->value * e));
            if (base->kind == Node::Mul) {
                QList<Ptr> factors;
                for (const Ptr &factor : base->args)
                    factors.append(pow(factor, exponent));
                return mul(factors);
            }
        }
        if (base->kind == Node::Pow && base->args[1]->kind == Node::Num && isInteger(base->args[1]->value)
            && boost::multiprecision::numerator(base->args[1]->value) % 2 != 0)
            return pow(base->args[0], num(base->args[1]->value * e));
    }
    return powerNode(base, exponent);
}

Ptr callNode(const QString &name, QList<Ptr> args)
{
    auto node = std::make_shared<Node>();
    node->kind = Node::Call;
    node->name = name;
    node->args = std::move(args);
    return node;
}

Ptr call(const QString &name, QList<Ptr> args)
{
    if (args.size() != 1)
        return callNode(name, std::move(args));
    const Ptr &u = args.first();
    if (name == u"sqrt"_s)
        return pow(u, num(Rational(1, 2)));
    if (name == u"cbrt"_s)
        return pow(u, num(Rational(1, 3)));
    if (name == u"lg"_s || name == u"log10"_s)
        return call(u"log"_s, args);
    if (name == u"exp"_s) {
        if (isNum(u, 0))
            return num(1);
        if (u->kind == Node::Call && u->name == u"ln"_s)
            return u->args.first();
    }
    if (name == u"ln"_s) {
        if (isNum(u, 1))
            return num(0);
        if (u->kind == Node::Sym && u->name == u"e"_s)
            return num(1);
        if (u->kind == Node::Call && u->name == u"exp"_s)
            return u->args.first();
    }
    if (name == u"log"_s && isNum(u, 1))
        return num(0);
    if (name == u"abs"_s && u->kind == Node::Num)
        return num(boost::multiprecision::abs(u->value));
    if (isNum(u, 0)) {
        static const QSet<QString> odd = {u"sin"_s, u"tan"_s, u"asin"_s, u"atan"_s, u"sinh"_s, u"tanh"_s,
                                          u"asinh"_s, u"atanh"_s};
        if (odd.contains(name))
            return num(0);
        if (name == u"cos"_s || name == u"cosh"_s)
            return num(1);
    }
    if (name == u"sin"_s && u->kind == Node::Sym && u->name == u"pi"_s)
        return num(0);
    if (name == u"cos"_s && u->kind == Node::Sym && u->name == u"pi"_s)
        return num(-1);
    return callNode(name, std::move(args));
}

// --- Printing, in the calculator's own syntax: 2 x sin(x) - 1/2.

QString numberText(const Rational &value)
{
    return QString::fromStdString(value.str());
}

QString printFactor(const Ptr &factor);

QString printPower(const Ptr &base, const Rational &exponent)
{
    if (exponent == 1)
        return printFactor(base);
    if (exponent == Rational(1, 2))
        return u"sqrt(%1)"_s.arg(print(base));
    const bool simpleBase = base->kind == Node::Sym || base->kind == Node::Call
        || (base->kind == Node::Num && base->value >= 0 && isInteger(base->value));
    const QString b = simpleBase ? print(base) : u'(' + print(base) + u')';
    const bool simpleExponent = exponent >= 0 && isInteger(exponent);
    return b + u'^' + (simpleExponent ? numberText(exponent) : u'(' + numberText(exponent) + u')');
}

QString printFactor(const Ptr &factor)
{
    if (factor->kind == Node::Add || (factor->kind == Node::Num && (factor->value < 0 || !isInteger(factor->value))))
        return u'(' + print(factor) + u')';
    return print(factor);
}

// A product as its numerator over its denominator; `sign` takes a minus
// in front.
QString printProduct(const Ptr &node, bool &negative)
{
    Rational coefficient = 1;
    QStringList above;
    QStringList below;
    for (const Ptr &factor : node->args) {
        if (factor->kind == Node::Num) {
            coefficient *= factor->value;
        } else if (factor->kind == Node::Pow && factor->args[1]->kind == Node::Num && factor->args[1]->value < 0) {
            below.append(printPower(factor->args[0], -factor->args[1]->value));
        } else if (factor->kind == Node::Pow) {
            const Ptr &exponent = factor->args[1];
            if (exponent->kind == Node::Num) {
                above.append(printPower(factor->args[0], exponent->value));
            } else {
                const Ptr &base = factor->args[0];
                const bool simpleBase = base->kind == Node::Sym || base->kind == Node::Call
                    || (base->kind == Node::Num && base->value >= 0 && isInteger(base->value));
                const bool simpleExponent = exponent->kind == Node::Sym || exponent->kind == Node::Call;
                above.append((simpleBase ? print(base) : u'(' + print(base) + u')') + u'^'
                             + (simpleExponent ? print(exponent) : u'(' + print(exponent) + u')'));
            }
        } else {
            above.append(printFactor(factor));
        }
    }
    negative = coefficient < 0;
    coefficient = boost::multiprecision::abs(coefficient);
    const Integer top = boost::multiprecision::numerator(coefficient);
    const Integer bottom = boost::multiprecision::denominator(coefficient);
    if (top != 1 || above.isEmpty())
        above.prepend(QString::fromStdString(top.str()));
    if (bottom != 1)
        below.prepend(QString::fromStdString(bottom.str()));
    QString text = above.join(u' ');
    if (!below.isEmpty())
        text += below.size() == 1 ? u'/' + below.first() : u"/(" + below.join(u' ') + u')';
    return text;
}

QString print(const Ptr &node)
{
    switch (node->kind) {
    case Node::Num:
        return numberText(node->value);
    case Node::Sym:
        return node->name;
    case Node::Call: {
        QStringList args;
        for (const Ptr &arg : node->args)
            args.append(print(arg));
        return node->name + u'(' + args.join(u", "_s) + u')';
    }
    case Node::Pow: {
        bool negative = false;
        auto product = std::make_shared<Node>();
        product->kind = Node::Mul;
        product->args = {node};
        return printProduct(product, negative);
    }
    case Node::Mul: {
        bool negative = false;
        const QString text = printProduct(node, negative);
        return negative ? u'-' + text : text;
    }
    case Node::Add: {
        QString text;
        for (qsizetype i = 0; i < node->args.size(); ++i) {
            const Ptr &term = node->args[i];
            bool negative = false;
            QString part;
            if (term->kind == Node::Num) {
                negative = term->value < 0;
                part = numberText(boost::multiprecision::abs(term->value));
            } else if (term->kind == Node::Mul) {
                part = printProduct(term, negative);
            } else {
                part = print(term);
            }
            if (i == 0)
                text = negative ? u'-' + part : part;
            else
                text += (negative ? u" - "_s : u" + "_s) + part;
        }
        return text;
    }
    }
    return {};
}

// --- Reading.

class Reader
{
public:
    Reader(const QString &text, const Resolver &resolve, QHash<QString, Ptr> bound = {}, int depth = 0)
        : m_text(text), m_tokens(tokenize(text)), m_resolve(resolve), m_bound(std::move(bound)), m_depth(depth)
    {
    }

    // The expression, or the difference of the sides of an equation.
    Ptr equation()
    {
        Ptr left = sum();
        if (peek().type == Token::Assign || (peek().type == Token::Operator && peek().text == u"=="_s)) {
            take();
            left = sub(left, sum());
        }
        if (peek().type != Token::End)
            throw CalcError{u"Unexpected '%1'"_s.arg(peek().text), peek().position};
        return left;
    }

    Ptr expression()
    {
        Ptr result = sum();
        if (peek().type != Token::End)
            throw CalcError{u"Unexpected '%1'"_s.arg(peek().text), peek().position};
        return result;
    }

private:
    const Token &peek() const { return m_tokens[std::min(m_index, m_tokens.size() - 1)]; }
    const Token &take() { return m_tokens[std::min(m_index++, m_tokens.size() - 1)]; }
    bool isOperator(const QString &text) const { return peek().type == Token::Operator && peek().text == text; }

    Ptr sum()
    {
        Ptr left = product();
        while (isOperator(u"+"_s) || isOperator(u"-"_s)) {
            const bool minus = take().text == u"-"_s;
            const Ptr right = product();
            left = minus ? sub(left, right) : add({left, right});
        }
        return left;
    }

    Ptr product()
    {
        Ptr left = unary();
        while (true) {
            if (isOperator(u"*"_s) || isOperator(u".*"_s)) {
                take();
                left = mul({left, unary()});
            } else if (isOperator(u"/"_s) || isOperator(u"./"_s)) {
                take();
                left = divide(left, unary());
            } else if (peek().type == Token::Identifier || peek().type == Token::Number
                       || peek().type == Token::LeftParen) {
                left = mul({left, unary()});
            } else {
                return left;
            }
        }
    }

    Ptr unary()
    {
        if (isOperator(u"-"_s)) {
            take();
            return neg(unary());
        }
        if (isOperator(u"+"_s)) {
            take();
            return unary();
        }
        return power();
    }

    Ptr power()
    {
        Ptr base = primary();
        if (isOperator(u"^"_s) || isOperator(u".^"_s)) {
            take();
            return pow(base, unary());
        }
        return base;
    }

    Ptr primary()
    {
        const Token &token = take();
        switch (token.type) {
        case Token::Number:
            return num(rationalOf(token));
        case Token::LeftParen: {
            Ptr inner = sum();
            if (take().type != Token::RightParen)
                throw CalcError{u"Expected )"_s, token.position};
            return inner;
        }
        case Token::Identifier: {
            if (peek().type != Token::LeftParen) {
                if (m_bound.contains(token.text))
                    return m_bound.value(token.text);
                return sym(token.text);
            }
            take(); // (
            QList<Ptr> args;
            if (peek().type != Token::RightParen) {
                while (true) {
                    args.append(sum());
                    if (peek().type != Token::Comma)
                        break;
                    take();
                }
            }
            if (take().type != Token::RightParen)
                throw CalcError{u"Expected )"_s, token.position};
            if (m_resolve) {
                if (const auto function = m_resolve(token.text)) {
                    // A user's function: its body, the arguments in place
                    // of its parameters.
                    if (function->first.size() != args.size())
                        throw CalcError{u"%1 takes %2"_s.arg(token.text).arg(function->first.size()), token.position};
                    if (m_depth > 20)
                        throw CalcError{u"%1 calls itself too deeply"_s.arg(token.text), token.position};
                    QHash<QString, Ptr> bound;
                    for (qsizetype i = 0; i < args.size(); ++i)
                        bound.insert(function->first[i], args[i]);
                    return Reader(function->second, m_resolve, bound, m_depth + 1).expression();
                }
            }
            if (token.text == u"log"_s && args.size() == 2)
                return divide(call(u"ln"_s, {args[1]}), call(u"ln"_s, {args[0]}));
            return call(token.text, args);
        }
        case Token::End:
            throw CalcError{u"Expression is incomplete"_s, token.position};
        default:
            throw CalcError{u"Unexpected '%1'"_s.arg(token.text), token.position};
        }
    }

    // 0.1 as 1/10, from the digits as typed.
    Rational rationalOf(const Token &token) const
    {
        const QString text = m_text.mid(token.position, token.length);
        static const QRegularExpression decimal(uR"(^(\d*)(?:\.(\d*))?(?:[eE]([+-]?\d+))?$)"_s);
        const QRegularExpressionMatch match = decimal.match(text);
        if (!match.hasMatch())
            return Rational(Integer(num::exactText(num::round(token.value)).toStdString()));
        const QString digits = match.captured(1) + match.captured(2);
        Rational value(Integer(digits.isEmpty() ? std::string("0") : digits.toStdString()));
        const int exponent = match.captured(3).toInt() - int(match.captured(2).size());
        if (std::abs(exponent) > 1000)
            throw CalcError{u"%1 is too large to be exact"_s.arg(text), token.position};
        const Rational ten = Rational(raised(Integer(10), unsigned(std::abs(exponent))));
        return exponent >= 0 ? value * ten : value / ten;
    }

    QString m_text;
    QList<Token> m_tokens;
    Resolver m_resolve;
    QHash<QString, Ptr> m_bound;
    int m_depth = 0;
    qsizetype m_index = 0;
};

// --- What the expression is made of.

bool contains(const Ptr &node, const QString &name)
{
    if (node->kind == Node::Sym)
        return node->name == name;
    return std::any_of(node->args.cbegin(), node->args.cend(), [&](const Ptr &arg) { return contains(arg, name); });
}

void names(const Ptr &node, QStringList &found)
{
    if (node->kind == Node::Sym && !isConstant(node->name) && !found.contains(node->name))
        found.append(node->name);
    for (const Ptr &arg : node->args)
        names(arg, found);
}

QString variableOf(const Ptr &node, const QString &given, const QString &what)
{
    if (!given.isEmpty())
        return given;
    QStringList found;
    names(node, found);
    if (found.size() == 1)
        return found.first();
    if (found.isEmpty() || found.contains(u"x"_s))
        return u"x"_s;
    throw CalcError{u"%1 needs the name to go by: %1(\"…\", \"x\")"_s.arg(what)};
}

// --- Derivatives.

Ptr derive(const Ptr &node, const QString &x)
{
    if (!contains(node, x))
        return num(0);
    switch (node->kind) {
    case Node::Num:
        return num(0);
    case Node::Sym:
        return num(1);
    case Node::Add: {
        QList<Ptr> terms;
        for (const Ptr &term : node->args)
            terms.append(derive(term, x));
        return add(terms);
    }
    case Node::Mul: {
        QList<Ptr> terms;
        for (qsizetype i = 0; i < node->args.size(); ++i) {
            QList<Ptr> factors = node->args;
            factors[i] = derive(node->args[i], x);
            terms.append(mul(factors));
        }
        return add(terms);
    }
    case Node::Pow: {
        const Ptr &u = node->args[0];
        const Ptr &v = node->args[1];
        if (!contains(v, x))
            return mul({v, pow(u, sub(v, num(1))), derive(u, x)});
        if (!contains(u, x))
            return mul({node, call(u"ln"_s, {u}), derive(v, x)});
        // u^v = e^(v ln u)
        return mul({node, add({mul({derive(v, x), call(u"ln"_s, {u})}), mul({v, derive(u, x), pow(u, num(-1))})})});
    }
    case Node::Call: {
        const QString &f = node->name;
        if (node->args.size() != 1)
            throw CalcError{u"diff does not know the derivative of %1 with %2 arguments"_s.arg(f).arg(node->args.size())};
        const Ptr &u = node->args.first();
        const Ptr du = derive(u, x);
        Ptr outer;
        if (f == u"sin"_s)
            outer = call(u"cos"_s, {u});
        else if (f == u"cos"_s)
            outer = neg(call(u"sin"_s, {u}));
        else if (f == u"tan"_s)
            outer = pow(call(u"cos"_s, {u}), num(-2));
        else if (f == u"cot"_s)
            outer = neg(pow(call(u"sin"_s, {u}), num(-2)));
        else if (f == u"sec"_s)
            outer = mul({call(u"sec"_s, {u}), call(u"tan"_s, {u})});
        else if (f == u"csc"_s)
            outer = neg(mul({call(u"csc"_s, {u}), call(u"cot"_s, {u})}));
        else if (f == u"exp"_s)
            outer = node;
        else if (f == u"ln"_s)
            outer = pow(u, num(-1));
        else if (f == u"log"_s)
            outer = pow(mul({u, call(u"ln"_s, {num(10)})}), num(-1));
        else if (f == u"log2"_s)
            outer = pow(mul({u, call(u"ln"_s, {num(2)})}), num(-1));
        else if (f == u"asin"_s)
            outer = pow(sub(num(1), pow(u, num(2))), num(Rational(-1, 2)));
        else if (f == u"acos"_s)
            outer = neg(pow(sub(num(1), pow(u, num(2))), num(Rational(-1, 2))));
        else if (f == u"atan"_s)
            outer = pow(add({num(1), pow(u, num(2))}), num(-1));
        else if (f == u"sinh"_s)
            outer = call(u"cosh"_s, {u});
        else if (f == u"cosh"_s)
            outer = call(u"sinh"_s, {u});
        else if (f == u"tanh"_s)
            outer = pow(call(u"cosh"_s, {u}), num(-2));
        else if (f == u"asinh"_s)
            outer = pow(add({pow(u, num(2)), num(1)}), num(Rational(-1, 2)));
        else if (f == u"acosh"_s)
            outer = pow(sub(pow(u, num(2)), num(1)), num(Rational(-1, 2)));
        else if (f == u"atanh"_s)
            outer = pow(sub(num(1), pow(u, num(2))), num(-1));
        else if (f == u"abs"_s)
            outer = call(u"sign"_s, {u});
        else
            throw CalcError{u"diff does not know the derivative of %1"_s.arg(f)};
        return mul({outer, du});
    }
    }
    return num(0);
}

// --- Expanding.

Ptr expanded(const Ptr &node)
{
    switch (node->kind) {
    case Node::Add: {
        QList<Ptr> terms;
        for (const Ptr &term : node->args)
            terms.append(expanded(term));
        return add(terms);
    }
    case Node::Mul: {
        // The sum of every product of one term from each factor.
        QList<Ptr> products = {num(1)};
        for (const Ptr &factor : node->args) {
            const Ptr e = expanded(factor);
            const QList<Ptr> terms = e->kind == Node::Add ? e->args : QList<Ptr>{e};
            QList<Ptr> next;
            for (const Ptr &product : std::as_const(products))
                for (const Ptr &term : terms)
                    next.append(mul({product, term}));
            products = next;
            if (products.size() > 5000)
                throw CalcError{u"The expansion is too large"_s};
        }
        return add(products);
    }
    case Node::Pow: {
        const Ptr base = expanded(node->args[0]);
        const Ptr &exponent = node->args[1];
        if (base->kind == Node::Add && exponent->kind == Node::Num && isInteger(exponent->value)
            && exponent->value >= 2 && exponent->value <= 20) {
            QList<Ptr> factors(qsizetype(exponent->value.convert_to<long long>()), base);
            auto product = std::make_shared<Node>();
            product->kind = Node::Mul;
            product->args = factors;
            return expanded(product);
        }
        return pow(base, expanded(exponent));
    }
    case Node::Call: {
        QList<Ptr> args;
        for (const Ptr &arg : node->args)
            args.append(expanded(arg));
        return call(node->name, args);
    }
    default:
        return node;
    }
}

// --- Numbers.

Number toNumber(const Rational &value)
{
    return Number(boost::multiprecision::numerator(value)) / Number(boost::multiprecision::denominator(value));
}

// What the expression comes to, in radians, with `x` at `at`; nothing
// where it has other names or functions this does not know.
std::optional<Number> evaluate(const Ptr &node, const QString &x = {}, const Number &at = 0)
{
    switch (node->kind) {
    case Node::Num:
        return toNumber(node->value);
    case Node::Sym:
        if (node->name == x)
            return at;
        if (node->name == u"pi"_s)
            return num::pi();
        if (node->name == u"e"_s)
            return num::e();
        return std::nullopt;
    case Node::Add:
    case Node::Mul: {
        Number total = node->kind == Node::Add ? 0 : 1;
        for (const Ptr &arg : node->args) {
            const std::optional<Number> value = evaluate(arg, x, at);
            if (!value)
                return std::nullopt;
            total = node->kind == Node::Add ? total + *value : total * *value;
        }
        return total;
    }
    case Node::Pow: {
        const auto base = evaluate(node->args[0], x, at);
        const auto exponent = evaluate(node->args[1], x, at);
        if (!base || !exponent)
            return std::nullopt;
        return num::pow(*base, *exponent);
    }
    case Node::Call: {
        if (node->args.size() != 1)
            return std::nullopt;
        const auto u = evaluate(node->args.first(), x, at);
        if (!u)
            return std::nullopt;
        static const QHash<QString, Number (*)(const Number &)> functions = {
            {u"sin"_s, num::sin},     {u"cos"_s, num::cos},     {u"tan"_s, num::tan},   {u"asin"_s, num::asin},
            {u"acos"_s, num::acos},   {u"atan"_s, num::atan},   {u"sinh"_s, num::sinh}, {u"cosh"_s, num::cosh},
            {u"tanh"_s, num::tanh},   {u"asinh"_s, num::asinh}, {u"acosh"_s, num::acosh},
            {u"atanh"_s, num::atanh}, {u"exp"_s, num::exp},     {u"ln"_s, num::log},    {u"log"_s, num::log10},
            {u"log2"_s, num::log2},   {u"abs"_s, num::abs},
        };
        if (const auto f = functions.value(node->name))
            return f(*u);
        if (node->name == u"sign"_s)
            return Number(*u > 0 ? 1 : *u < 0 ? -1 : 0);
        return std::nullopt;
    }
    }
    return std::nullopt;
}

// --- Solving.

// The polynomial's coefficients by power of x, or nothing when x is in it
// otherwise.
std::optional<QMap<int, Ptr>> coefficients(const Ptr &expression, const QString &x)
{
    QMap<int, QList<Ptr>> parts;
    const QList<Ptr> terms = expression->kind == Node::Add ? expression->args : QList<Ptr>{expression};
    for (const Ptr &term : terms) {
        const QList<Ptr> factors = term->kind == Node::Mul ? term->args : QList<Ptr>{term};
        int power = 0;
        QList<Ptr> rest;
        for (const Ptr &factor : factors) {
            if (factor->kind == Node::Sym && factor->name == x) {
                power += 1;
            } else if (factor->kind == Node::Pow && factor->args[0]->kind == Node::Sym && factor->args[0]->name == x
                       && factor->args[1]->kind == Node::Num && isInteger(factor->args[1]->value)
                       && boost::multiprecision::abs(factor->args[1]->value) <= 100) {
                power += int(factor->args[1]->value.convert_to<long long>());
            } else if (contains(factor, x)) {
                return std::nullopt;
            } else {
                rest.append(factor);
            }
        }
        parts[power].append(mul(rest));
    }
    QMap<int, Ptr> result;
    for (auto it = parts.cbegin(); it != parts.cend(); ++it) {
        const Ptr c = add(it.value());
        if (!isNum(c, 0))
            result.insert(it.key(), c);
    }
    return result;
}

// The real roots of a polynomial of numbers, lowest power first, by
// Durand-Kerner, each made exact to the digits of a Number by Newton.
QList<Number> numericRoots(const QList<Number> &c)
{
    const int n = int(c.size()) - 1;
    QList<std::complex<double>> z(n);
    QList<std::complex<double>> a(n + 1);
    const double lead = num::toDouble(c[n]);
    for (int i = 0; i <= n; ++i)
        a[i] = num::toDouble(c[i]) / lead;
    for (int i = 0; i < n; ++i)
        z[i] = std::pow(std::complex<double>(0.4, 0.9), i);
    for (int round = 0; round < 2000; ++round) {
        double change = 0;
        for (int i = 0; i < n; ++i) {
            std::complex<double> value = 1;
            for (int k = n - 1; k >= 0; --k)
                value = value * z[i] + a[k];
            std::complex<double> denominator = 1;
            for (int j = 0; j < n; ++j) {
                if (j != i)
                    denominator *= z[i] - z[j];
            }
            const std::complex<double> step = value / denominator;
            z[i] -= step;
            change = std::max(change, std::abs(step));
        }
        if (change < 1e-15)
            break;
    }
    QList<Number> roots;
    for (const auto &root : std::as_const(z)) {
        if (std::abs(root.imag()) > 1e-7 * std::max(1.0, std::abs(root.real())))
            continue;
        Number x = num::fromDouble(root.real());
        for (int round = 0; round < 60; ++round) {
            Number value = 0;
            Number slope = 0;
            for (int k = n; k >= 0; --k) {
                slope = slope * x + value;
                value = value * x + c[k];
            }
            if (slope == 0)
                break;
            const Number step = value / slope;
            x -= step;
            if (num::abs(step) <= num::abs(x) * Number(1e-58) || step == 0)
                break;
        }
        if (std::none_of(roots.cbegin(), roots.cend(),
                         [&](const Number &r) { return num::abs(r - x) <= Number(1e-40) * (1 + num::abs(x)); }))
            roots.append(x);
    }
    return roots;
}

// x in terms of the rest where x is in the expression once: each
// function undone in turn, both signs where a square has two roots.
QList<Ptr> isolate(Ptr expression, const QString &x)
{
    QList<std::pair<Ptr, Ptr>> open = {{expression, num(0)}};
    QList<Ptr> solutions;
    while (!open.isEmpty()) {
        auto [left, right] = open.takeFirst();
        if (left->kind == Node::Sym && left->name == x) {
            solutions.append(right);
            continue;
        }
        if (left->kind == Node::Add || left->kind == Node::Mul) {
            QList<Ptr> with;
            QList<Ptr> without;
            for (const Ptr &part : left->args)
                (contains(part, x) ? with : without).append(part);
            if (with.size() != 1)
                throw CalcError{u"solve cannot get %1 by itself here"_s.arg(x)};
            const Ptr rest = left->kind == Node::Add ? add(without) : mul(without);
            open.append({with.first(), left->kind == Node::Add ? sub(right, rest) : divide(right, rest)});
            continue;
        }
        if (left->kind == Node::Pow) {
            const Ptr &u = left->args[0];
            const Ptr &v = left->args[1];
            if (!contains(v, x)) {
                const Ptr root = pow(right, pow(v, num(-1)));
                open.append({u, root});
                // x² = 4 has -2 too.
                if (v->kind == Node::Num && isInteger(v->value)
                    && boost::multiprecision::numerator(v->value) % 2 == 0)
                    open.append({u, neg(root)});
            } else if (!contains(u, x)) {
                open.append({v, divide(call(u"ln"_s, {right}), call(u"ln"_s, {u}))});
            } else {
                throw CalcError{u"solve cannot get %1 by itself here"_s.arg(x)};
            }
            continue;
        }
        if (left->kind == Node::Call && left->args.size() == 1) {
            static const QHash<QString, QString> inverses = {
                {u"sin"_s, u"asin"_s},   {u"cos"_s, u"acos"_s},   {u"tan"_s, u"atan"_s},   {u"asin"_s, u"sin"_s},
                {u"acos"_s, u"cos"_s},   {u"atan"_s, u"tan"_s},   {u"sinh"_s, u"asinh"_s}, {u"asinh"_s, u"sinh"_s},
                {u"tanh"_s, u"atanh"_s}, {u"atanh"_s, u"tanh"_s}, {u"exp"_s, u"ln"_s},     {u"ln"_s, u"exp"_s},
                {u"cosh"_s, u"acosh"_s}, {u"acosh"_s, u"cosh"_s},
            };
            const Ptr &u = left->args.first();
            if (left->name == u"log"_s) {
                open.append({u, pow(num(10), right)});
                continue;
            }
            if (left->name == u"abs"_s) {
                open.append({u, right});
                open.append({u, neg(right)});
                continue;
            }
            if (inverses.contains(left->name)) {
                open.append({u, call(inverses.value(left->name), {right})});
                if (left->name == u"cosh"_s)
                    open.append({u, neg(call(u"acosh"_s, {right}))});
                continue;
            }
        }
        throw CalcError{u"solve cannot get %1 by itself here"_s.arg(x)};
    }
    return solutions;
}

int occurrences(const Ptr &node, const QString &x)
{
    if (node->kind == Node::Sym)
        return node->name == x ? 1 : 0;
    int count = 0;
    for (const Ptr &arg : node->args)
        count += occurrences(arg, x);
    return count;
}

// The rational roots of a polynomial of fractions, each taken out once
// found: what is left over, lowest power first.
QList<Rational> rationalRoots(QList<Rational> &c)
{
    QList<Rational> roots;
    // Whole coefficients.
    Integer scale = 1;
    for (const Rational &k : std::as_const(c))
        scale = boost::multiprecision::lcm(scale, boost::multiprecision::denominator(k));
    QList<Integer> w;
    for (const Rational &k : std::as_const(c))
        w.append(boost::multiprecision::numerator(k * scale));
    auto divisors = [](Integer n) {
        QList<Integer> result;
        n = boost::multiprecision::abs(n);
        if (n > 1000000)
            return result;
        for (Integer d = 1; d <= n; ++d) {
            if (n % d == 0)
                result.append(d);
        }
        return result;
    };
    // x = 0 first, then ±p/q with p dividing the lowest and q the highest.
    while (c.size() > 1 && c.first() == 0) {
        c.removeFirst();
        w.removeFirst();
        if (!roots.contains(Rational(0)))
            roots.append(0);
    }
    bool found = true;
    while (found && c.size() > 2) {
        found = false;
        for (const Integer &p : divisors(w.first())) {
            for (const Integer &q : divisors(w.last())) {
                for (const Rational &candidate : {Rational(p, q), Rational(-p, q)}) {
                    Rational value = 0;
                    for (qsizetype k = c.size() - 1; k >= 0; --k)
                        value = value * candidate + c[k];
                    if (value != 0)
                        continue;
                    // Divided by (x - candidate).
                    QList<Rational> quotient(c.size() - 1);
                    Rational carry = 0;
                    for (qsizetype k = c.size() - 1; k >= 1; --k) {
                        carry = carry * candidate + c[k];
                        quotient[k - 1] = carry;
                    }
                    c = quotient;
                    w.clear();
                    Integer s = 1;
                    for (const Rational &k : std::as_const(c))
                        s = boost::multiprecision::lcm(s, boost::multiprecision::denominator(k));
                    for (const Rational &k : std::as_const(c))
                        w.append(boost::multiprecision::numerator(k * s));
                    if (!roots.contains(candidate))
                        roots.append(candidate);
                    found = true;
                    break;
                }
                if (found)
                    break;
            }
            if (found)
                break;
        }
    }
    return roots;
}

// The roots of the polynomial with coefficients `c`, lowest power first.
QList<Ptr> polynomialRoots(const QMap<int, Ptr> &coefficientsByPower, QList<Number> &numeric)
{
    const int low = coefficientsByPower.firstKey();
    const int high = coefficientsByPower.lastKey();
    QList<Ptr> c(high - low + 1, num(0));
    for (auto it = coefficientsByPower.cbegin(); it != coefficientsByPower.cend(); ++it)
        c[it.key() - low] = it.value();
    QList<Ptr> roots;
    const bool numbers = std::all_of(c.cbegin(), c.cend(), [](const Ptr &k) { return k->kind == Node::Num; });
    if (numbers) {
        QList<Rational> exact;
        for (const Ptr &k : std::as_const(c))
            exact.append(k->value);
        for (const Rational &root : rationalRoots(exact))
            roots.append(num(root));
        c.clear();
        for (const Rational &k : std::as_const(exact))
            c.append(num(k));
    }
    const int degree = int(c.size()) - 1;
    if (degree == 1) {
        roots.append(neg(divide(c[0], c[1])));
    } else if (degree == 2) {
        const Ptr &a = c[2];
        const Ptr &b = c[1];
        const Ptr discriminant = sub(pow(b, num(2)), mul({num(4), a, c[0]}));
        if (discriminant->kind == Node::Num && discriminant->value < 0)
            return roots;
        const Ptr root = pow(discriminant, num(Rational(1, 2)));
        const Ptr twoA = mul({num(2), a});
        roots.append(divide(sub(neg(b), root), twoA));
        if (!isNum(discriminant, 0))
            roots.append(divide(add({neg(b), root}), twoA));
    } else if (degree > 2) {
        if (!numbers)
            throw CalcError{u"solve takes equations of degree 2 at most with other names in them"_s};
        QList<Number> values;
        for (const Ptr &k : std::as_const(c))
            values.append(toNumber(k->value));
        numeric = numericRoots(values);
    }
    return roots;
}

} // namespace

QString derivative(const QString &text, const QString &variable, int order, const Resolver &resolve)
{
    Ptr expression = Reader(text, resolve).expression();
    const QString x = variableOf(expression, variable, u"diff"_s);
    for (int i = 0; i < order; ++i)
        expression = derive(expression, x);
    return print(expression);
}

QString simplify(const QString &text, const Resolver &resolve)
{
    Ptr expression = Reader(text, resolve).equation();
    // The shorter of the form as it is and multiplied out.
    const QString plain = print(expression);
    const QString full = print(expanded(expression));
    return full.size() < plain.size() ? full : plain;
}

QString expand(const QString &text, const Resolver &resolve)
{
    return print(expanded(Reader(text, resolve).expression()));
}

Value solve(const QString &equation, const QString &variable, const Resolver &resolve)
{
    const Ptr expression = Reader(equation, resolve).equation();
    const QString x = variableOf(expression, variable, u"solve"_s);
    if (!contains(expression, x))
        throw CalcError{u"%1 is not in the equation"_s.arg(x)};
    QList<Ptr> exact;
    QList<Number> numeric;
    const Ptr full = expanded(expression);
    if (const auto c = coefficients(full, x); c && !c->isEmpty() && c->lastKey() > 0) {
        exact = polynomialRoots(*c, numeric);
        // 1/x = 2 multiplied by x: x = 0 is no root of it.
        if (c->firstKey() < 0)
            exact.removeIf([](const Ptr &root) { return isNum(root, 0); });
    } else if (occurrences(expression, x) == 1) {
        exact = isolate(expression, x);
    } else {
        QStringList others;
        names(expression, others);
        if (others.size() > 1)
            throw CalcError{u"solve cannot get %1 by itself here"_s.arg(x)};
        // Sign changes between -100 and 100, made exact by bisection.
        const int steps = 4000;
        std::optional<Number> before;
        Number previous = -100;
        for (int i = 0; i <= steps && numeric.size() < 50; ++i) {
            const Number at = Number(-100) + Number(200) * i / steps;
            const std::optional<Number> value = evaluate(expression, x, at);
            if (value && *value == 0) {
                numeric.append(at);
            } else if (value && before && num::isfinite(*value) && ((*before < 0) != (*value < 0))) {
                Number low = previous;
                Number high = at;
                bool lowNegative = *before < 0;
                for (int round = 0; round < 220; ++round) {
                    const Number middle = (low + high) / 2;
                    const std::optional<Number> m = evaluate(expression, x, middle);
                    if (!m)
                        break;
                    if ((*m < 0) == lowNegative)
                        low = middle;
                    else
                        high = middle;
                }
                // A pole changes sign as well, but grows without bound.
                const std::optional<Number> there = evaluate(expression, x, (low + high) / 2);
                if (there && num::abs(*there) < Number(1e-20))
                    numeric.append((low + high) / 2);
            }
            before = value && num::isfinite(*value) ? value : std::nullopt;
            previous = at;
        }
        if (numeric.isEmpty())
            throw CalcError{u"solve found no solution between -100 and 100"_s};
    }
    // Numbers where nothing but numbers is left.
    QStringList texts;
    for (const Ptr &root : std::as_const(exact)) {
        QStringList left;
        names(root, left);
        if (left.isEmpty()) {
            if (const std::optional<Number> value = evaluate(root); value && num::isfinite(*value))
                numeric.append(*value);
        } else {
            texts.append(print(root));
        }
    }
    if (!texts.isEmpty()) {
        for (const Number &value : std::as_const(numeric))
            texts.append(num::shortText(value));
        if (texts.size() == 1)
            return Value::text(texts.first());
        QList<Value> items;
        for (const QString &text : std::as_const(texts))
            items.append(Value::text(text));
        return Value::cell(items);
    }
    if (numeric.isEmpty())
        throw CalcError{u"The equation has no real solution"_s};
    std::sort(numeric.begin(), numeric.end());
    QList<Number> unique;
    for (const Number &value : std::as_const(numeric)) {
        if (unique.isEmpty() || num::abs(unique.last() - value) > Number(1e-40) * (1 + num::abs(value)))
            unique.append(value);
    }
    if (unique.size() == 1)
        return unique.first();
    return Value::vector(unique);
}

} // namespace Symbolic
