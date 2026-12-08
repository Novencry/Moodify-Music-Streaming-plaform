#include "DeezerAlbumClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>



namespace moodify {
namespace {

const QString kApiBase = QStringLiteral("https://api.deezer.com");

QNetworkRequest makeRequest(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/1.0 (Windows)"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(12000);
    return request;
}


QString normalize(const QString &text)
{
    QString out;
    bool lastWasSpace = true;
    for (const QChar ch : text.toLower()) {
        if (ch.isLetterOrNumber()) {
            out.append(ch);
            lastWasSpace = false;
        } else if (!lastWasSpace) {
            out.append(QLatin1Char(' '));
            lastWasSpace = true;
        }
    }
    return out.trimmed();
}


QString coreTitle(const QString &text)
{
    QString stripped;
    bool paren = false;
    bool bracket = false;
    for (const QChar ch : text) {
        if (ch == QLatin1Char('('))
            paren = true;
        else if (ch == QLatin1Char(')'))
            paren = false;
        else if (ch == QLatin1Char('['))
            bracket = true;
        else if (ch == QLatin1Char(']'))
            bracket = false;
        else if (!paren && !bracket)
            stripped.append(ch);
    }
    return normalize(stripped);
}

int matchScore(const QString &candidate, const QString &wantTitle)
{
    const QString candFull = normalize(candidate);
    const QString candCore = coreTitle(candidate);
    const QString wantFull = normalize(wantTitle);
    const QString wantCore = coreTitle(wantTitle);

    if (candCore == wantCore && !candCore.isEmpty())
        return 100;
    if (candFull == wantFull)
        return 95;
    if (candCore.startsWith(wantCore + QLatin1Char(' ')))
        return 70;
    if (wantCore.startsWith(candCore) && !candCore.isEmpty())
        return 60;
    if (candCore.contains(wantCore) || wantCore.contains(candCore))
        return 50;
    return 0;
}

bool artistMatches(const QString &candidateArtist, const QString &artistHint)
{
    if (artistHint.trimmed().isEmpty())
        return false;
    const QString cand = normalize(candidateArtist);
    const QStringList parts = artistHint.split(
        QRegularExpression(QStringLiteral("[,&]")), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString p = normalize(part);
        if (!p.isEmpty() && (cand == p || cand.contains(p) || p.contains(cand)))
            return true;
    }
    return false;
}

}

DeezerAlbumClient::DeezerAlbumClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network)
{
}

void DeezerAlbumClient::fetchAlbumTracks(const QString &albumTitle, const QString &artistHint)
{
    m_albumTitle = albumTitle;
    m_artistHint = artistHint;
    m_albumId.clear();
    m_retriedTitleOnly = false;
    m_pendingTracks.clear();
    const quint64 generation = ++m_generation;
    if (m_currentReply) {
        m_currentReply->abort();
        m_currentReply->deleteLater();
        m_currentReply = nullptr;
    }

    if (!m_network) {
        fail(QStringLiteral("Network manager unavailable."));
        return;
    }

    const QString term = (artistHint + QLatin1Char(' ') + albumTitle).trimmed();
    requestSearch(term, generation);
}

void DeezerAlbumClient::requestSearch(const QString &term, quint64 generation)
{
    QUrl url(kApiBase + QStringLiteral("/search/album"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), term);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("25"));
    url.setQuery(query);

    QNetworkReply *reply = m_network->get(makeRequest(url));
    m_currentReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        if (m_currentReply == reply)
            m_currentReply = nullptr;
        if (generation == m_generation)
            onSearchReply(reply);
        reply->deleteLater();
    });
}

