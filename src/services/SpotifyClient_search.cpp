#include "SpotifyClient.h"
#include "SpotifyClient_p.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThreadPool>
#include <QUrl>
#include <QUrlQuery>

namespace moodify {

using namespace detail;
void SpotifyClient::cancelSearch() {
    ++m_searchGeneration;
    ++m_podcastGeneration;
    if (m_searchReply) {
        // Disconnect first: abort() makes finished() fire later, and
        // that lambda captures the raw reply — without the disconnect
        // it would call reply->deleteLater() a second time (and read
        // the reply) after our deferred deletion may already have
        // destroyed it. This was the search-crash fault signature
        // (access violation inside QObject::deleteLater).
        QNetworkReply *reply = m_searchReply;
        m_searchReply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void SpotifyClient::searchTracks(const QString &query, int limit) {
    if (!isAuthenticated()) {
        emit searchFailed(tr("Not connected to Spotify. Use Spotify → Connect first."));
        return;
    }

    const quint64 generation = ++m_searchGeneration;
    if (m_searchReply) {
        // Disconnect-first supersede (see cancelSearch): the old
        // reply's finished lambda must never run after we take
        // ownership of its deletion here.
        QNetworkReply *reply = m_searchReply;
        m_searchReply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }

    const bool expired = m_expiresAt > 0 && QDateTime::currentSecsSinceEpoch() >= m_expiresAt;
    if (expired && !m_refreshToken.isEmpty()) {
        refreshAccessToken([this, query, limit, generation](bool refreshed) {
            if (generation != m_searchGeneration)
                return;
            if (!refreshed) {
                emit searchFailed(refreshFailureMessage());
                return;
            }
            searchRequest(query, limit, true, generation);
        });
        return;
    }
    searchRequest(query, limit, false, generation);
}

void SpotifyClient::searchRequest(const QString &query, int limit, bool retried,
                                  quint64 generation) {
    if (m_accessToken.isEmpty()) {
        emit searchFailed(tr("Spotify session expired. Use Spotify → Connect again."));
        return;
    }

    QUrl url(kApiBase + QStringLiteral("/search"));
    QUrlQuery queryParams;
    queryParams.addQueryItem("q", query);
    queryParams.addQueryItem("type", "track");
    queryParams.addQueryItem("limit", QString::number(qBound(1, limit, 50)));
    url.setQuery(queryParams);

    QNetworkRequest request(url);
    request.setTransferTimeout(12000);
    request.setRawHeader("Authorization", "Bearer " + m_accessToken.toUtf8());

    QNetworkReply *reply = m_net->get(request);
    m_searchReply = reply;
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, query, limit, retried, generation]() {
        if (m_searchReply == reply)
            m_searchReply = nullptr;
        if (generation != m_searchGeneration) {
            reply->deleteLater();
            return; // superseded by a newer search
        }
        // Snapshot everything needed off the reply BEFORE scheduling
        // its deletion, then parse the JSON on the thread pool: the
        // finished handler must not keep the GUI thread busy parsing
        // while the user is still typing the next query.
        const QByteArray data = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QNetworkReply::NetworkError networkError = reply->error();
        reply->deleteLater();

        if (status == 401 && !retried && !m_refreshToken.isEmpty()) {
            refreshAccessToken([this, query, limit, generation](bool refreshed) {
                if (generation != m_searchGeneration)
                    return;
                if (!refreshed) {
                    emit searchFailed(refreshFailureMessage());
                    return;
                }
                searchRequest(query, limit, true, generation);
            });
            return;
        }

        if (networkError != QNetworkReply::NoError) {
            emit searchFailed(tr("Spotify search failed (HTTP %1): %2")
                                  .arg(status)
                                  .arg(QString::fromUtf8(data).left(300)));
            return;
        }

        QThreadPool::globalInstance()->start([this, generation, data] {
            QVector<Track> tracks;
            const QJsonArray items = QJsonDocument::fromJson(data)
                                         .object()
                                         .value("tracks")
                                         .toObject()
                                         .value("items")
                                         .toArray();

            for (const QJsonValue &value : items) {
                const Track track = parseTrackObject(value.toObject());
                if (!track.id.isEmpty())
                    tracks.push_back(track);
            }

            QMetaObject::invokeMethod(
                this,
                [this, generation, tracks] {
                    if (generation != m_searchGeneration)
                        return; // superseded while parsing
                    emit searchFinished(tracks);
                },
                Qt::QueuedConnection);
        });
    });
}

void SpotifyClient::searchPodcasts(const QString &query, int limit) {
    const quint64 generation = ++m_podcastGeneration;
    ensureToken(
        [this, query, limit, generation]() {
            if (generation != m_podcastGeneration)
                return;
            QUrl url(kApiBase + QStringLiteral("/search"));
            QUrlQuery params;
            params.addQueryItem("q", query);
            params.addQueryItem("type", "episode");
            params.addQueryItem("limit", QString::number(qBound(1, limit, 50)));
            url.setQuery(params);
            getJson(
                url,
                [this, generation](const QJsonObject &root) {
                    if (generation != m_podcastGeneration)
                        return;
                    QVector<Track> tracks;
                    const QJsonArray items = root.value("episodes")
                                                 .toObject()
                                                 .value("items")
                                                 .toArray();
                    for (const QJsonValue &value : items) {
                        const QJsonObject episode = value.toObject();
                        Track track;
                        track.source = TrackSource::Spotify;
                        track.id = episode.value("id").toString();
                        track.title = episode.value("name").toString();
                        const QJsonObject show = episode.value("show").toObject();
                        const QString publisher = show.value("publisher").toString();
                        track.artist = publisher.isEmpty()
                            ? show.value("name").toString()
                            : publisher;
                        track.album = show.value("name").toString();
                        track.durationSec = episode.value("duration_ms").toInt() / 1000;
                        const QJsonArray images = episode.value("images").toArray();
                        if (!images.isEmpty())
                            track.artworkUrl = images.first().toObject().value("url").toString();
                        if (track.title.isEmpty())
                            continue;
                        tracks.push_back(track);
                    }
                    emit podcastSearchFinished(tracks);
                },
                [this, generation](const QString &error) {
                    if (generation == m_podcastGeneration)
                        emit podcastSearchFailed(error);
                });
        },
        [this, generation](const QString &error) {
            if (generation == m_podcastGeneration)
                emit podcastSearchFailed(error);
        });
}


} // namespace moodify