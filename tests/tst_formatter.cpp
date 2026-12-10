#include "core/Formatter.h"

#include <QTest>

#include <cmath>

using namespace Qt::StringLiterals;

class TestFormatter : public QObject
{
    Q_OBJECT

    static QString fmt(Number value, NumberFormat::Mode mode = NumberFormat::General, int precision = -1,
                       bool group = false, int digits = 50)
    {
        return formatNumber(value, {mode, precision, group, digits});
    }
    // A decimal from its digits, exactly.
    static Number N(const char *text) { return num::fromText(text); }

private slots:
    void general()
    {
        QCOMPARE(fmt(N("0.1") + N("0.2")), u"0.3"_s);
        QCOMPARE(fmt(42), u"42"_s);
        QCOMPARE(fmt(-Number(0)), u"0"_s);
        // Up to 50 significant digits, or as many as asked.
        QCOMPARE(fmt(Number(1) / 3), u"0."_s + QString(50, u'3'));
        QCOMPARE(fmt(Number(2) / 3, NumberFormat::General, -1, false, 15), u"0.666666666666667"_s);
        QCOMPARE(fmt(N("1e20")), u"100000000000000000000"_s);
        QCOMPARE(fmt(N("1e60")), u"1e60"_s);
        QCOMPARE(fmt(N("1.5e-7")), u"1.5e-7"_s);
        QCOMPARE(fmt(N("123456789012345")), u"123456789012345"_s);
        QCOMPARE(fmt(N("2.5"), NumberFormat::General, 3), u"2.500"_s);
        QCOMPARE(fmt(N("1e60"), NumberFormat::General, 3), u"1e60"_s);
        // Whole numbers past what doubles hold stay exact.
        QCOMPARE(fmt(num::pow(Number(2), Number(64))), u"18446744073709551616"_s);
        QCOMPARE(fmt(N("12345678901234567890123")), u"12345678901234567890123"_s);
    }

    void fixed()
    {
        QCOMPARE(fmt(N("3.14159"), NumberFormat::Fixed, 2), u"3.14"_s);
        QCOMPARE(fmt(2, NumberFormat::Fixed, 2), u"2.00"_s);
        QCOMPARE(fmt(N("1e20"), NumberFormat::Fixed, 0), u"100000000000000000000"_s);
        QCOMPARE(fmt(N("2.5"), NumberFormat::Fixed), u"2.5"_s);
        QCOMPARE(fmt(Number(1) / 8, NumberFormat::Fixed), u"0.125"_s);
    }

    void scientific()
    {
        QCOMPARE(fmt(12345, NumberFormat::Scientific, 2), u"1.23e4"_s);
        QCOMPARE(fmt(N("0.00012"), NumberFormat::Scientific, 1), u"1.2e-4"_s);
        QCOMPARE(fmt(12345, NumberFormat::Scientific), u"1.2345e4"_s);
    }

    void engineering()
    {
        QCOMPARE(fmt(12345, NumberFormat::Engineering), u"12.345e3"_s);
        QCOMPARE(fmt(N("0.00012"), NumberFormat::Engineering), u"120e-6"_s);
        QCOMPARE(fmt(N("999.9999"), NumberFormat::Engineering, 2), u"1.00e3"_s);
        QCOMPARE(fmt(0, NumberFormat::Engineering), u"0"_s);
    }

    void bases()
    {
        QCOMPARE(fmt(10, NumberFormat::Binary), u"0b1010"_s);
        QCOMPARE(fmt(255, NumberFormat::Hexadecimal), u"0xff"_s);
        QCOMPARE(fmt(-255, NumberFormat::Hexadecimal), u"-0xff"_s);
        QCOMPARE(fmt(8, NumberFormat::Octal), u"0o10"_s);
        QCOMPARE(fmt(N("2.5"), NumberFormat::Binary), u"0b10.1"_s);
        QCOMPARE(fmt(N("0.5"), NumberFormat::Hexadecimal, 2), u"0x0.80"_s);
        // All 64 bits.
        QCOMPARE(fmt(N("18446744073709551615"), NumberFormat::Hexadecimal), u"0xffffffffffffffff"_s);
    }

    void grouping()
    {
        QCOMPARE(fmt(1234567, NumberFormat::General, -1, true), u"1 234 567"_s);
        QCOMPARE(fmt(-1234.5, NumberFormat::Fixed, 1, true), u"-1 234.5"_s);
        QCOMPARE(fmt(123, NumberFormat::General, -1, true), u"123"_s);
    }

    void special()
    {
        QCOMPARE(fmt(num::nan()), u"NaN"_s);
        QCOMPARE(fmt(num::infinity()), u"∞"_s);
        QCOMPARE(fmt(-num::infinity()), u"-∞"_s);
    }
};

QTEST_GUILESS_MAIN(TestFormatter)
#include "tst_formatter.moc"
