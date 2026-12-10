#include "Lexer.h"

#include "Math.h"

#include <algorithm>

#include <QSet>

using namespace Qt::StringLiterals;

namespace {

bool isIdentifierStart(QChar c)
{
    return c.isLetter() || c == u'_';
}

bool isIdentifierChar(QChar c)
{
    return c.isLetterOrNumber() || c == u'_';
}

int digitValue(QChar c, int base)
{
    int value = -1;
    if (c >= u'0' && c <= u'9')
        value = c.unicode() - u'0';
    else if (c >= u'a' && c <= u'z')
        value = c.unicode() - u'a' + 10;
    else if (c >= u'A' && c <= u'Z')
        value = c.unicode() - u'A' + 10;
    return value < base ? value : -1;
}

// A number in base 2, 8 or 16 after its 0b/0o/0x prefix, with an optional
// fraction in the same base.
Token readBasedNumber(const QString &s, int start, int base, bool lenient)
{
    int i = start + 2;
    Number value = 0;
    bool digits = false;
    for (; i < s.size() && digitValue(s[i], base) >= 0; ++i) {
        value = value * base + digitValue(s[i], base);
        digits = true;
    }
    if (i < s.size() && s[i] == u'.') {
        Number scale = Number(1) / base;
        for (++i; i < s.size() && digitValue(s[i], base) >= 0; ++i) {
            value += digitValue(s[i], base) * scale;
            scale /= base;
            digits = true;
        }
    }
    if (!digits) {
        if (!lenient)
            throw CalcError{u"Digits expected after %1"_s.arg(s.mid(start, 2)), start};
        // Half a prefix while typing: marked, not fatal.
        Token token;
        token.type = Token::Unknown;
        token.text = s.mid(start, i - start);
        token.position = start;
        token.length = i - start;
        return token;
    }
    Token token;
    token.type = Token::Number;
    token.text = s.mid(start, i - start);
    token.value = value;
    token.position = start;
    token.length = i - start;
    return token;
}

Token readDecimalNumber(const QString &s, int start, bool lenient)
{
    int i = start;
    while (i < s.size() && s[i].isDigit())
        ++i;
    if (i < s.size() && s[i] == u'.') {
        ++i;
        while (i < s.size() && s[i].isDigit())
            ++i;
    }
    // An exponent only if digits follow it, so "2e" leaves e as a name.
    if (i < s.size() && (s[i] == u'e' || s[i] == u'E')) {
        int j = i + 1;
        if (j < s.size() && (s[j] == u'+' || s[j] == u'-'))
            ++j;
        if (j < s.size() && s[j].isDigit()) {
            while (j < s.size() && s[j].isDigit())
                ++j;
            i = j;
        }
    }
    Token token;
    token.type = Token::Number;
    token.text = s.mid(start, i - start);
    token.position = start;
    token.length = i - start;
    // From the digits, exactly: 0.1 is a tenth, not the double nearest it.
    const bool ok = num::fromText(token.text, token.value);
    if (!ok) {
        if (!lenient)
            throw CalcError{u"Invalid number %1"_s.arg(token.text), start};
        token.type = Token::Unknown;
    }
    return token;
}

const QSet<QString> &keywordOperators()
{
    static const QSet<QString> keywords = {
        u"mod"_s, u"div"_s, u"and"_s, u"or"_s, u"xor"_s, u"not"_s, u"shl"_s, u"shr"_s, u"in"_s,
    };
    return keywords;
}

} // namespace

