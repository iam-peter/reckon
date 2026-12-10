#pragma once

#include "Number.h"

#include <QDate>
#include <QHash>
#include <QObject>
#include <QString>

#include <optional>

class QNetworkAccessManager;

// The European Central Bank's daily reference rates, which the currency
// units go by. Off until turned on: only then does reckon go online, once
// a day at most, keeping the rates in a file for the rest of the day and
// for when there is no network.
class CurrencyRates : public QObject
{
    Q_OBJECT

public:
    struct Table
    {
        QDate date;
        QHash<QString, Number> perEuro; // "USD" → 1.08
    };

    explicit CurrencyRates(QObject *parent = nullptr);

    bool isEnabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    // "Rates of 9 Dec 2026 from the ECB", or what went wrong.
    QString status() const { return m_status; }

    // The rates in the ECB's eurofxref-daily.xml; nothing if it has none.
    static std::optional<Table> parse(const QByteArray &xml);
    // Rates from that XML, as if fetched; false if it has none.
    bool load(const QByteArray &xml);

    // Where the rates are kept between runs; tests point it elsewhere.
    void setCacheFile(const QString &file) { m_cacheFile = file; }

signals:
    // The units' rates, or their absence, changed.
    void ratesChanged();
    void statusChanged();

private:
    void fetch();
    void apply(const Table &table);
    void setStatus(const QString &status);

    bool m_enabled = false;
    QString m_status;
    QString m_cacheFile;
    QNetworkAccessManager *m_network = nullptr;
};
