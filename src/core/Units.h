#pragma once

#include "Number.h"

#include <QList>
#include <QString>

#include <array>
#include <optional>

// The powers of the seven SI base units a quantity has: m, kg, s, A, K,
// mol and cd. A speed is m·s⁻¹, {1, 0, -1, 0, 0, 0, 0}; a plain number
// has none.
struct Dimension
{
    std::array<qint8, 7> exponents{};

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
};

const QList<Unit> &units();
const Unit *findUnit(const QString &name);