QList<Token> tokenize(const QString &s, bool lenient)
{
    QList<Token> tokens;
    int i = 0;
    while (i < s.size()) {
        const QChar c = s[i];
        if (c.isSpace()) {
            ++i;
            continue;
        }
        Token token;
        token.position = i;
        // "text", where "" stands for one ".
        if (c == u'"') {
            QString text;
            int j = i + 1;
            bool closed = false;
            while (j < s.size()) {
                if (s[j] == u'"') {
                    if (j + 1 < s.size() && s[j + 1] == u'"') {
                        text += u'"';
                        j += 2;
                        continue;
                    }
                    closed = true;
                    ++j;
                    break;
                }
                text += s[j++];
            }
            if (!closed && !lenient)
                throw CalcError{u"The text needs its closing \""_s, i};
            token.type = closed ? Token::String : Token::Unknown;
            token.text = text;
            token.length = j - i;
            tokens.append(token);
            i = j;
            continue;
        }
        if (c.isDigit() || (c == u'.' && i + 1 < s.size() && s[i + 1].isDigit())) {
            if (c == u'0' && i + 1 < s.size()) {
                const QChar prefix = s[i + 1].toLower();
                if (prefix == u'x') {
                    tokens.append(readBasedNumber(s, i, 16, lenient));
                    i += tokens.last().length;
                    continue;
                }
                if (prefix == u'b') {
                    tokens.append(readBasedNumber(s, i, 2, lenient));
                    i += tokens.last().length;
                    continue;
                }
                if (prefix == u'o') {
                    tokens.append(readBasedNumber(s, i, 8, lenient));
                    i += tokens.last().length;
                    continue;
                }
            }
            tokens.append(readDecimalNumber(s, i, lenient));
            i += tokens.last().length;
            continue;
        }
        // °C and °F: the degree sign starts their names.
        if (isIdentifierStart(c) || (c == u'°' && i + 1 < s.size() && s[i + 1].isLetter())) {
            int j = i + 1;
            while (j < s.size() && isIdentifierChar(s[j]))
                ++j;
            token.text = s.mid(i, j - i);
            token.length = j - i;
            token.type = keywordOperators().contains(token.text) ? Token::Operator : Token::Identifier;
            tokens.append(token);
            i = j;
            continue;
        }
        // $3: the result of history entry 3, read like a variable.
        if (c == u'$') {
            int j = i + 1;
            while (j < s.size() && s[j].isDigit())
                ++j;
            token.length = j - i;
            token.text = s.mid(i, j - i);
            if (j == i + 1) {
                if (!lenient)
                    throw CalcError{u"Expected an entry number after $"_s, i};
                token.type = Token::Unknown;
            } else {
                token.type = Token::Identifier;
            }
            tokens.append(token);
            i = j;
            continue;
        }
        // Two-character operators before the one-character ones they start with.
        static const QStringList twoChar = {u"**"_s, u"<<"_s, u">>"_s, u"<="_s, u">="_s, u"=="_s, u"!="_s,
                                            u".*"_s, u"./"_s, u".^"_s, u".'"_s, u"->"_s};
        const QString pair = s.mid(i, 2);
        if (pair.size() == 2 && twoChar.contains(pair)) {
            token.type = Token::Operator;
            token.text = pair == u"**"_s ? u"^"_s : pair;
            token.length = 2;
            tokens.append(token);
            i += 2;
            continue;
        }
        token.length = 1;
        token.text = c;
        switch (c.unicode()) {
        case u'(':
            token.type = Token::LeftParen;
            break;
        case u')':
            token.type = Token::RightParen;
            break;
        case u',':
            token.type = Token::Comma;
            break;
        case u'[':
            token.type = Token::LeftBracket;
            break;
        case u']':
            token.type = Token::RightBracket;
            break;
        case u'{':
            token.type = Token::LeftBrace;
            break;
        case u'}':
            token.type = Token::RightBrace;
            break;
        case u':':
            token.type = Token::Colon;
            break;
        case u';':
            token.type = Token::Semicolon;
            break;
        case u'=':
            token.type = Token::Assign;
            break;
        case u'+': case u'-': case u'*': case u'/': case u'^': case u'%': case u'!':
        case u'&': case u'|': case u'~': case u'<': case u'>': case u'\\': case u'\'': case u'@':
            token.type = Token::Operator;
            break;
        case u'×': // ×
            token.type = Token::Operator;
            token.text = u"*"_s;
            break;
        case u'÷': // ÷
            token.type = Token::Operator;
            token.text = u"/"_s;
            break;
        case u'−': // −
            token.type = Token::Operator;
            token.text = u"-"_s;
            break;
        case u'π': // π
            token.type = Token::Identifier;
            token.text = u"pi"_s;
            break;
        default:
            if (!lenient)
                throw CalcError{u"Unexpected character '%1'"_s.arg(c), i};
            token.type = Token::Unknown;
            break;
        }
        tokens.append(token);
        ++i;
    }
    Token end;
    end.type = Token::End;
    end.position = s.size();
    tokens.append(end);
    return tokens;
}

bool isBlockWord(const QString &name)
{
    static const QSet<QString> words = {u"for"_s, u"while"_s, u"if"_s, u"elseif"_s, u"else"_s,
                                        u"end"_s, u"break"_s, u"continue"_s};
    return words.contains(name);
}

namespace {

QStringList split(const QString &text, const QList<Token> &tokens, bool blocks)
{
    QStringList statements;
    int depth = 0;
    int nesting = 0; // blocks open
    int start = 0;
    bool statementStart = true;
    for (const Token &token : tokens) {
        const bool opens = blocks && statementStart && depth == 0 && token.type == Token::Identifier
            && (token.text == u"for"_s || token.text == u"while"_s || token.text == u"if"_s);
        statementStart = false;
        if (opens)
            ++nesting;
        else if (nesting > 0 && depth == 0 && token.type == Token::Identifier && token.text == u"end"_s)
            --nesting;
        if (token.type == Token::LeftParen || token.type == Token::LeftBracket || token.type == Token::LeftBrace)
            ++depth;
        else if (token.type == Token::RightParen || token.type == Token::RightBracket
                 || token.type == Token::RightBrace)
            depth = std::max(0, depth - 1);
        if (depth == 0 && (token.type == Token::Semicolon || token.type == Token::Comma))
            statementStart = true;
        if ((token.type == Token::Semicolon && depth == 0 && nesting == 0) || token.type == Token::End) {
            const QString statement = text.mid(start, token.position - start).trimmed();
            if (!statement.isEmpty())
                statements.append(statement);
            start = token.position + 1;
        }
    }
    // A block never closed is no block: if(x > 0, 1, 2) is a call.
    if (nesting > 0)
        return {};
    return statements;
}

} // namespace

QStringList splitStatements(const QString &text)
{
    QList<Token> tokens;
    try {
        tokens = tokenize(text);
    } catch (const CalcError &) {
        return {text.trimmed()};
    }
    if (std::any_of(tokens.cbegin(), tokens.cend(), [](const Token &t) {
            return t.type == Token::Identifier && (t.text == u"for"_s || t.text == u"while"_s || t.text == u"if"_s);
        })) {
        const QStringList statements = split(text, tokens, true);
        if (!statements.isEmpty())
            return statements;
    }
    return split(text, tokens, false);
}
