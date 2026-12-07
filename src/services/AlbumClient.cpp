#include "AlbumClient.h"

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

int matchScore(const QString &candidate, const QString &wantTitle, const QString &wantArtist)
{
    const QString candFull = normalize(candidate);
    const QString candCore = coreTitle(candidate);
    const QString wantFull = normalize(wantTitle);
    const QString wantCore = coreTitle(wantTitle);

    int score = 0;
    if (candCore == wantCore && !candCore.isEmpty())
        score = 100;
    else if (candFull == wantFull)
        score = 95;
    else if (candCore.startsWith(wantCore + QLatin1Char(' ')))
        score = 70;
    else if (wantCore.startsWith(candCore) && !candCore.isEmpty())
        score = 60;
    else if (candCore.contains(wantCore) || wantCore.contains(candCore))
        score = 50;
    else
        return 0;


    const bool candIsSingle = candFull.endsWith(QStringLiteral("single"));
    const bool wantIsSingle = wantFull.endsWith(QStringLiteral("single"));
    if (candIsSingle && !wantIsSingle)
        score -= 45;

    return score;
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

AlbumClient::AlbumClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network)
{
}

void AlbumClient::fetchAlbumTracks(const QString &albumTitle, const QString &artistHint)
{
    m_albumTitle = albumTitle;
    m_artistHint = artistHint;
    m_retriedTitleOnly = false;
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

void AlbumClient::requestSearch(const QString &term, quint64 generation)
{
    QUrl url(QStringLiteral("https://itunes.apple.com/search"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("term"), term);
    query.addQueryItem(QStringLiteral("media"), QStringLiteral("music"));
    query.addQueryItem(QStringLiteral("entity"), QStringLiteral("album"));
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

void AlbumClient::onSearchReply(QNetworkReply *reply)
{
    if (reply->error() != QNetworkReply::NoError) {
        fail(reply->errorString());
        return;
    }

    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonArray results = document.object().value(QStringLiteral("results")).toArray();

    QString bestId;
    QString bestArtist;
    int bestScore = 0;
    for (const QJsonValue &value : results) {
        const QJsonObject album = value.toObject();
        const QString name = album.value(QStringLiteral("collectionName")).toString();
        const QString id = album.value(QStringLiteral("collectionId")).toVariant().toString();
        if (id.isEmpty() || name.isEmpty())
            continue;

        int score = matchScore(name, m_albumTitle, m_artistHint);
        if (score <= 0)
            continue;
        const QString artist = album.value(QStringLiteral("artistName")).toString();
        if (artistMatches(artist, m_artistHint))
            score += 30;
        else if (!m_artistHint.trimmed().isEmpty())
            score -= 60;




        if (score > bestScore) {
            bestScore = score;
            bestId = id;
            bestArtist = artist;
        }
    }

    if (bestId.isEmpty() || bestScore < 50) {


        if (!m_retriedTitleOnly && !m_albumTitle.isEmpty()
            && normalize(m_artistHint + QLatin1Char(' ') + m_albumTitle) != normalize(m_albumTitle)) {
            m_retriedTitleOnly = true;
            requestSearch(m_albumTitle, m_generation);
            return;
        }
        fail(QStringLiteral("Album not found."));
        return;
    }
    m_matchedArtist = bestArtist;

    QUrl url(QStringLiteral("https://itunes.apple.com/lookup"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("id"), bestId);
    query.addQueryItem(QStringLiteral("entity"), QStringLiteral("song"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("500"));
    url.setQuery(query);

    const quint64 generation = m_generation;
    QNetworkReply *lookupReply = m_network->get(makeRequest(url));
    m_currentReply = lookupReply;
    connect(lookupReply, &QNetworkReply::finished, this, [this, lookupReply, generation] {
        if (m_currentReply == lookupReply)
            m_currentReply = nullptr;
        if (generation == m_generation)
            onLookupReply(lookupReply);
        lookupReply->deleteLater();
    });
}

void AlbumClient::onLookupReply(QNetworkReply *reply)
{
    if (reply->error() != QNetworkReply::NoError) {
        fail(reply->errorString());
        return;
    }

    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonArray results = document.object().value(QStringLiteral("results")).toArray();

    struct AlbumTrack {
        int disc = 1;
        int number = 0;
        Track track;
    };
    QVector<AlbumTrack> albumTracks;
    for (const QJsonValue &value : results) {
        const QJsonObject item = value.toObject();
        if (item.value(QStringLiteral("wrapperType")).toString() != QStringLiteral("track")
            || item.value(QStringLiteral("kind")).toString() != QStringLiteral("song"))
            continue;

        Track track;

        track.source = TrackSource::Spotify;
        track.title = item.value(QStringLiteral("trackName")).toString().trimmed();
        track.artist = item.value(QStringLiteral("artistName")).toString().trimmed();
        track.album = item.value(QStringLiteral("collectionName")).toString().trimmed();
        track.albumId = item.value(QStringLiteral("collectionId")).toVariant().toString();
        track.genre = item.value(QStringLiteral("primaryGenreName")).toString().trimmed();
        track.durationSec = int(item.value(QStringLiteral("trackTimeMillis")).toDouble() / 1000);
        track.artworkUrl = item.value(QStringLiteral("artworkUrl100")).toString()
                               .replace(QStringLiteral("100x100bb"),
                                        QStringLiteral("600x600bb"));
        track.explicitFlag =
            item.value(QStringLiteral("trackExplicitness")).toString() == QStringLiteral("explicit");
        const QString releaseDate = item.value(QStringLiteral("releaseDate")).toString();
        if (releaseDate.size() >= 4)
            track.year = releaseDate.left(4).toInt();
        if (track.title.isEmpty())
            continue;

        ensureDisplayData(track);
        albumTracks.append({qMax(1, item.value(QStringLiteral("discNumber")).toInt()),
                            item.value(QStringLiteral("trackNumber")).toInt(), track});
    }

    if (albumTracks.isEmpty()) {
        fail(QStringLiteral("Album has no tracks."));
        return;
    }

    std::stable_sort(albumTracks.begin(), albumTracks.end(),
                     [](const AlbumTrack &a, const AlbumTrack &b) {
                         if (a.disc != b.disc)
                             return a.disc < b.disc;
                         return a.number < b.number;
                     });

    QVector<Track> tracks;
    tracks.reserve(albumTracks.size());
    for (const AlbumTrack &entry : albumTracks)
        tracks.append(entry.track);

    qInfo() << "Album fetch: loaded" << tracks.size() << "tracks for" << m_albumTitle;
    emit albumTracksLoaded(m_albumTitle, m_matchedArtist, tracks);
}

void AlbumClient::fail(const QString &error)
{
    qInfo() << "Album fetch failed for" << m_albumTitle << ":" << error;
    emit albumFetchFailed(m_albumTitle, error);
}

} // namespace moodify

