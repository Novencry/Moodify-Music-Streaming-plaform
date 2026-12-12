#include "RadioBrowserClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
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

constexpr int kMaxUrlLength = 2048;

// The bare api.radio-browser.info host answers 404 to every API path; the
// API lives on the numbered mirrors (all. picks one by DNS round robin).
const char *const kMirrors[] = {
    "all.api.radio-browser.info",
    "de1.api.radio-browser.info",
    "fi1.api.radio-browser.info",
    "de2.api.radio-browser.info",
};
constexpr int kMirrorCount = int(sizeof(kMirrors) / sizeof(kMirrors[0]));

QUrl mirrorUrl(int mirror, const QString &path)
{
    QUrl url;
    url.setScheme(QStringLiteral("https"));
    url.setHost(QString::fromLatin1(kMirrors[mirror % kMirrorCount]));
    url.setPath(path);
    return url;
}

bool isValidStationUuid(const QString &uuid)
{
    static const QRegularExpression pattern(
        QStringLiteral("^[0-9a-fA-F-]{36}$"));
    return pattern.match(uuid).hasMatch();
}

bool isHttpUrl(const QString &text)
{
    if (text.isEmpty() || text.size() > kMaxUrlLength)
        return false;
    const QUrl url(text, QUrl::StrictMode);
    return url.isValid() && !url.host().isEmpty()
        && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"));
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
        const QString name =
            object.value(QStringLiteral("name")).toString().trimmed().left(200);
        QString stream = object.value(QStringLiteral("url_resolved")).toString().trimmed();
        if (stream.isEmpty())
            stream = object.value(QStringLiteral("url")).toString().trimmed();
        if (!isValidStationUuid(uuid) || name.isEmpty() || !isHttpUrl(stream))
            continue;
        Track track;
        track.source = TrackSource::YouTube;
        track.id = QStringLiteral("radiobrowser:%1").arg(uuid);
        track.title = name;
        // Artist line: country, then the first tag (station genre).
        const QString country =
            object.value(QStringLiteral("country")).toString().trimmed().left(100);
        const QString tags =
            object.value(QStringLiteral("tags")).toString().trimmed().left(300);
        track.genre = tags.section(QLatin1Char(','), 0, 0).trimmed();
        track.artist = !country.isEmpty() ? country : track.genre;
        track.album = tags;
        const QString favicon = object.value(QStringLiteral("favicon")).toString().trimmed();
        if (isHttpUrl(favicon))
            track.artworkUrl = favicon;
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

    const quint64 generation = ++m_generation;
    if (m_currentReply) {
        QNetworkReply *reply = m_currentReply;
        m_currentReply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    sendSearch(query, limit, generation, 0);
}

void RadioBrowserClient::sendSearch(const QString &query, int limit, quint64 generation,
                                    int attempt)
{
    const int mirror = (m_mirror + attempt) % kMirrorCount;
    QUrl url = mirrorUrl(mirror, QStringLiteral("/json/stations/search"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("name"), query);
    params.addQueryItem(QStringLiteral("limit"), QString::number(qBound(1, limit, 50)));
    params.addQueryItem(QStringLiteral("order"), QStringLiteral("votes"));
    params.addQueryItem(QStringLiteral("reverse"), QStringLiteral("true"));
    params.addQueryItem(QStringLiteral("hidebroken"), QStringLiteral("true"));
    url.setQuery(params);

    QNetworkReply *reply = m_network->get(stationRequest(url));
    m_currentReply = reply;
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, generation, query, limit, attempt, mirror] {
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
            if (attempt + 1 < kMirrorCount) {
                sendSearch(query, limit, generation, attempt + 1);
                return;
            }
            emit searchFailed(query, errorString);
            return;
        }
        m_mirror = mirror;
        // Small payload (<= 50 stations): parse on the spot.
        QVector<Track> tracks = parseStations(payload);
        for (Track &track : tracks)
            ensureDisplayData(track);
        emit tracksLoaded(query, tracks);
    });
}

void RadioBrowserClient::registerClick(const QString &stationUuid)
{
    const QString uuid = stationUuid.trimmed();
    if (!m_network || !isValidStationUuid(uuid))
        return;
    const QUrl url = mirrorUrl(m_mirror, QStringLiteral("/json/url/") + uuid);
    QNetworkReply *reply = m_network->get(stationRequest(url));
    connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
}

} // namespace moodify
