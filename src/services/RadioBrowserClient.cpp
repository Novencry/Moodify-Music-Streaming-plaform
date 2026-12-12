#include "RadioBrowserClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>

namespace moodify {

namespace {
QNetworkRequest stationRequest(const QUrl &url)
{
    QNetworkRequest request(url);
    // radio-browser.info asks clients to identify themselves by name.
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/1.0 (Windows)"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(12000);
    return request;
}
} // namespace

RadioBrowserClient::RadioBrowserClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network)
{
}

void RadioBrowserClient::cancelSearch()
{
    ++m_generation;
    if (m_currentReply) {
        // Disconnect-first supersede (see JamendoClient::cancelSearch).
        QNetworkReply *reply = m_currentReply;
        m_currentReply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

QVector<Track> RadioBrowserClient::parseStations(const QByteArray &payload)
{
    QVector<Track> tracks;
    const QJsonArray stations = QJsonDocument::fromJson(payload).array();
    for (const QJsonValue &value : stations) {
        const QJsonObject object = value.toObject();
        const QString uuid = object.value(QStringLiteral("stationuuid")).toString().trimmed();
        const QString name = object.value(QStringLiteral("name")).toString().trimmed();
        QString stream = object.value(QStringLiteral("url_resolved")).toString().trimmed();
        if (stream.isEmpty())
            stream = object.value(QStringLiteral("url")).toString().trimmed();
        if (uuid.isEmpty() || name.isEmpty() || stream.isEmpty()
            || !stream.startsWith(QStringLiteral("http")))
            continue;
        Track track;
        track.source = TrackSource::YouTube;
        track.id = QStringLiteral("radiobrowser:%1").arg(uuid);
        track.title = name;
        // Artist line: country, then the first tag (station genre).
        const QString country = object.value(QStringLiteral("country")).toString().trimmed();
        const QString tags = object.value(QStringLiteral("tags")).toString().trimmed();
        track.genre = tags.section(QLatin1Char(','), 0, 0).trimmed();
        track.artist = !country.isEmpty() ? country : track.genre;
        track.album = tags;
        track.artworkUrl = object.value(QStringLiteral("favicon")).toString().trimmed();
        track.localFile = stream;
        track.durationSec = 0; // live stream
        tracks.append(track);
    }
    return tracks;
}

void RadioBrowserClient::searchStations(const QString &query, int limit)
{
    if (query.trimmed().isEmpty()) {
        emit searchFailed(query, QStringLiteral("Empty search query."));
        return;
    }
    if (!m_network) {
        emit searchFailed(query, QStringLiteral("No network available."));
        return;
    }

    QUrl url(QStringLiteral("https://api.radio-browser.info/json/stations/search"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("name"), query);
    params.addQueryItem(QStringLiteral("limit"), QString::number(qBound(1, limit, 50)));
    params.addQueryItem(QStringLiteral("order"), QStringLiteral("votes"));
    params.addQueryItem(QStringLiteral("reverse"), QStringLiteral("true"));
    params.addQueryItem(QStringLiteral("hidebroken"), QStringLiteral("true"));
    url.setQuery(params);

    const quint64 generation = ++m_generation;
    if (m_currentReply) {
        QNetworkReply *reply = m_currentReply;
        m_currentReply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    QNetworkReply *reply = m_network->get(stationRequest(url));
    m_currentReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, query] {
        if (m_currentReply == reply)
            m_currentReply = nullptr;
        if (generation != m_generation) {
            reply->deleteLater();
            return;
        }
        const QNetworkReply::NetworkError networkError = reply->error();
        const QString errorString = reply->errorString();
        const QByteArray payload =
            networkError == QNetworkReply::NoError ? reply->readAll() : QByteArray();
        reply->deleteLater();
        if (networkError != QNetworkReply::NoError) {
            emit searchFailed(query, errorString);
            return;
        }
        // Small payload (<= 50 stations): parse on the spot.
        QVector<Track> tracks = parseStations(payload);
        for (Track &track : tracks)
            ensureDisplayData(track);
        emit tracksLoaded(query, tracks);
    });
}

void RadioBrowserClient::registerClick(const QString &stationUuid)
{
    if (!m_network || stationUuid.trimmed().isEmpty())
        return;
    const QUrl url(QStringLiteral("https://api.radio-browser.info/json/url/%1")
                       .arg(stationUuid.trimmed()));
    QNetworkReply *reply = m_network->get(stationRequest(url));
    connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
}

} // namespace moodify
