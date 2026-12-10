#include "Units.h"

#include "Math.h"

#include <QHash>
#include <QStringList>

#include <cmath>

using namespace Qt::StringLiterals;

namespace {

constexpr int Length = 0;
constexpr int Mass = 1;
constexpr int Time = 2;
constexpr int Current = 3;
constexpr int Temperature = 4;
constexpr int Amount = 5;
constexpr int Luminosity = 6;
constexpr int Money = 7;

Dimension dim(std::initializer_list<std::pair<int, int>> powers)
{
    Dimension d;
    for (const auto &[base, exponent] : powers)
        d.exponents[size_t(base)] = qint8(exponent);
    return d;
}

const Dimension None;
const Dimension Meter = dim({{Length, 1}});
const Dimension Area = dim({{Length, 2}});
const Dimension Volume = dim({{Length, 3}});
const Dimension Kilogram = dim({{Mass, 1}});
const Dimension Second = dim({{Time, 1}});
const Dimension Speed = dim({{Length, 1}, {Time, -1}});
const Dimension Force = dim({{Mass, 1}, {Length, 1}, {Time, -2}});
const Dimension Energy = dim({{Mass, 1}, {Length, 2}, {Time, -2}});
const Dimension Power = dim({{Mass, 1}, {Length, 2}, {Time, -3}});
const Dimension Pressure = dim({{Mass, 1}, {Length, -1}, {Time, -2}});
const Dimension Frequency = dim({{Time, -1}});
const Dimension Ampere = dim({{Current, 1}});
const Dimension Charge = dim({{Current, 1}, {Time, 1}});
const Dimension Voltage = dim({{Mass, 1}, {Length, 2}, {Time, -3}, {Current, -1}});
const Dimension Resistance = dim({{Mass, 1}, {Length, 2}, {Time, -3}, {Current, -2}});
const Dimension Kelvin = dim({{Temperature, 1}});
const Dimension Mole = dim({{Amount, 1}});
const Dimension Candela = dim({{Luminosity, 1}});
const Dimension Euro = dim({{Money, 1}});

// The ECB's reference rates, by code, with their names.
const QList<std::pair<const char *, const char *>> &currencies()
{
    static const QList<std::pair<const char *, const char *>> list = {
        {"EUR", "Euro"},
        {"USD", "US dollar"},
        {"JPY", "Japanese yen"},
        {"BGN", "Bulgarian lev"},
        {"CZK", "Czech koruna"},
        {"DKK", "Danish krone"},
        {"GBP", "Pound sterling"},
        {"HUF", "Hungarian forint"},
        {"PLN", "Polish zloty"},
        {"RON", "Romanian leu"},
        {"SEK", "Swedish krona"},
        {"CHF", "Swiss franc"},
        {"ISK", "Icelandic krona"},
        {"NOK", "Norwegian krone"},
        {"TRY", "Turkish lira"},
        {"AUD", "Australian dollar"},
        {"BRL", "Brazilian real"},
        {"CAD", "Canadian dollar"},
        {"CNY", "Chinese yuan renminbi"},
        {"HKD", "Hong Kong dollar"},
        {"IDR", "Indonesian rupiah"},
        {"ILS", "Israeli shekel"},
        {"INR", "Indian rupee"},
        {"KRW", "South Korean won"},
        {"MXN", "Mexican peso"},
        {"MYR", "Malaysian ringgit"},
        {"NZD", "New Zealand dollar"},
        {"PHP", "Philippine peso"},
        {"SGD", "Singapore dollar"},
        {"THB", "Thai baht"},
        {"ZAR", "South African rand"},
    };
    return list;
}

struct CurrencyState
{
    bool known = false;
    QString problem = QStringLiteral("Currencies need the exchange rates: turn them on under Settings › Currency Rates");
};

CurrencyState &currencyState()
{
    static CurrencyState state;
    return state;
}

// The list, which keeps its places, so pointers into it stay good while
// rates change.
QList<Unit> &unitList();

// The derived units a result is shown in when its dimension is theirs.
const QList<std::pair<Dimension, QString>> &derived()
{
    static const QList<std::pair<Dimension, QString>> list = {
        {Force, u"N"_s}, {Energy, u"J"_s}, {Power, u"W"_s}, {Pressure, u"Pa"_s}, {Frequency, u"Hz"_s},
        {Charge, u"C"_s}, {Voltage, u"V"_s}, {Resistance, u"Ω"_s},
    };
    return list;
}

QString superscript(int n)
{
    static const QString digits = u"⁰¹²³⁴⁵⁶⁷⁸⁹"_s;
    QString text;
    for (const QChar c : QString::number(std::abs(n)))
        text += digits[c.digitValue()];
    return n < 0 ? u"⁻"_s + text : text;
}

QList<Unit> makeUnits()
{
    QList<Unit> list;
    // Factors from their decimal digits, which a double would not keep.
    auto N = [](const char *text) { return num::fromText(text); };
    auto add = [&list](const QStringList &names, const Number &factor, const Dimension &d,
                       const QString &description, const QString &category) {
        for (const QString &name : names)
            list.append({name, factor, d, description, category});
    };
    const QString length = u"Length"_s;
    add({u"m"_s, u"meter"_s, u"meters"_s, u"metre"_s, u"metres"_s}, N("1"), Meter, u"Meter"_s, length);
    add({u"km"_s, u"kilometer"_s, u"kilometers"_s}, N("1e3"), Meter, u"Kilometer"_s, length);
    add({u"cm"_s, u"centimeter"_s, u"centimeters"_s}, N("1e-2"), Meter, u"Centimeter"_s, length);
    add({u"mm"_s, u"millimeter"_s, u"millimeters"_s}, N("1e-3"), Meter, u"Millimeter"_s, length);
    add({u"µm"_s, u"um"_s, u"micrometer"_s, u"micrometers"_s}, N("1e-6"), Meter, u"Micrometer"_s, length);
    add({u"nm"_s, u"nanometer"_s, u"nanometers"_s}, N("1e-9"), Meter, u"Nanometer"_s, length);
    add({u"angstrom"_s}, N("1e-10"), Meter, u"Ångström"_s, length);
    add({u"inch"_s, u"inches"_s}, N("0.0254"), Meter, u"Inch"_s, length);
    add({u"ft"_s, u"foot"_s, u"feet"_s}, N("0.3048"), Meter, u"Foot"_s, length);
    add({u"yd"_s, u"yard"_s, u"yards"_s}, N("0.9144"), Meter, u"Yard"_s, length);
    add({u"mi"_s, u"mile"_s, u"miles"_s}, N("1609.344"), Meter, u"Mile"_s, length);
    add({u"nmi"_s}, N("1852"), Meter, u"Nautical mile"_s, length);
    add({u"au"_s}, N("149597870700.0"), Meter, u"Astronomical unit"_s, length);
    add({u"ly"_s, u"lightyear"_s, u"lightyears"_s}, N("9460730472580800.0"), Meter, u"Light-year"_s, length);
    add({u"pc"_s, u"parsec"_s, u"parsecs"_s}, N("3.0856775814913673e16"), Meter, u"Parsec"_s, length);

    const QString area = u"Area and volume"_s;
    add({u"ha"_s, u"hectare"_s, u"hectares"_s}, N("1e4"), Area, u"Hectare"_s, area);
    add({u"acre"_s, u"acres"_s}, N("4046.8564224"), Area, u"Acre"_s, area);
    add({u"L"_s, u"liter"_s, u"liters"_s, u"litre"_s, u"litres"_s}, N("1e-3"), Volume, u"Liter"_s, area);
    add({u"mL"_s, u"ml"_s, u"milliliter"_s, u"milliliters"_s}, N("1e-6"), Volume, u"Milliliter"_s, area);
    add({u"gal"_s, u"gallon"_s, u"gallons"_s}, N("3.785411784e-3"), Volume, u"US gallon"_s, area);
    add({u"qt"_s, u"quart"_s, u"quarts"_s}, N("9.46352946e-4"), Volume, u"US quart"_s, area);
    add({u"pint"_s, u"pints"_s}, N("4.73176473e-4"), Volume, u"US pint"_s, area);
    add({u"cup"_s, u"cups"_s}, N("2.365882365e-4"), Volume, u"US cup"_s, area);
    add({u"floz"_s}, N("2.95735295625e-5"), Volume, u"US fluid ounce"_s, area);

    const QString mass = u"Mass"_s;
    add({u"kg"_s, u"kilogram"_s, u"kilograms"_s}, N("1"), Kilogram, u"Kilogram"_s, mass);
    add({u"g"_s, u"gram"_s, u"grams"_s}, N("1e-3"), Kilogram, u"Gram"_s, mass);
    add({u"mg"_s, u"milligram"_s, u"milligrams"_s}, N("1e-6"), Kilogram, u"Milligram"_s, mass);
    add({u"µg"_s, u"ug"_s, u"microgram"_s, u"micrograms"_s}, N("1e-9"), Kilogram, u"Microgram"_s, mass);
    add({u"tonne"_s, u"tonnes"_s}, N("1e3"), Kilogram, u"Metric ton"_s, mass);
    add({u"lb"_s, u"lbs"_s, u"pound"_s, u"pounds"_s}, N("0.45359237"), Kilogram, u"Pound"_s, mass);
    add({u"oz"_s, u"ounce"_s, u"ounces"_s}, N("0.028349523125"), Kilogram, u"Ounce"_s, mass);
    add({u"stone"_s}, N("6.35029318"), Kilogram, u"Stone"_s, mass);

    const QString time = u"Time and speed"_s;
    add({u"s"_s, u"sec"_s, u"second"_s, u"seconds"_s}, N("1"), Second, u"Second"_s, time);
    add({u"ms"_s, u"millisecond"_s, u"milliseconds"_s}, N("1e-3"), Second, u"Millisecond"_s, time);
    add({u"µs"_s, u"us"_s, u"microsecond"_s, u"microseconds"_s}, N("1e-6"), Second, u"Microsecond"_s, time);
    add({u"ns"_s, u"nanosecond"_s, u"nanoseconds"_s}, N("1e-9"), Second, u"Nanosecond"_s, time);
    add({u"min"_s, u"minute"_s, u"minutes"_s}, N("60"), Second, u"Minute"_s, time);
    add({u"h"_s, u"hr"_s, u"hour"_s, u"hours"_s}, N("3600"), Second, u"Hour"_s, time);
    add({u"day"_s, u"days"_s}, N("86400"), Second, u"Day"_s, time);
    add({u"week"_s, u"weeks"_s}, N("604800"), Second, u"Week"_s, time);
    add({u"yr"_s, u"year"_s, u"years"_s}, N("31557600"), Second, u"Julian year, 365.25 days"_s, time);
    add({u"mph"_s}, N("0.44704"), Speed, u"Miles per hour"_s, time);
    add({u"kph"_s, u"kmh"_s}, N("1") / N("3.6"), Speed, u"Kilometers per hour"_s, time);
    add({u"kn"_s, u"knot"_s, u"knots"_s}, N("1852.0") / N("3600"), Speed, u"Knot"_s, time);
    add({u"Hz"_s, u"hertz"_s}, N("1"), Frequency, u"Hertz"_s, time);
    add({u"kHz"_s}, N("1e3"), Frequency, u"Kilohertz"_s, time);
    add({u"MHz"_s}, N("1e6"), Frequency, u"Megahertz"_s, time);
    add({u"GHz"_s}, N("1e9"), Frequency, u"Gigahertz"_s, time);

    const QString mechanics = u"Force, energy and power"_s;
    add({u"N"_s, u"newton"_s, u"newtons"_s}, N("1"), Force, u"Newton"_s, mechanics);
    add({u"kN"_s}, N("1e3"), Force, u"Kilonewton"_s, mechanics);
    add({u"lbf"_s}, N("4.4482216152605"), Force, u"Pound-force"_s, mechanics);
    add({u"J"_s, u"joule"_s, u"joules"_s}, N("1"), Energy, u"Joule"_s, mechanics);
    add({u"kJ"_s}, N("1e3"), Energy, u"Kilojoule"_s, mechanics);
    add({u"MJ"_s}, N("1e6"), Energy, u"Megajoule"_s, mechanics);
    add({u"cal"_s, u"calorie"_s, u"calories"_s}, N("4.184"), Energy, u"Calorie"_s, mechanics);
    add({u"kcal"_s}, N("4184"), Energy, u"Kilocalorie"_s, mechanics);
    add({u"Wh"_s}, N("3600"), Energy, u"Watt-hour"_s, mechanics);
    add({u"kWh"_s}, N("3.6e6"), Energy, u"Kilowatt-hour"_s, mechanics);
    add({u"eV"_s}, N("1.602176634e-19"), Energy, u"Electronvolt"_s, mechanics);
    add({u"BTU"_s}, N("1055.05585262"), Energy, u"British thermal unit"_s, mechanics);
    add({u"W"_s, u"watt"_s, u"watts"_s}, N("1"), Power, u"Watt"_s, mechanics);
    add({u"mW"_s}, N("1e-3"), Power, u"Milliwatt"_s, mechanics);
    add({u"kW"_s}, N("1e3"), Power, u"Kilowatt"_s, mechanics);
    add({u"MW"_s}, N("1e6"), Power, u"Megawatt"_s, mechanics);
    add({u"GW"_s}, N("1e9"), Power, u"Gigawatt"_s, mechanics);
    add({u"hp"_s, u"horsepower"_s}, N("745.69987158227022"), Power, u"Mechanical horsepower"_s, mechanics);
    add({u"Pa"_s, u"pascal"_s, u"pascals"_s}, N("1"), Pressure, u"Pascal"_s, mechanics);
    add({u"hPa"_s}, N("100"), Pressure, u"Hectopascal"_s, mechanics);
    add({u"kPa"_s}, N("1e3"), Pressure, u"Kilopascal"_s, mechanics);
    add({u"MPa"_s}, N("1e6"), Pressure, u"Megapascal"_s, mechanics);
    add({u"bar"_s}, N("1e5"), Pressure, u"Bar"_s, mechanics);
    add({u"mbar"_s}, N("100"), Pressure, u"Millibar"_s, mechanics);
    add({u"atm"_s}, N("101325"), Pressure, u"Standard atmosphere"_s, mechanics);
    add({u"psi"_s}, N("4.4482216152605") / N("0.00064516"), Pressure, u"Pound per square inch"_s, mechanics);
    add({u"mmHg"_s}, N("133.322387415"), Pressure, u"Millimeter of mercury"_s, mechanics);
    add({u"torr"_s}, N("101325.0") / N("760"), Pressure, u"Torr"_s, mechanics);

    const QString electric = u"Electricity"_s;
    add({u"A"_s, u"amp"_s, u"amps"_s, u"ampere"_s, u"amperes"_s}, N("1"), Ampere, u"Ampere"_s, electric);
    add({u"mA"_s}, N("1e-3"), Ampere, u"Milliampere"_s, electric);
    add({u"µA"_s, u"uA"_s}, N("1e-6"), Ampere, u"Microampere"_s, electric);
    add({u"V"_s, u"volt"_s, u"volts"_s}, N("1"), Voltage, u"Volt"_s, electric);
    add({u"mV"_s}, N("1e-3"), Voltage, u"Millivolt"_s, electric);
    add({u"kV"_s}, N("1e3"), Voltage, u"Kilovolt"_s, electric);
    add({u"Ω"_s, u"ohm"_s, u"ohms"_s}, N("1"), Resistance, u"Ohm"_s, electric);
    add({u"kΩ"_s, u"kohm"_s}, N("1e3"), Resistance, u"Kiloohm"_s, electric);
    add({u"C"_s, u"coulomb"_s, u"coulombs"_s}, N("1"), Charge, u"Coulomb"_s, electric);
    add({u"mAh"_s}, N("3.6"), Charge, u"Milliampere-hour"_s, electric);

    const QString other = u"Temperature and amount"_s;
    add({u"K"_s, u"kelvin"_s}, N("1"), Kelvin, u"Kelvin, as a temperature difference too"_s, other);
    // Scales that start elsewhere: 20 °C is 293.15 K, and 300 K in °C is
    // 26.85 °C. A difference of temperatures is in K.
    auto addScale = [&list](const QStringList &names, const Number &factor, const Number &offset,
                            const QString &description, const QString &category) {
        for (const QString &name : names)
            list.append({name, factor, Kelvin, description, category, offset});
    };
    addScale({u"°C"_s, u"degC"_s, u"celsius"_s}, N("1"), N("273.15"), u"Degree Celsius"_s, other);
    addScale({u"°F"_s, u"degF"_s, u"fahrenheit"_s}, N("5") / N("9"), N("459.67") * N("5") / N("9"),
             u"Degree Fahrenheit"_s, other);
    add({u"mol"_s, u"mole"_s, u"moles"_s}, N("1"), Mole, u"Mole"_s, other);
    add({u"cd"_s, u"candela"_s}, N("1"), Candela, u"Candela"_s, other);
    // A euro is one; the others wait for their rates.
    for (const auto &[code, name] : currencies())
        add({QLatin1StringView(code)}, N("1"), Euro, QLatin1StringView(name), CurrencyCategory);
    return list;
}

QList<Unit> &unitList()
{
    static QList<Unit> list = makeUnits();
    return list;
}

} // namespace