void DeezerAlbumClient::onSearchReply(QNetworkReply *reply)
{
    if (reply->error() != QNetworkReply::NoError) {
        fail(reply->errorString());
        return;
    }

    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonArray results = document.object().value(QStringLiteral("data")).toArray();

    QString bestId;
    int bestScore = 0;
    for (const QJsonValue &value : results) {
        const QJsonObject album = value.toObject();
        const QString name = album.value(QStringLiteral("title")).toString();
        const QString id = album.value(QStringLiteral("id")).toVariant().toString();
        if (id.isEmpty() || name.isEmpty())
            continue;

        int score = matchScore(name, m_albumTitle);
        if (score <= 0)
            continue;
        const QString artist = album.value(QStringLiteral("artist"))
                                   .toObject()
                                   .value(QStringLiteral("name"))
                                   .toString();
        if (artistMatches(artist, m_artistHint))
            score += 30;
        else if (!m_artistHint.trimmed().isEmpty())
            score -= 60;
        if (album.value(QStringLiteral("nb_tracks")).toInt() == 1)
            score -= 25;


        if (score > bestScore) {
            bestScore = score;
            bestId = id;
        }
    }

    if (bestId.isEmpty() || bestScore < 50) {


        if (!m_retriedTitleOnly && !m_albumTitle.isEmpty()
            && normalize(m_artistHint + QLatin1Char(' ') + m_albumTitle) != normalize(m_albumTitle)) {
            m_retriedTitleOnly = true;
            requestSearch(m_albumTitle, m_generation);
            return;
        }
        fail(QStringLiteral("Album not found on Deezer."));
        return;
    }
    m_albumId = bestId;
    m_pendingTracks.clear();

    QUrl url(kApiBase + QStringLiteral("/album/") + bestId);
    const quint64 generation = m_generation;
    QNetworkReply *albumReply = m_network->get(makeRequest(url));
    m_currentReply = albumReply;
    connect(albumReply, &QNetworkReply::finished, this, [this, albumReply, generation] {
        if (m_currentReply == albumReply)
            m_currentReply = nullptr;
        if (generation == m_generation)
            onAlbumReply(albumReply);
        albumReply->deleteLater();
    });
}

void DeezerAlbumClient::onAlbumReply(QNetworkReply *reply)
{
    if (reply->error() != QNetworkReply::NoError) {
        fail(reply->errorString());
        return;
    }

    const QJsonObject album = QJsonDocument::fromJson(reply->readAll()).object();
    m_albumName = album.value(QStringLiteral("title")).toString().trimmed();
    if (m_albumName.isEmpty())
        m_albumName = m_albumTitle;
    m_albumArtist = album.value(QStringLiteral("artist"))
                        .toObject()
                        .value(QStringLiteral("name"))
                        .toString()
                        .trimmed();
    if (m_albumArtist.isEmpty())
        m_albumArtist = m_artistHint;
    m_artworkUrl = album.value(QStringLiteral("cover_big")).toString();
    if (m_artworkUrl.isEmpty())
        m_artworkUrl = album.value(QStringLiteral("cover_xl")).toString();
    const QString releaseDate = album.value(QStringLiteral("release_date")).toString();
    m_albumYear = releaseDate.size() >= 4 ? releaseDate.left(4).toInt() : 0;

    // The album response embeds its tracklist (tracks.data): use it
    // directly and only paginate via /tracks when it is truncated.
    const QJsonArray embedded = album.value(QStringLiteral("tracks"))
                                    .toObject()
                                    .value(QStringLiteral("data"))
                                    .toArray();
    if (!embedded.isEmpty()) {
        appendTrackItems(embedded);
        const int total = album.value(QStringLiteral("nb_tracks")).toInt();
        if (total > m_pendingTracks.size())
            requestTracks(m_pendingTracks.size());
        else
            finishPendingTracks();
        return;
    }

    requestTracks(0);
}

void DeezerAlbumClient::requestTracks(int index)
{
    QUrl url(kApiBase + QStringLiteral("/album/") + m_albumId + QStringLiteral("/tracks"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("100"));
    query.addQueryItem(QStringLiteral("index"), QString::number(index));
    url.setQuery(query);

    const quint64 generation = m_generation;
    QNetworkReply *reply = m_network->get(makeRequest(url));
    m_currentReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, index] {
        if (m_currentReply == reply)
            m_currentReply = nullptr;
        if (generation == m_generation)
            onTracksReply(reply);
        reply->deleteLater();
        Q_UNUSED(index)
    });
}

void DeezerAlbumClient::onTracksReply(QNetworkReply *reply)
{
    if (reply->error() != QNetworkReply::NoError) {
        fail(reply->errorString());
        return;
    }

    const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
    const QJsonArray items = root.value(QStringLiteral("data")).toArray();
    const int total = root.value(QStringLiteral("total")).toInt();

    appendTrackItems(items);

    if (total > m_pendingTracks.size() && !items.isEmpty() && m_pendingTracks.size() < 500) {
        requestTracks(m_pendingTracks.size());
        return;
    }

    finishPendingTracks();
}

