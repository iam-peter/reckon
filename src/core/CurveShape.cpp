#include "CurveShape.h"

#include "Lexer.h"

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

// Where the text has `=` and commas outside of any brackets.
struct TopLevel
{
    QList<int> equals;
    QList<int> commas;
};

TopLevel topLevel(const QList<Token> &tokens)
{
    TopLevel found;
    int depth = 0;
    for (const Token &token : tokens) {
        if (token.type == Token::LeftParen || token.type == Token::LeftBracket)
            ++depth;
        else if (token.type == Token::RightParen || token.type == Token::RightBracket)
            --depth;
        else if (depth == 0 && token.type == Token::Comma)
            found.commas.append(token.position);
        else if (depth == 0 && token.type == Token::Assign)
            found.equals.append(token.position);
    }
    return found;
}

bool mentions(const QList<Token> &tokens, const QString &name)
{
    return std::any_of(tokens.cbegin(), tokens.cend(),
                       [&](const Token &t) { return t.type == Token::Identifier && t.text == name; });
}

// (cos(t), sin(t)): the pair without its parentheses.
QString unwrapped(const QString &text, QList<Token> tokens)
{
    while (!tokens.isEmpty() && tokens.last().type == Token::End)
        tokens.removeLast();
    if (tokens.size() < 2 || tokens.first().type != Token::LeftParen || tokens.last().type != Token::RightParen)
        return text;
    int depth = 0;
    for (qsizetype i = 0; i < tokens.size(); ++i) {
        if (tokens[i].type == Token::LeftParen || tokens[i].type == Token::LeftBracket)
            ++depth;
        else if (tokens[i].type == Token::RightParen || tokens[i].type == Token::RightBracket)
            --depth;
        if (depth == 0 && i < tokens.size() - 1)
            return text;
    }
    return text.mid(tokens.first().position + 1, tokens.last().position - tokens.first().position - 1);
}

} // namespace

QString CurveShape::name() const
{
    switch (kind) {
    case Parametric:
        return u"parametric"_s;
    case Polar:
        return u"polar"_s;
    case Implicit:
        return u"implicit"_s;
    default:
        return u"function"_s;
    }
}

CurveShape curveShape(const QString &given)
{
    CurveShape shape;
    shape.parts = {given};
    shape.parameters = {u"x"_s};
    QString text = given.trimmed();
    QList<Token> tokens;
    try {
        tokens = tokenize(text, true);
    } catch (...) {
        return shape;
    }
    const TopLevel found = topLevel(tokens);
    if (found.equals.size() == 1) {
        const QString left = text.left(found.equals.first()).trimmed();
        const QString right = text.mid(found.equals.first() + 1).trimmed();
        const QList<Token> rightTokens = tokenize(right, true);
        if (left == u"y"_s && !mentions(rightTokens, u"y"_s)) {
            shape.parts = {right};
            shape.parameters = {u"x"_s, u"y"_s};
            return shape;
        }
        if (left == u"r"_s && !mentions(rightTokens, u"r"_s)) {
            shape.kind = CurveShape::Polar;
            shape.parts = {right};
            shape.parameters = {u"θ"_s, u"theta"_s, u"t"_s, u"r"_s};
            return shape;
        }
        shape.kind = CurveShape::Implicit;
        shape.parts = {u"(%1) - (%2)"_s.arg(left, right)};
        shape.parameters = {u"x"_s, u"y"_s};
        return shape;
    }
    text = unwrapped(text, tokens);
    if (text != given.trimmed()) {
        tokens = tokenize(text, true);
    }
    const QList<int> commas = topLevel(tokens).commas;
    if (commas.size() == 1) {
        shape.kind = CurveShape::Parametric;
        shape.parts = {text.left(commas.first()).trimmed(), text.mid(commas.first() + 1).trimmed()};
        shape.parameters = {u"t"_s};
    }
    return shape;
}