bool Dimension::isNone() const
{
    return *this == None;
}

Dimension Dimension::operator*(const Dimension &other) const
{
    Dimension d;
    for (size_t i = 0; i < exponents.size(); ++i)
        d.exponents[i] = qint8(exponents[i] + other.exponents[i]);
    return d;
}

Dimension Dimension::operator/(const Dimension &other) const
{
    Dimension d;
    for (size_t i = 0; i < exponents.size(); ++i)
        d.exponents[i] = qint8(exponents[i] - other.exponents[i]);
    return d;
}

std::optional<Dimension> Dimension::power(Number exponent) const
{
    Dimension d;
    for (size_t i = 0; i < exponents.size(); ++i) {
        const Number e = exponents[i] * exponent;
        if (num::fabs(e - num::round(e)) > 1e-9 || num::fabs(e) > 100)
            return std::nullopt;
        d.exponents[i] = qint8(num::lround(e));
    }
    return d;
}

QString Dimension::text() const
{
    if (isNone())
        return {};
    for (const auto &[dimension, name] : derived()) {
        if (dimension == *this)
            return name;
    }
    static const QString symbols[8] = {u"m"_s, u"kg"_s, u"s"_s, u"A"_s, u"K"_s, u"mol"_s, u"cd"_s, u"EUR"_s};
    // Money and mass first, as EUR/kg and kg·m² read.
    static const int order[8] = {Money, Mass, Length, Time, Current, Temperature, Amount, Luminosity};
    QStringList above;
    QStringList below;
    for (int i : order) {
        const int e = exponents[size_t(i)];
        if (e > 0)
            above.append(symbols[i] + (e == 1 ? QString() : superscript(e)));
        else if (e < 0)
            below.append(symbols[i] + (e == -1 ? QString() : superscript(-e)));
    }
    if (above.isEmpty()) {
        QStringList all;
        for (int i : order) {
            const int e = exponents[size_t(i)];
            if (e != 0)
                all.append(symbols[i] + superscript(e));
        }
        return all.join(u'·');
    }
    if (below.isEmpty())
        return above.join(u'·');
    return above.join(u'·') + u'/' + below.join(u'·');
}

const QList<Unit> &units()
{
    return unitList();
}

void setCurrencyRates(const QHash<QString, Number> &perEuro)
{
    for (Unit &unit : unitList()) {
        if (unit.category == CurrencyCategory && unit.name != u"EUR"_s) {
            const Number rate = perEuro.value(unit.name, 0);
            unit.factor = rate > 0 ? Number(1) / rate : Number(0);
        }
    }
    currencyState().known = true;
}

void setCurrencyProblem(const QString &problem)
{
    currencyState().known = false;
    currencyState().problem = problem;
}

bool hasCurrencyRates()
{
    return currencyState().known;
}

void checkUnitUsable(const Unit &unit)
{
    if (unit.category != CurrencyCategory)
        return;
    if (!currencyState().known)
        throw CalcError{currencyState().problem};
    if (unit.factor == 0)
        throw CalcError{u"The ECB has no rate for %1 today"_s.arg(unit.name)};
}

const Unit *findUnit(const QString &name)
{
    static const QHash<QString, const Unit *> index = [] {
        QHash<QString, const Unit *> map;
        for (const Unit &unit : units())
            map.insert(unit.name, &unit);
        return map;
    }();
    return index.value(name, nullptr);
}
