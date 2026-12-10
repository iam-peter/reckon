#include "Environment.h"
#include "Expression.h"
#include "Lexer.h"

#include <cmath>

using namespace Qt::StringLiterals;

namespace {

struct NumberExpr : Expr
{
    Number value;
    Value evaluate(Environment &) const override { return value; }
};

struct VariableExpr : Expr
{
    QString name;
    Value evaluate(Environment &env) const override { return env.variable(name, position); }
};

struct CallExpr : Expr
{
    QString name;
    QList<ExprPtr> arguments;
    Value evaluate(Environment &env) const override
    {
        QList<Value> values;
        values.reserve(arguments.size());
        for (const ExprPtr &argument : arguments)
            values.append(argument->evaluate(env));
        return env.call(name, values, position);
    }
};

struct AssignExpr : Expr
{
    QString name;
    ExprPtr value;
    Value evaluate(Environment &env) const override
    {
        Value result = value->evaluate(env);
        env.assign(name, result, position);
        return result;
    }
};

// [a, b, c]: the elements in a row, vectors among them spliced in.
struct VectorExpr : Expr
{
    QList<ExprPtr> elements;
    Value evaluate(Environment &env) const override
    {
        QList<Number> result;
        for (const ExprPtr &element : elements) {
            const Value value = element->evaluate(env);
            if (result.size() + value.size() > MaxVectorSize)
                throw CalcError{u"The vector is too long"_s, position};
            for (qsizetype i = 0; i < value.size(); ++i)
                result.append(value.at(i));
        }
        return Value::vector(std::move(result));
    }
};

// from:to and from:step:to, MATLAB's colon: from, from + step and so on
// as far as to, which a step that does not fit leaves out.
struct RangeExpr : Expr
{
    ExprPtr from;
    ExprPtr step; // null for 1
    ExprPtr to;
    Value evaluate(Environment &env) const override
    {
        const Number first = from->evaluate(env).number(from->position);
        const Number by = step ? step->evaluate(env).number(step->position) : 1;
        const Number last = to->evaluate(env).number(to->position);
        if (!std::isfinite(first) || !std::isfinite(by) || !std::isfinite(last))
            throw CalcError{u"A range needs finite numbers"_s, position};
        if (by == 0 || (by > 0 && first > last) || (by < 0 && first < last))
            return Value::vector({});
        // Rounding must not lose the last element of 0:0.1:1.
        const Number steps = std::floor((last - first) / by + 1e-10);
        if (steps + 1 > Number(MaxVectorSize))
            throw CalcError{u"The range has more than %1 elements"_s.arg(MaxVectorSize), position};
        QList<Number> result;
        result.reserve(qsizetype(steps) + 1);
        for (qsizetype k = 0; k <= qsizetype(steps); ++k)
            result.append(first + Number(k) * by);
        if (std::fabs(result.last() - last) < std::fabs(by) * 1e-10)
            result.last() = last;
        return Value::vector(std::move(result));
    }
};

enum class UnaryOp { Negate, Plus, BitNot, Factorial };

struct UnaryExpr : Expr
{
    UnaryOp op;
    ExprPtr operand;
    Value evaluate(Environment &env) const override
    {
        const Value value = operand->evaluate(env);
        const bool strict = !value.isVector();
        return elementwise(value, [this, strict](Number x) -> Number {
            switch (op) {
            case UnaryOp::Negate:
                return -x;
            case UnaryOp::Plus:
                return x;
            case UnaryOp::BitNot:
                return Number(~Environment::toInteger(x, position));
            case UnaryOp::Factorial:
                if (x < 0 && std::floor(x) == x) {
                    if (strict)
                        throw CalcError{u"Factorial of a negative integer"_s, position};
                    return std::nan("");
                }
                return std::tgamma(x + 1);
            }
            return x;
        });
    }
};

enum class BinaryOp {
    Add, Subtract, Multiply, Divide, Power, Modulo, IntDivide,
    And, Or, Xor, ShiftLeft, ShiftRight,
    Equal, NotEqual, Less, Greater, LessEqual, GreaterEqual,
};

struct BinaryExpr : Expr
{
    BinaryOp op;
    // .*, ./ and .^, which take two vectors where * / ^ do not.
    bool elementWise = false;
    ExprPtr left;
    ExprPtr right;

