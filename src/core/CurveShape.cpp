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
    case Region:
        return u"region"_s;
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
    if (found.equals.isEmpty()) {
        // Comparisons outside brackets: a region. Its clauses are apart by
        // and and or; a clause a < b < c holds where both do.
        struct Clause
        {
            QStringList pieces;
            QStringList operators;
        };
        QList<Clause> clauses = {Clause()};
        QStringList joins;
        int depth = 0;
        int start = 0;
        auto close = [&](int end) { clauses.last().pieces.append(text.mid(start, end - start).trimmed()); };
        for (const Token &token : std::as_const(tokens)) {
            if (token.type == Token::LeftParen || token.type == Token::LeftBracket)
                ++depth;
            else if (token.type == Token::RightParen || token.type == Token::RightBracket)
                --depth;
            if (depth != 0 || (token.type != Token::Operator && token.type != Token::End))
                continue;
            static const QStringList comparisons = {u"<"_s, u">"_s, u"<="_s, u">="_s};
            static const QStringList connectives = {u"and"_s, u"&"_s, u"or"_s, u"|"_s};
            if (token.type == Token::End) {
                close(token.position);
            } else if (comparisons.contains(token.text)) {
                close(token.position);
                clauses.last().operators.append(token.text);
                start = token.position + token.length;
            } else if (connectives.contains(token.text)) {
                close(token.position);
                joins.append(token.text == u"&"_s ? u"and"_s : token.text == u"|"_s ? u"or"_s : token.text);
                clauses.append(Clause());
                start = token.position + token.length;
            }
        }
        const bool region = std::any_of(clauses.cbegin(), clauses.cend(),
                                        [](const Clause &c) { return !c.operators.isEmpty(); });
        if (region) {
            QStringList conditions;
            QStringList edges;
            for (const Clause &clause : std::as_const(clauses)) {
                if (clause.operators.isEmpty()) {
                    conditions.append(u'(' + clause.pieces.first() + u')');
                    continue;
                }
                QStringList parts;
                for (qsizetype i = 0; i < clause.operators.size(); ++i) {
                    const QString &a = clause.pieces[i];
                    const QString &b = clause.pieces[i + 1];
                    parts.append(u"(%1) %2 (%3)"_s.arg(a, clause.operators[i], b));
                    edges.append(u"(%1) - (%2)"_s.arg(a, b));
                    shape.strict.append(clause.operators[i].size() == 1);
                }
                conditions.append(parts.size() == 1 ? parts.first() : u'(' + parts.join(u" and "_s) + u')');
            }
            QString condition = conditions.first();
            for (qsizetype i = 0; i < joins.size(); ++i)
                condition += u' ' + joins[i] + u' ' + conditions[i + 1];
            shape.kind = CurveShape::Region;
            shape.parts = QStringList{condition} + edges;
            shape.parameters = {u"x"_s, u"y"_s};
            return shape;
        }
    }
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
