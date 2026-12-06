#include "MusicBrainzClient.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

namespace moodify {

namespace {

constexpr qint64 kMinIntervalMs = 1050;

QString cleaned(const QString &text)
{
    QString result = text.simplified();
    result.remove(QLatin1Char('"'));
    return result;
}

QString capitalized(const QString &text)
{
    if (text.isEmpty())
        return text;
    QString result = text;
    result[0] = result.at(0).toUpper();
    return result;
}

} // namespace

MusicBrainzClient::MusicBrainzClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network), m_spacingTimer(new QTimer(this))
{
    m_spacingTimer->setSingleShot(true);
    connect(m_spacingTimer, &QTimer::timeout, this, &MusicBrainzClient::startNext);
}

void MusicBrainzClient::fetch(const QString &key, const QString &title, const QString &artist)
{
    const QString cleanTitle = cleaned(title);
    if (cleanTitle.isEmpty() || !m_network) {
        emit failed(key);
        return;
    }
    for (Pending &pending : m_pending) {
        if (pending.key == key)
            pending = {key, cleanTitle, cleaned(artist)};
    }
    bool queued = false;
    for (const Pending &pending : std::as_const(m_pending)) {
        if (pending.key == key)
            queued = true;
    }
    if (!queued)
        m_pending.append({key, cleanTitle, cleaned(artist)});
    startNext();
}

void MusicBrainzClient::startNext()
{
    if (m_inFlight || m_pending.isEmpty() || !m_network)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 wait = (m_lastStartMs + kMinIntervalMs) - now;
    if (wait > 0) {
        m_spacingTimer->start(int(wait));
        return;
    }

    m_current = m_pending.takeFirst();
    m_inFlight = true;
    m_lastStartMs = now;

    const QString queryText = QStringLiteral("recording:\"%1\" AND artist:\"%2\"")
                                  .arg(m_current.title, m_current.artist);
    QUrl url(QStringLiteral("https://musicbrainz.org/ws/2/recording/"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("query"), queryText);
    query.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("3"));
    url.setQuery(query);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/1.0.0 (moodify@localhost)"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(12000);

    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        onReply(reply);
        reply->deleteLater();
    });
}

void MusicBrainzClient::onReply(QNetworkReply *reply)
{
    const QString key = m_current.key;
    m_inFlight = false;
    QString genre;
    QString coverArtUrl;
    bool found = false;

    if (reply->error() == QNetworkReply::NoError) {
        const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
        const QJsonArray recordings =
            document.object().value(QStringLiteral("recordings")).toArray();
        if (!recordings.isEmpty()) {
            found = true;
            const QJsonObject recording = recordings.first().toObject();
            int bestCount = -1;
            for (const QJsonValue &value : recording.value(QStringLiteral("tags")).toArray()) {
                const QJsonObject tag = value.toObject();
                const int count = tag.value(QStringLiteral("count")).toInt();
                if (count > bestCount) {
                    bestCount = count;
                    genre = capitalized(tag.value(QStringLiteral("name")).toString().trimmed());
                }
            }
            const QJsonArray releases = recording.value(QStringLiteral("releases")).toArray();
            if (!releases.isEmpty()) {
                const QString releaseId =
                    releases.first().toObject().value(QStringLiteral("id")).toString();
                if (!releaseId.isEmpty())
                    coverArtUrl = QStringLiteral("https://coverartarchive.org/release/%1/front-500")
                                      .arg(releaseId);
            }
        }
    }

    if (found)
        emit ready(key, genre, coverArtUrl);
    else
        emit failed(key);
    startNext();
}

} // namespace moodify