    Value evaluate(Environment &env) const override
    {
        const Value a = left->evaluate(env);
        const Value b = right->evaluate(env);
        if (a.isVector() && b.isVector() && !elementWise) {
            // As MATLAB has it: * / ^ of two rows would be matrix algebra.
            if (op == BinaryOp::Multiply)
                throw CalcError{u"Use .* to multiply vectors element by element"_s, position};
            if (op == BinaryOp::Divide)
                throw CalcError{u"Use ./ to divide vectors element by element"_s, position};
            if (op == BinaryOp::Power)
                throw CalcError{u"Use .^ to raise vectors element by element"_s, position};
        }
        // A number divided by zero is an error; in a vector it is what
        // IEEE says, Inf or NaN, so 1 ./ x plots where it can.
        const bool strict = !a.isVector() && !b.isVector();
        return elementwise(a, b, [this, strict](Number x, Number y) { return apply(x, y, strict); }, position);
    }

    Number apply(Number a, Number b, bool strict) const
    {
        switch (op) {
        case BinaryOp::Add:
            return a + b;
        case BinaryOp::Subtract:
            return a - b;
        case BinaryOp::Multiply:
            return a * b;
        case BinaryOp::Divide:
            if (b == 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return a / b;
        case BinaryOp::Power:
            if (a == 0 && b < 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return std::pow(a, b);
        case BinaryOp::Modulo:
            if (b == 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return std::fmod(a, b);
        case BinaryOp::IntDivide:
            if (b == 0 && strict)
                throw CalcError{u"Division by zero"_s, position};
            return std::trunc(a / b);
        case BinaryOp::And:
            return Number(Environment::toInteger(a, position) & Environment::toInteger(b, position));
        case BinaryOp::Or:
            return Number(Environment::toInteger(a, position) | Environment::toInteger(b, position));
        case BinaryOp::Xor:
            return Number(Environment::toInteger(a, position) ^ Environment::toInteger(b, position));
        case BinaryOp::ShiftLeft: {
            const qint64 n = Environment::toInteger(b, position);
            if (n < 0 || n > 62)
                throw CalcError{u"Shift count out of range"_s, position};
            return Number(Environment::toInteger(a, position) << n);
        }
        case BinaryOp::ShiftRight: {
            const qint64 n = Environment::toInteger(b, position);
            if (n < 0 || n > 62)
                throw CalcError{u"Shift count out of range"_s, position};
            return Number(Environment::toInteger(a, position) >> n);
        }
        case BinaryOp::Equal:
            return a == b ? 1 : 0;
        case BinaryOp::NotEqual:
            return a != b ? 1 : 0;
        case BinaryOp::Less:
            return a < b ? 1 : 0;
        case BinaryOp::Greater:
            return a > b ? 1 : 0;
        case BinaryOp::LessEqual:
            return a <= b ? 1 : 0;
        case BinaryOp::GreaterEqual:
            return a >= b ? 1 : 0;
        }
        return 0;
    }
};

// Recursive descent over the tokens, lowest precedence first:
// assignment, or, xor, and, equality, comparison, ranges a:b and
// a:step:b, shifts, + -, * / .* ./ mod div and implicit multiplication,
// unary - + ~ not, ^ and .^ (right-associative, binding tighter than
// unary minus on its left but allowing one on its right), then postfix !
// and the primaries, vectors in brackets among them.
//
// In brackets, as in MATLAB, a space separates elements where it could:
// [1 2], [a b] and [1 -2] have two elements, [1 - 2] and [2a] one.
class Parser
{
public:
    Parser(const QString &text, const FunctionPredicate &isFunction)
        : m_text(text), m_tokens(tokenize(text)), m_isFunction(isFunction)
    {
    }

    Statement statement()
    {
        Statement result;
        if (looksLikeDefinition()) {
            if (isResultName(peek().text))
                throw CalcError{u"%1 cannot be defined"_s.arg(peek().text), peek().position};
            result.functionName = take().text;
            take(); // (
            while (true) {
                const Token &parameter = take();
                if (parameter.type != Token::Identifier)
                    throw CalcError{u"Parameter name expected"_s, parameter.position};
                if (isResultName(parameter.text))
                    throw CalcError{u"%1 cannot be a parameter"_s.arg(parameter.text), parameter.position};
                if (result.parameters.contains(parameter.text))
                    throw CalcError{u"Parameter %1 given twice"_s.arg(parameter.text), parameter.position};
                result.parameters.append(parameter.text);
                if (peek().type == Token::Comma) {
                    take();
                    continue;
                }
                break;
            }
            expect(Token::RightParen, u")"_s);
            expect(Token::Assign, u"="_s);
            const int bodyStart = peek().position;
            result.expr = expression();
            result.bodySource = m_text.mid(bodyStart).trimmed();
        } else {
            while (peek().type == Token::Identifier && peek(1).type == Token::Assign) {
                result.targets.append({peek().text, peek().position});
                take();
                take();
            }
            result.value = expression();
            // The assignments the targets stand for, innermost first.
            result.expr = result.value;
            for (auto target = result.targets.crbegin(); target != result.targets.crend(); ++target) {
                auto node = std::make_shared<AssignExpr>();
                node->position = target->position;
                node->name = target->name;
                node->value = result.expr;
                result.expr = node;
            }
        }
        if (peek().type != Token::End)
            throw CalcError{u"Unexpected %1"_s.arg(describe(peek())), peek().position};
        return result;
    }

    ExprPtr expressionOnly()
    {
        ExprPtr result = expression();
        if (peek().type != Token::End)
            throw CalcError{u"Unexpected %1"_s.arg(describe(peek())), peek().position};
        return result;
    }

private:
    const Token &peek(int ahead = 0) const
    {
        return m_tokens[qMin(m_index + ahead, m_tokens.size() - 1)];
    }
    const Token &take() { return m_tokens[qMin(m_index++, m_tokens.size() - 1)]; }

    void expect(Token::Type type, const QString &what)
    {
        if (peek().type != type)
            throw CalcError{u"Expected %1"_s.arg(what), peek().position};
        take();
    }

    static QString describe(const Token &token)
    {
        if (token.type == Token::End)
            return u"end of expression"_s;
        return u"'%1'"_s.arg(token.text);
    }

    bool isOperator(const QString &text) const
    {
        return peek().type == Token::Operator && peek().text == text;
    }

    // name ( name, name ) =
    bool looksLikeDefinition() const
    {
        if (peek().type != Token::Identifier || peek(1).type != Token::LeftParen)
            return false;
        int i = 2;
        while (true) {
            if (peek(i).type != Token::Identifier)
                return false;
            ++i;
            if (peek(i).type == Token::Comma) {
                ++i;
                continue;
            }
            break;
        }
        return peek(i).type == Token::RightParen && peek(i + 1).type == Token::Assign;
    }

    ExprPtr expression() { return assignment(); }

    ExprPtr assignment()
    {
        if (peek().type == Token::Identifier && peek(1).type == Token::Assign) {
            auto node = std::make_shared<AssignExpr>();
            node->position = peek().position;
            node->name = take().text;
            take();
            node->value = assignment();
            return node;
        }
        return orExpr();
    }

    template <typename Next>
    ExprPtr binaryChain(Next next, std::initializer_list<std::pair<const char *, BinaryOp>> ops)
    {
        ExprPtr left = (this->*next)();
        while (true) {
            bool matched = false;
            for (const auto &[text, op] : ops) {
                if (isOperator(QLatin1StringView(text))) {
                    auto node = std::make_shared<BinaryExpr>();
                    node->position = take().position;
                    node->op = op;
                    node->left = left;
                    node->right = (this->*next)();
                    left = node;
                    matched = true;
                    break;
                }
            }
            if (!matched)
                return left;
        }
    }

    ExprPtr orExpr() { return binaryChain(&Parser::xorExpr, {{"or", BinaryOp::Or}, {"|", BinaryOp::Or}}); }
    ExprPtr xorExpr() { return binaryChain(&Parser::andExpr, {{"xor", BinaryOp::Xor}}); }
    ExprPtr andExpr() { return binaryChain(&Parser::equality, {{"and", BinaryOp::And}, {"&", BinaryOp::And}}); }
    ExprPtr equality()
    {
        return binaryChain(&Parser::comparison, {{"==", BinaryOp::Equal}, {"!=", BinaryOp::NotEqual}});
    }
    ExprPtr comparison()
    {
        return binaryChain(&Parser::range, {{"<=", BinaryOp::LessEqual}, {">=", BinaryOp::GreaterEqual},
                                            {"<", BinaryOp::Less}, {">", BinaryOp::Greater}});
    }
    ExprPtr shift()
    {
        return binaryChain(&Parser::additive, {{"<<", BinaryOp::ShiftLeft}, {"shl", BinaryOp::ShiftLeft},
                                               {">>", BinaryOp::ShiftRight}, {"shr", BinaryOp::ShiftRight}});
    }
    ExprPtr range()
    {
        ExprPtr from = shift();
        if (peek().type != Token::Colon)
            return from;
        auto node = std::make_shared<RangeExpr>();
        node->position = take().position;
        node->from = from;
        node->to = shift();
        if (peek().type == Token::Colon) {
            take();
            node->step = node->to;
            node->to = shift();
        }
        return node;
    }

    ExprPtr additive()
    {
        ExprPtr left = multiplicative();
        while (isOperator(u"+"_s) || isOperator(u"-"_s)) {
            // [1 -2]: a sign that starts the next element.
            if (inRow() && spaceBefore() && !spaceAfter())
                return left;
            auto node = std::make_shared<BinaryExpr>();
            node->op = peek().text == u"+"_s ? BinaryOp::Add : BinaryOp::Subtract;
            node->position = take().position;
            node->left = left;
            node->right = multiplicative();
            left = node;
        }
        return left;
    }

    ExprPtr multiplicative()
    {
        ExprPtr left = unary();
        while (true) {
            BinaryOp op;
            const bool elementWise = isOperator(u".*"_s) || isOperator(u"./"_s);
            if (isOperator(u"*"_s) || isOperator(u".*"_s))
                op = BinaryOp::Multiply;
            else if (isOperator(u"/"_s) || isOperator(u"./"_s))
                op = BinaryOp::Divide;
            else if (isOperator(u"%"_s) || isOperator(u"mod"_s))
                op = BinaryOp::Modulo;
            else if (isOperator(u"div"_s))
                op = BinaryOp::IntDivide;
            else if (peek().type == Token::Identifier || peek().type == Token::LeftParen) {
                // [a b]: the next element.
                if (inRow() && spaceBefore())
                    return left;
                // 2x, 2(3), (1)(2): multiplication without a sign.
                auto node = std::make_shared<BinaryExpr>();
                node->position = peek().position;
                node->op = BinaryOp::Multiply;
                node->left = left;
                node->right = unary();
                left = node;
                continue;
            } else {
                return left;
            }
            auto node = std::make_shared<BinaryExpr>();
            node->position = take().position;
            node->op = op;
            node->elementWise = elementWise;
            node->left = left;
            node->right = unary();
            left = node;
        }
    }

    ExprPtr unary()
    {
        UnaryOp op;
        if (isOperator(u"-"_s))
            op = UnaryOp::Negate;
        else if (isOperator(u"+"_s))
            op = UnaryOp::Plus;
        else if (isOperator(u"~"_s) || isOperator(u"not"_s))
            op = UnaryOp::BitNot;
        else
            return power();
        auto node = std::make_shared<UnaryExpr>();
        node->position = take().position;
        node->op = op;
        node->operand = unary();
        return node;
    }

    ExprPtr power()
    {
        ExprPtr base = postfix();
        if (!isOperator(u"^"_s) && !isOperator(u".^"_s))
            return base;
        auto node = std::make_shared<BinaryExpr>();
        node->elementWise = isOperator(u".^"_s);
        node->position = take().position;
        node->op = BinaryOp::Power;
        node->left = base;
        node->right = unary();
        return node;
    }

    ExprPtr postfix()
    {
        ExprPtr operand = primary();
        while (isOperator(u"!"_s)) {
            auto node = std::make_shared<UnaryExpr>();
            node->position = take().position;
            node->op = UnaryOp::Factorial;
            node->operand = operand;
            operand = node;
        }
        return operand;
    }

    ExprPtr primary()
    {
        const Token &token = peek();
        switch (token.type) {
        case Token::Number: {
            auto node = std::make_shared<NumberExpr>();
            node->position = token.position;
            node->value = take().value;
            return node;
        }
        case Token::Identifier: {
            take();
            const bool call = peek().type == Token::LeftParen && (!m_isFunction || m_isFunction(token.text));
            if (!call) {
                auto node = std::make_shared<VariableExpr>();
                node->position = token.position;
                node->name = token.text;
                return node;
            }
            auto node = std::make_shared<CallExpr>();
            node->position = token.position;
            node->name = token.text;
            take(); // (
            m_rows.append(false);
            if (peek().type != Token::RightParen) {
                while (true) {
                    node->arguments.append(expression());
                    if (peek().type == Token::Comma) {
                        take();
                        continue;
                    }
                    break;
                }
            }
            expect(Token::RightParen, u")"_s);
            m_rows.removeLast();
            return node;
        }
        case Token::LeftParen: {
            take();
            m_rows.append(false);
            ExprPtr inner = expression();
            expect(Token::RightParen, u")"_s);
            m_rows.removeLast();
            return inner;
        }
        case Token::LeftBracket:
            return vector();
        case Token::End:
            throw CalcError{u"Expression is incomplete"_s, token.position};
        default:
            throw CalcError{u"Unexpected %1"_s.arg(describe(token)), token.position};
        }
    }

    // [1, 2 3]: elements after commas, or after spaces.
    ExprPtr vector()
    {
        auto node = std::make_shared<VectorExpr>();
        node->position = take().position;
        m_rows.append(true);
        while (peek().type != Token::RightBracket) {
            node->elements.append(expression());
            if (peek().type == Token::Comma) {
                take();
                if (peek().type == Token::RightBracket)
                    throw CalcError{u"Element expected"_s, peek().position};
            } else if (peek().type == Token::Semicolon) {
                throw CalcError{u"Vectors are rows: separate elements with commas or spaces"_s, peek().position};
            } else if (peek().type != Token::RightBracket && !spaceBefore()) {
                if (peek().type == Token::End)
                    throw CalcError{u"Expected ]"_s, peek().position};
                throw CalcError{u"Unexpected %1"_s.arg(describe(peek())), peek().position};
            }
        }
        take();
        m_rows.removeLast();
        return node;
    }

    // Directly inside brackets, where spaces separate elements.
    bool inRow() const { return !m_rows.isEmpty() && m_rows.last(); }
    bool spaceBefore() const
    {
        if (m_index == 0 || m_index >= m_tokens.size())
            return false;
        const Token &previous = m_tokens[m_index - 1];
        return peek().position > previous.position + previous.length;
    }
    bool spaceAfter() const { return peek(1).position > peek().position + peek().length; }

    QString m_text;
    QList<Token> m_tokens;
    FunctionPredicate m_isFunction;
    int m_index = 0;
    // For each bracket or parenthesis open: true for a bracket.
    QList<bool> m_rows;
};

} // namespace

Statement parseStatement(const QString &text, const FunctionPredicate &isFunction)
{
    return Parser(text, isFunction).statement();
}

ExprPtr parseExpression(const QString &text, const FunctionPredicate &isFunction)
{
    return Parser(text, isFunction).expressionOnly();
}