void DeezerAlbumClient::appendTrackItems(const QJsonArray &items)
{
    for (const QJsonValue &value : items) {
        const QJsonObject item = value.toObject();
        Track track;

        track.source = TrackSource::Spotify;
        track.title = item.value(QStringLiteral("title")).toString().trimmed();
        track.artist = item.value(QStringLiteral("artist"))
                           .toObject()
                           .value(QStringLiteral("name"))
                           .toString()
                           .trimmed();
        if (track.artist.isEmpty())
            track.artist = m_albumArtist;
        track.album = m_albumName;
        track.albumId = m_albumId;
        track.durationSec = item.value(QStringLiteral("duration")).toInt();
        track.artworkUrl = m_artworkUrl;
        track.explicitFlag = item.value(QStringLiteral("explicit_lyrics")).toBool();
        track.year = m_albumYear;
        if (track.title.isEmpty())
            continue;

        ensureDisplayData(track);
        m_pendingTracks.append({qMax(1, item.value(QStringLiteral("disk_number")).toInt()),
                                item.value(QStringLiteral("track_position")).toInt(), track});
    }
}

void DeezerAlbumClient::finishPendingTracks()
{
    if (m_pendingTracks.isEmpty()) {
        fail(QStringLiteral("Album has no tracks on Deezer."));
        return;
    }

    std::stable_sort(m_pendingTracks.begin(), m_pendingTracks.end(),
                     [](const PendingTrack &a, const PendingTrack &b) {
                         if (a.disc != b.disc)
                             return a.disc < b.disc;
                         return a.number < b.number;
                     });

    QVector<Track> tracks;
    tracks.reserve(m_pendingTracks.size());
    for (const PendingTrack &entry : std::as_const(m_pendingTracks))
        tracks.append(entry.track);
    m_pendingTracks.clear();

    qInfo() << "Deezer album fetch: loaded" << tracks.size() << "tracks for" << m_albumTitle;
    emit albumTracksLoaded(m_albumTitle, m_albumArtist, tracks);
}

void DeezerAlbumClient::fail(const QString &error)
{
    qInfo() << "Deezer album fetch failed for" << m_albumTitle << ":" << error;
    emit albumFetchFailed(m_albumTitle, error);
}

void DeezerAlbumClient::searchTracks(const QString &query, int limit)
{
    const quint64 generation = ++m_searchGeneration;
    if (m_searchReply) {
        m_searchReply->abort();
        m_searchReply->deleteLater();
        m_searchReply = nullptr;
    }
    if (!m_network || query.trimmed().isEmpty()) {
        emit trackSearchFailed(QStringLiteral("Network manager unavailable."));
        return;
    }

    QUrl url(kApiBase + QStringLiteral("/search/track"));
    QUrlQuery urlQuery;
    urlQuery.addQueryItem(QStringLiteral("q"), query);
    urlQuery.addQueryItem(QStringLiteral("limit"), QString::number(qBound(1, limit, 100)));
    url.setQuery(urlQuery);

    QNetworkReply *reply = m_network->get(makeRequest(url));
    m_searchReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        if (generation != m_searchGeneration)
            return;
        if (m_searchReply == reply)
            m_searchReply = nullptr;
        if (reply->error() != QNetworkReply::NoError) {
            emit trackSearchFailed(reply->errorString());
            return;
        }
        const QJsonArray data =
            QJsonDocument::fromJson(reply->readAll()).object()
                .value(QStringLiteral("data"))
                .toArray();
        QVector<Track> tracks;
        tracks.reserve(data.size());
        for (const QJsonValue &value : data) {
            const QJsonObject item = value.toObject();
            Track track;
            // Same convention as the album path: Spotify-sourced, so
            // playback resolves via yt-dlp search instead of the
            // 30-second Deezer preview stream.
            track.source = TrackSource::Spotify;
            track.id = QStringLiteral("deezer:%1")
                           .arg(item.value(QStringLiteral("id")).toVariant().toString());
            track.albumId = track.id;
            track.title = item.value(QStringLiteral("title")).toString().trimmed();
            track.artist =
                item.value(QStringLiteral("artist"))
                    .toObject()
                    .value(QStringLiteral("name"))
                    .toString()
                    .trimmed();
            const QJsonObject album = item.value(QStringLiteral("album")).toObject();
            track.album = album.value(QStringLiteral("title")).toString().trimmed();
            track.artworkUrl = album.value(QStringLiteral("cover_big")).toString();
            if (track.artworkUrl.isEmpty())
                track.artworkUrl =
                    item.value(QStringLiteral("artist"))
                        .toObject()
                        .value(QStringLiteral("picture_big"))
                        .toString();
            track.durationSec = item.value(QStringLiteral("duration")).toInt();
            track.explicitFlag = item.value(QStringLiteral("explicit_lyrics")).toBool();
            if (track.title.isEmpty())
                continue;
            ensureDisplayData(track);
            tracks.append(track);
        }
        emit trackSearchLoaded(tracks);
    });
}

} // namespace moodify

