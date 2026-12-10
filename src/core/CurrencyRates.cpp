#include "CurrencyRates.h"

#include "Math.h"
#include "Units.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QStandardPaths>
#include <QXmlStreamReader>

using namespace Qt::StringLiterals;

namespace {

const QString Source = u"https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml"_s;

QString offMessage()
{
    return u"Currencies need the exchange rates: turn them on under Settings › Currency Rates"_s;
}

} // namespace

CurrencyRates::CurrencyRates(QObject *parent) : QObject(parent)
{
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!folder.isEmpty())
        m_cacheFile = folder + u"/ecb-rates.xml"_s;
}

std::optional<CurrencyRates::Table> CurrencyRates::parse(const QByteArray &xml)
{
    // <Cube time="2026-12-09"><Cube currency="USD" rate="1.0823"/>…
    Table table;
    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
        if (reader.readNext() != QXmlStreamReader::StartElement || reader.name() != u"Cube"_s)
            continue;
        const QXmlStreamAttributes attributes = reader.attributes();
        if (attributes.hasAttribute(u"time"_s))
            table.date = QDate::fromString(attributes.value(u"time"_s).toString(), Qt::ISODate);
        if (attributes.hasAttribute(u"currency"_s) && attributes.hasAttribute(u"rate"_s)) {
            Number rate;
            if (num::fromText(attributes.value(u"rate"_s).toString(), rate) && rate > 0)
                table.perEuro.insert(attributes.value(u"currency"_s).toString(), rate);
        }
    }
    if (reader.hasError() || table.perEuro.isEmpty())
        return std::nullopt;
    return table;
}

bool CurrencyRates::load(const QByteArray &xml)
{
    const std::optional<Table> table = parse(xml);
    if (!table)
        return false;
    apply(*table);
    return true;
}

void CurrencyRates::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    if (!enabled) {
        setCurrencyProblem(offMessage());
        setStatus(QString());
        emit ratesChanged();
        return;
    }
    // The kept rates first; fetched anew when they are from before today
    // and half a day old.
    QFile file(m_cacheFile);
    bool fresh = false;
    if (!m_cacheFile.isEmpty() && file.open(QIODevice::ReadOnly)) {
        if (const std::optional<Table> table = parse(file.readAll())) {
            apply(*table);
            const QDateTime saved = QFileInfo(m_cacheFile).lastModified();
            fresh = table->date >= QDate::currentDate() || saved.secsTo(QDateTime::currentDateTime()) < 12 * 3600;
        }
    }
    if (!fresh) {
        if (!hasCurrencyRates()) {
            setCurrencyProblem(u"The exchange rates are on their way from the ECB"_s);
            setStatus(u"Loading the rates from the ECB…"_s);
            emit ratesChanged();
        }
        fetch();
    }
}

void CurrencyRates::fetch()
{
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    QNetworkRequest request{QUrl(Source)};
    request.setHeader(QNetworkRequest::UserAgentHeader, u"reckon"_s);
    request.setTransferTimeout(20000);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (!m_enabled)
            return;
        const QByteArray xml = reply->readAll();
        const std::optional<Table> table = reply->error() == QNetworkReply::NoError ? parse(xml) : std::nullopt;
        if (!table) {
            const QString reason = reply->error() != QNetworkReply::NoError ? reply->errorString()
                                                                             : u"the ECB sent no rates"_s;
            if (hasCurrencyRates()) {
                // The kept ones go on.
                setStatus(m_status + u" (could not update: %1)"_s.arg(reason));
            } else {
                setCurrencyProblem(u"The exchange rates could not be loaded: %1"_s.arg(reason));
                setStatus(u"Could not load the rates: %1"_s.arg(reason));
                emit ratesChanged();
            }
            return;
        }
        if (!m_cacheFile.isEmpty()) {
            QDir().mkpath(QFileInfo(m_cacheFile).absolutePath());
            QSaveFile file(m_cacheFile);
            if (file.open(QIODevice::WriteOnly)) {
                file.write(xml);
                file.commit();
            }
        }
        apply(*table);
    });
}

void CurrencyRates::apply(const Table &table)
{
    setCurrencyRates(table.perEuro);
    setStatus(u"Rates of %1 from the ECB"_s.arg(QLocale().toString(table.date, QLocale::ShortFormat)));
    emit ratesChanged();
}

void CurrencyRates::setStatus(const QString &status)
{
    if (m_status == status)
        return;
    m_status = status;
    emit statusChanged();
}
