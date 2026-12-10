#pragma once

#include "Number.h"

#include <QHash>
#include <QList>
#include <QString>

#include <array>
#include <optional>

// The powers of the seven SI base units a quantity has, m, kg, s, A, K,
// mol and cd, and of money, in euros. A speed is m·s⁻¹,
// {1, 0, -1, 0, 0, 0, 0, 0}; a plain number has none.
struct Dimension
{
    std::array<qint8, 8> exponents{};

    bool isNone() const;
    bool operator==(const Dimension &other) const = default;
    Dimension operator*(const Dimension &other) const;
    Dimension operator/(const Dimension &other) const;
    // The dimension to a whole power; nothing when an exponent would go
    // past what a unit can have.
    std::optional<Dimension> power(Number exponent) const;

    // The name of a derived unit it is, N for kg·m/s², or the base units:
    // "m/s²", "kg·m²", "1/s" never (that is Hz).
    QString text() const;
};

// A unit an expression can name: 3 ft is 3 times 0.3048 m.
struct Unit
{
    QString name;
    Number factor; // in SI units
    Dimension dimension;
    QString description;
    QString category;
    // Where its scale starts, in SI: 20 °C is 20 K past 273.15 K.
    Number offset = 0;
};

const QList<Unit> &units();
const Unit *findUnit(const QString &name);

// Currencies are units of the category "Currency", EUR and those the
// European Central Bank has daily rates for. Until rates are set, using
// one is an error that says why: they are off, loading, or failed.
inline const QString CurrencyCategory = QStringLiteral("Currency");
// How many of each currency a euro buys, "USD" → 1.08, as of `date`.
void setCurrencyRates(const QHash<QString, Number> &perEuro);
// Without rates: why there are none, for the error a currency gives.
void setCurrencyProblem(const QString &problem);
bool hasCurrencyRates();
// Throws for a currency without a rate; nothing for other units.
void checkUnitUsable(const Unit &unit);
