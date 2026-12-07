#include "MetadataClient.h"

#include "MusicBrainzClient.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>



namespace moodify {
namespace {

constexpr qint64 kThrottleMs = 1100;

QString removeBracketed(QString text) {
    static const QRegularExpression bracket(
        QStringLiteral(R"([\(\[\{][^\)\]\}]*[\)\]\}])"));
    text.remove(bracket);
    return text;
}


QString normalizeForMatch(QString text) {
    text = removeBracketed(text.toLower());

    static const QRegularExpression featuring(
        QStringLiteral(R"(\b(?:feat(?:uring)?|ft)\.?\s+.*$)"));
    text.remove(featuring);

    static const QRegularExpression punctuation(QStringLiteral(R"([^\p{L}\p{N}]+)"));
    text.replace(punctuation, QStringLiteral(" "));
    return text.simplified();
}

QStringList tokenList(const QString &text) {
    return normalizeForMatch(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

double tokenSimilarityForTokens(const QStringList &leftTokens, const QStringList &rightTokens) {
    if (leftTokens.isEmpty() || rightTokens.isEmpty())
        return 0.0;

    const QSet<QString> leftSet(leftTokens.begin(), leftTokens.end());
    const QSet<QString> rightSet(rightTokens.begin(), rightTokens.end());

    int common = 0;
    for (const QString &token : leftSet) {
        if (rightSet.contains(token))
            ++common;
    }
    if (common == 0)
        return 0.0;

    const double dice = (2.0 * common) / double(leftSet.size() + rightSet.size());

    const QString joinedLeft = leftTokens.join(QLatin1Char(' '));
    const QString joinedRight = rightTokens.join(QLatin1Char(' '));
    double containment = 0.0;
    if (joinedLeft.contains(joinedRight) || joinedRight.contains(joinedLeft)) {
        containment = double(qMin(joinedLeft.size(), joinedRight.size()))
            / double(qMax(joinedLeft.size(), joinedRight.size()));
    }

    return qMax(dice, containment);
}

double tokenSimilarity(const QString &left, const QString &right) {
    return tokenSimilarityForTokens(tokenList(left), tokenList(right));
}

int commonTokenCountForTokens(const QStringList &leftTokens, const QStringList &rightTokens) {
    const QSet<QString> rightSet(rightTokens.begin(), rightTokens.end());

    int common = 0;
    for (const QString &token : leftTokens) {
        if (rightSet.contains(token))
            ++common;
    }
    return common;
}

int commonTokenCount(const QString &left, const QString &right) {
    return commonTokenCountForTokens(tokenList(left), tokenList(right));
}


QString cleanSearchTerm(const Track &track) {
    const QString original = track.searchQuery().simplified();
    QString text = removeBracketed(original);

    static const QRegularExpression noise(
        QStringLiteral(R"(\b(?:official|audio|lyrics?|video|visuali[sz]er|hd|hq|mv)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    text.remove(noise);
    text = text.simplified();

    static const QRegularExpression trailingSeparators(QStringLiteral(R"([\s\-|]+$)"));
    text.remove(trailingSeparators);

    return text.isEmpty() ? original : text;
}

TrackMetadata metadataFromJson(const QJsonObject &object) {
    TrackMetadata metadata;
    metadata.title = object.value(QStringLiteral("trackName")).toString().trimmed();
    metadata.artist = object.value(QStringLiteral("artistName")).toString().trimmed();
    metadata.album = object.value(QStringLiteral("collectionName")).toString().trimmed();
    metadata.genre = object.value(QStringLiteral("primaryGenreName")).toString().trimmed();
    metadata.artworkUrl = object.value(QStringLiteral("artworkUrl100")).toString();
    metadata.artworkUrl.replace(QStringLiteral("100x100bb"), QStringLiteral("600x600bb"));

    const QString releaseDate = object.value(QStringLiteral("releaseDate")).toString();
    if (releaseDate.size() >= 4) {
        bool ok = false;
        const int year = releaseDate.left(4).toInt(&ok);
        if (ok)
            metadata.year = year;
    }
    return metadata;
}

QString cacheKeyFor(const Track &track) {
    return (track.artist.trimmed() + QLatin1Char('|') + track.title.trimmed()).toLower();
}

}

MetadataClient::MetadataClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network), m_delayTimer(new QTimer(this)) {
    qRegisterMetaType<TrackMetadata>("TrackMetadata");
    m_delayTimer->setSingleShot(true);
    connect(m_delayTimer, &QTimer::timeout, this, &MetadataClient::startPending);

    m_musicBrainz = new MusicBrainzClient(network, this);
    connect(m_musicBrainz, &MusicBrainzClient::ready, this,
            [this](const QString &key, const QString &genre, const QString &coverArtUrl) {
                if (!m_waitingForMusicBrainz || key != m_mbKey)
                    return;
                m_waitingForMusicBrainz = false;
                TrackMetadata merged = m_mbBase;
                if (merged.genre.isEmpty())
                    merged.genre = genre;
                if (merged.artworkUrl.isEmpty())
                    merged.artworkUrl = coverArtUrl;
                insertCache(m_mbTrack, merged);
                emit metadataReady(m_mbTrack, merged);
            });
    connect(m_musicBrainz, &MusicBrainzClient::failed, this, [this](const QString &key) {
        if (!m_waitingForMusicBrainz || key != m_mbKey)
            return;
        m_waitingForMusicBrainz = false;
        if (!m_mbBase.title.isEmpty()) {
            insertCache(m_mbTrack, m_mbBase);
            emit metadataReady(m_mbTrack, m_mbBase);
        } else {
            emit metadataFailed(m_mbTrack, QStringLiteral("No confident album match."));
        }
    });
}

MetadataClient::~MetadataClient() {
    cancel();
}

void MetadataClient::insertCache(const Track &track, const TrackMetadata &metadata) {
    if (m_cache.size() > 1000)
        m_cache.clear();
    m_cache.insert(cacheKeyFor(track), metadata);
}

void MetadataClient::fetch(const Track &track, bool force) {
    m_delayTimer->stop();
    m_hasPending = false;
    m_waitingForMusicBrainz = false;


    if (m_reply) {
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        ++m_generation;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }

    if (track.title.trimmed().isEmpty()) {
        emit metadataFailed(track, QStringLiteral("Track has no title."));
        return;
    }

    if (!force) {
        const auto it = m_cache.constFind(cacheKeyFor(track));
        if (it != m_cache.constEnd()) {
            const Track cachedTrack = track;
            const TrackMetadata metadata = it.value();
            QTimer::singleShot(0, this, [this, cachedTrack, metadata] {
                emit metadataReady(cachedTrack, metadata);
            });
            return;
        }
    }

    if (!m_network) {
        emit metadataFailed(track, QStringLiteral("Network manager unavailable."));
        return;
    }

    m_pendingTrack = track;
    m_hasPending = true;


    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 elapsed = m_lastRequestMs > 0 ? now - m_lastRequestMs : kThrottleMs;
    const qint64 wait = qBound<qint64>(0, kThrottleMs - elapsed, kThrottleMs);
    m_delayTimer->start(int(wait));
}

void MetadataClient::cancel() {
    ++m_generation;
    m_delayTimer->stop();
    m_hasPending = false;
    m_waitingForMusicBrainz = false;
    m_pendingTrack = Track{};

    if (m_reply) {
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void MetadataClient::startPending() {
    if (!m_hasPending || !m_network)
        return;

    const Track track = m_pendingTrack;
    m_hasPending = false;
    m_pendingTrack = Track{};
    sendRequest(track);
}

void MetadataClient::sendRequest(const Track &track) {
    m_lastRequestMs = QDateTime::currentMSecsSinceEpoch();

    QUrl url(QStringLiteral("https://itunes.apple.com/search"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("term"), cleanSearchTerm(track));
    query.addQueryItem(QStringLiteral("media"), QStringLiteral("music"));
    query.addQueryItem(QStringLiteral("entity"), QStringLiteral("song"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("8"));
    url.setQuery(query);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("MusicPlayer/0.1 (Windows)"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(12000);

    QNetworkReply *reply = m_network->get(request);
    m_reply = reply;
    const quint64 generation = ++m_generation;

    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, track] {
        if (reply != m_reply || generation != m_generation) {
            reply->deleteLater();
            return;
        }
        m_reply = nullptr;
        handleReply(track, reply);
        reply->deleteLater();
    });
}

void MetadataClient::handleReply(const Track &track, QNetworkReply *reply) {
    if (reply->error() != QNetworkReply::NoError) {
        finishWithMusicBrainz(track, TrackMetadata{});
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        emit metadataFailed(track, QStringLiteral("Invalid response from iTunes."));
        return;
    }

    // Tokenize the query track once; previously each candidate
    // re-normalized/re-split both titles and both artists.
    const QStringList trackTitleTokens = tokenList(track.title);
    const QStringList trackArtistTokens = tokenList(track.artist);
    if (trackTitleTokens.isEmpty()) {
        emit metadataFailed(track, QStringLiteral("No confident album match."));
        return;
    }

    const QJsonArray results = document.object().value(QStringLiteral("results")).toArray();
    TrackMetadata best;
    double bestScore = 0.0;

    for (const QJsonValue &value : results) {
        if (!value.isObject())
            continue;

        const TrackMetadata candidate = metadataFromJson(value.toObject());
        if (candidate.title.isEmpty())
            continue;

        const QStringList candidateTitleTokens = tokenList(candidate.title);
        if (commonTokenCountForTokens(trackTitleTokens, candidateTitleTokens) == 0)
            continue;

        const double titleScore = tokenSimilarityForTokens(trackTitleTokens, candidateTitleTokens);
        const double artistScore = track.artist.trimmed().isEmpty()
            ? titleScore
            : tokenSimilarityForTokens(trackArtistTokens, tokenList(candidate.artist));
        const double score = titleScore * 0.6 + artistScore * 0.4;

        if (score > bestScore) {
            bestScore = score;
            best = candidate;
        }
    }

    if (best.title.isEmpty() || bestScore < 0.25) {
        finishWithMusicBrainz(track, TrackMetadata{});
        return;
    }

    if (best.genre.isEmpty() || best.artworkUrl.isEmpty()) {
        finishWithMusicBrainz(track, best);
        return;
    }

    insertCache(track, best);
    emit metadataReady(track, best);
}

void MetadataClient::finishWithMusicBrainz(const Track &track, const TrackMetadata &base) {
    if (!m_musicBrainz) {
        if (!base.title.isEmpty()) {
            insertCache(track, base);
            emit metadataReady(track, base);
        } else {
            emit metadataFailed(track, QStringLiteral("No confident album match."));
        }
        return;
    }
    m_mbTrack = track;
    m_mbBase = base;
    m_mbKey = cacheKeyFor(track);
    m_waitingForMusicBrainz = true;
    Track probe = track;
    probe.title = originalTrackTitle(probe);
    m_musicBrainz->fetch(m_mbKey, probe.title, track.artist);
}

} // namespace moodify

