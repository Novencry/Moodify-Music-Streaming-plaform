#include "RecommendationClient.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>

namespace moodify {
namespace {

QNetworkRequest jsonRequest(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Moodify/3.x"));
    request.setTransferTimeout(12000);
    return request;
}

Track baseTrack()
{
    Track track;
    track.source = TrackSource::YouTube;
    return track;
}

} // namespace

RecommendationClient::RecommendationClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent)
    , m_network(network)
{
}

QVector<Track> RecommendationClient::parseDeezerRadioTracks(const QJsonArray &data)
{
    QVector<Track> tracks;
    for (const QJsonValue &value : data) {
        const QJsonObject item = value.toObject();
        Track track = baseTrack();
        track.id = QStringLiteral("deezer_") + item.value(QStringLiteral("id")).toVariant().toString();
        track.title = item.value(QStringLiteral("title")).toString().trimmed();
        track.artist = item.value(QStringLiteral("artist"))
                           .toObject()
                           .value(QStringLiteral("name"))
                           .toString()
                           .trimmed();
        track.album = item.value(QStringLiteral("album"))
                          .toObject()
                          .value(QStringLiteral("title"))
                          .toString()
                          .trimmed();
        track.durationSec = item.value(QStringLiteral("duration")).toInt();
        track.artworkUrl = item.value(QStringLiteral("album"))
                               .toObject()
                               .value(QStringLiteral("cover_medium"))
                               .toString();
        if (track.title.isEmpty())
            continue;
        ensureDisplayData(track);
        tracks.append(track);
    }
    return tracks;
}

QVector<Track> RecommendationClient::parseItunesSearchResults(const QJsonArray &results)
{
    QVector<Track> tracks;
    for (const QJsonValue &value : results) {
        const QJsonObject item = value.toObject();
        if (item.value(QStringLiteral("wrapperType")).toString()
                != QLatin1String("track")
            || item.value(QStringLiteral("kind")).toString() != QLatin1String("song"))
            continue;
        Track track = baseTrack();
        track.id = QStringLiteral("itunes_")
            + item.value(QStringLiteral("trackId")).toVariant().toString();
        track.title = item.value(QStringLiteral("trackName")).toString().trimmed();
        track.artist = item.value(QStringLiteral("artistName")).toString().trimmed();
        track.album = item.value(QStringLiteral("collectionName")).toString().trimmed();
        track.durationSec = item.value(QStringLiteral("trackTimeMillis")).toInt() / 1000;
        track.artworkUrl = item.value(QStringLiteral("artworkUrl100"))
                               .toString()
                               .replace(QStringLiteral("100x100bb.jpg"),
                                        QStringLiteral("600x600bb.jpg"));
        track.genre = item.value(QStringLiteral("primaryGenreName")).toString().trimmed();
        if (track.title.isEmpty())
            continue;
        ensureDisplayData(track);
        tracks.append(track);
    }
    return tracks;
}

void RecommendationClient::fetchRecommendations(const QStringList &seedArtists,
                                                const QStringList &seedGenres, int generation)
{
    m_generation = generation;
    m_pending = 0;
    m_collected.clear();
    m_lastError.clear();

    const QStringList artists = seedArtists.mid(0, 3);
    const QStringList genres = seedGenres.mid(0, 2);
    if (artists.isEmpty() && genres.isEmpty()) {
        emit recommendationsFailed(generation, tr("No seed artists or genres to recommend from"));
        return;
    }

    for (const QString &artist : artists) {
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("q"), artist);
        query.addQueryItem(QStringLiteral("limit"), QStringLiteral("1"));
        QUrl url(QStringLiteral("https://api.deezer.com/search/artist"));
        url.setQuery(query);
        ++m_pending;
        QNetworkReply *reply = m_network->get(jsonRequest(url));
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, artist, generation] { onArtistSearchReply(reply, artist, generation); });
    }
    for (const QString &genre : genres) {
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("term"), genre);
        query.addQueryItem(QStringLiteral("entity"), QStringLiteral("song"));
        query.addQueryItem(QStringLiteral("limit"), QStringLiteral("25"));
        QUrl url(QStringLiteral("https://itunes.apple.com/search"));
        url.setQuery(query);
        ++m_pending;
        QNetworkReply *reply = m_network->get(jsonRequest(url));
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, generation] { onItunesReply(reply, generation); });
    }
}

void RecommendationClient::onArtistSearchReply(QNetworkReply *reply, const QString &artist,
                                               int generation)
{
    reply->deleteLater();
    if (generation != m_generation)
        return;
    if (reply->error() != QNetworkReply::NoError) {
        failSource(generation, reply->errorString());
        return;
    }
    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonArray data = document.object().value(QStringLiteral("data")).toArray();
    QString artistId;
    for (const QJsonValue &value : data) {
        const QJsonObject item = value.toObject();
        if (item.value(QStringLiteral("name")).toString().compare(artist, Qt::CaseInsensitive) == 0
            || artistId.isEmpty()) {
            artistId = item.value(QStringLiteral("id")).toVariant().toString();
            if (item.value(QStringLiteral("name")).toString().compare(artist, Qt::CaseInsensitive) == 0)
                break;
        }
    }
    if (artistId.isEmpty()) {
        failSource(generation, tr("Artist not found on Deezer: %1").arg(artist));
        return;
    }
    const QUrl url(QStringLiteral("https://api.deezer.com/radio/%1/tracks?limit=25").arg(artistId));
    ++m_pending; // radio request replaces the search slot
    QNetworkReply *radioReply = m_network->get(jsonRequest(url));
    connect(radioReply, &QNetworkReply::finished, this,
            [this, radioReply, generation] { onRadioReply(radioReply, generation); });
    sourceFinished(generation);
}

void RecommendationClient::onRadioReply(QNetworkReply *reply, int generation)
{
    reply->deleteLater();
    if (generation != m_generation)
        return;
    if (reply->error() != QNetworkReply::NoError) {
        failSource(generation, reply->errorString());
        return;
    }
    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonArray data = document.object().value(QStringLiteral("data")).toArray();
    m_collected += parseDeezerRadioTracks(data);
    sourceFinished(generation);
}

void RecommendationClient::onItunesReply(QNetworkReply *reply, int generation)
{
    reply->deleteLater();
    if (generation != m_generation)
        return;
    if (reply->error() != QNetworkReply::NoError) {
        failSource(generation, reply->errorString());
        return;
    }
    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonArray results = document.object().value(QStringLiteral("results")).toArray();
    m_collected += parseItunesSearchResults(results);
    sourceFinished(generation);
}

void RecommendationClient::failSource(int generation, const QString &error)
{
    if (generation != m_generation)
        return;
    m_lastError = error;
    sourceFinished(generation);
}

void RecommendationClient::sourceFinished(int generation)
{
    if (generation != m_generation)
        return;
    if (--m_pending > 0)
        return;
    if (m_collected.isEmpty()) {
        emit recommendationsFailed(
            generation, m_lastError.isEmpty() ? tr("No recommendations found") : m_lastError);
        return;
    }
    // Dedup by track key, first wins.
    QVector<Track> deduped;
    QSet<QString> seen;
    for (const Track &track : m_collected) {
        const QString key = trackKey(track);
        if (!seen.contains(key)) {
            seen.insert(key);
            deduped.append(track);
        }
    }
    emit recommendationsReady(generation, deduped);
}

} // namespace moodify
