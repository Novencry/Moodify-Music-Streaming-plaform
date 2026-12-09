#include "SpotifyClient.h"
#include "SpotifyClient_p.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QThreadPool>
#include <QUrl>
#include <QUrlQuery>

namespace moodify {

using namespace detail;
void SpotifyClient::fetchPlaylists() {
    if (!isAuthenticated()) {
        emit playlistsFailed(tr("Not connected to Spotify. Use Spotify → Connect first."));
        return;
    }

    const bool expired = m_expiresAt > 0 && QDateTime::currentSecsSinceEpoch() >= m_expiresAt;
    if ((expired || m_accessToken.isEmpty()) && !m_refreshToken.isEmpty()) {
        refreshAccessToken([this](bool refreshed) {
            if (!refreshed) {
                emit playlistsFailed(refreshFailureMessage());
                return;
            }
            fetchPlaylists();
        });
        return;
    }
    if (m_accessToken.isEmpty()) {
        emit playlistsFailed(tr("Spotify session expired. Use Spotify → Connect again."));
        return;
    }

    QUrl url(kApiBase + QStringLiteral("/me/playlists"));
    QUrlQuery query;
    query.addQueryItem("limit", QStringLiteral("50"));
    url.setQuery(query);

    const quint64 generation = ++m_playlistsGeneration;
    if (m_playlistsReply) {
        m_playlistsReply->abort();
        m_playlistsReply->deleteLater();
        m_playlistsReply = nullptr;
    }
    requestPlaylists(url, false, std::make_shared<QVector<SpotifyPlaylist>>(), generation);
}

void SpotifyClient::requestPlaylists(const QUrl &url, bool retried,
                                     std::shared_ptr<QVector<SpotifyPlaylist>> playlists,
                                     quint64 generation) {
    QNetworkRequest request(url);
    request.setTransferTimeout(12000);
    request.setRawHeader("Authorization", "Bearer " + m_accessToken.toUtf8());

    QNetworkReply *reply = m_net->get(request);
    m_playlistsReply = reply;
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, retried, playlists, generation]() {
                reply->deleteLater();
                if (m_playlistsReply == reply)
                    m_playlistsReply = nullptr;
                if (generation != m_playlistsGeneration)
                    return;
                const QByteArray data = reply->readAll();
                const int status =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

                if (status == 401 && !retried && !m_refreshToken.isEmpty()) {
                    refreshAccessToken([this, generation](bool refreshed) {
                        if (generation != m_playlistsGeneration)
                            return;
                        if (!refreshed) {
                            emit playlistsFailed(refreshFailureMessage());
                            return;
                        }
                        fetchPlaylists();
                    });
                    return;
                }

                if (reply->error() != QNetworkReply::NoError) {
                    emit playlistsFailed(
                        tr("Could not load Spotify playlists (HTTP %1): %2")
                            .arg(status)
                            .arg(QString::fromUtf8(data).left(300)));
                    return;
                }

                const QJsonObject root = QJsonDocument::fromJson(data).object();
                for (const QJsonValue &value : root.value("items").toArray()) {
                    const QJsonObject object = value.toObject();
                    const QString id = object.value("id").toString();
                    if (id.isEmpty())
                        continue;

                    SpotifyPlaylist playlist;
                    playlist.id = id;
                    playlist.name = object.value("name").toString();
                    playlist.owner =
                        object.value("owner").toObject().value("display_name").toString();
                    playlist.trackCount =
                        object.value("tracks").toObject().value("total").toInt();
                    const QJsonArray images = object.value("images").toArray();
                    if (!images.isEmpty())
                        playlist.imageUrl = images.first().toObject().value("url").toString();
                    playlists->push_back(playlist);
                }

                const QString next = root.value("next").toString();
                if (!next.isEmpty()) {
                    requestPlaylists(QUrl(next), false, playlists, generation);
                    return;
                }

                emit playlistsLoaded(*playlists);
            });
}

void SpotifyClient::fetchPlaylistTracks(const QString &playlistId) {
    if (!isAuthenticated()) {
        emit playlistTracksFailed(
            playlistId, tr("Not connected to Spotify. Use Spotify → Connect first."));
        return;
    }

    const bool expired = m_expiresAt > 0 && QDateTime::currentSecsSinceEpoch() >= m_expiresAt;
    if ((expired || m_accessToken.isEmpty()) && !m_refreshToken.isEmpty()) {
        refreshAccessToken([this, playlistId](bool refreshed) {
            if (!refreshed) {
                emit playlistTracksFailed(playlistId, refreshFailureMessage());
                return;
            }
            fetchPlaylistTracks(playlistId);
        });
        return;
    }
    if (m_accessToken.isEmpty()) {
        emit playlistTracksFailed(playlistId,
                                  tr("Spotify session expired. Use Spotify → Connect again."));
        return;
    }

    QUrl url(kApiBase + QStringLiteral("/playlists/") + playlistId + QStringLiteral("/items"));
    QUrlQuery query;
    query.addQueryItem("limit", QStringLiteral("100"));
    url.setQuery(query);

    const quint64 generation = ++m_playlistTracksGeneration;
    if (m_playlistTracksReply) {
        m_playlistTracksReply->abort();
        m_playlistTracksReply->deleteLater();
        m_playlistTracksReply = nullptr;
    }
    requestPlaylistTracks(playlistId, url, false, std::make_shared<QVector<Track>>(),
                          generation);
}

void SpotifyClient::requestPlaylistTracks(const QString &playlistId, const QUrl &url,
                                          bool retried,
                                          std::shared_ptr<QVector<Track>> tracks,
                                          quint64 generation) {
    QNetworkRequest request(url);
    request.setTransferTimeout(12000);
    request.setRawHeader("Authorization", "Bearer " + m_accessToken.toUtf8());

    QNetworkReply *reply = m_net->get(request);
    m_playlistTracksReply = reply;
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, playlistId, retried, tracks, generation]() {
                reply->deleteLater();
                if (m_playlistTracksReply == reply)
                    m_playlistTracksReply = nullptr;
                if (generation != m_playlistTracksGeneration)
                    return;
                const QByteArray data = reply->readAll();
                const int status =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

                if (status == 401 && !retried && !m_refreshToken.isEmpty()) {
                    refreshAccessToken([this, playlistId, generation](bool refreshed) {
                        if (generation != m_playlistTracksGeneration)
                            return;
                        if (!refreshed) {
                            emit playlistTracksFailed(playlistId, refreshFailureMessage());
                            return;
                        }
                        fetchPlaylistTracks(playlistId);
                    });
                    return;
                }

                if (reply->error() != QNetworkReply::NoError) {
                    emit playlistTracksFailed(
                        playlistId, tr("Could not load the Spotify playlist (HTTP %1): %2")
                                        .arg(status)
                                        .arg(QString::fromUtf8(data).left(300)));
                    return;
                }

                const QJsonObject root = QJsonDocument::fromJson(data).object();
                for (const QJsonValue &value : root.value("items").toArray()) {
                    const QJsonObject entry = value.toObject();

                    QJsonObject object = entry.value("item").toObject();
                    if (object.isEmpty())
                        object = entry.value("track").toObject();
                    if (object.isEmpty() || object.value("type").toString() == "episode")
                        continue;

                    const Track track = parseTrackObject(object);
                    if (!track.id.isEmpty())
                        tracks->push_back(track);
                }

                const QString next = root.value("next").toString();
                if (!next.isEmpty()) {
                    requestPlaylistTracks(playlistId, QUrl(next), false, tracks, generation);
                    return;
                }

                emit playlistTracksLoaded(playlistId, *tracks);
            });
}

void SpotifyClient::fetchAlbumTracks(const QString &albumId) {
    const quint64 generation = ++m_albumGeneration;
    ensureToken(
        [this, albumId, generation]() {
            if (generation != m_albumGeneration)
                return;
            getJson(QUrl(kApiBase + QStringLiteral("/albums/") + albumId),
                    [this, albumId, generation](const QJsonObject &root) {
                        if (generation != m_albumGeneration)
                            return;
                        const QString albumName = root.value("name").toString();
                        QString artworkUrl;
                        const QJsonArray images = root.value("images").toArray();
                        if (!images.isEmpty())
                            artworkUrl = images.first().toObject().value("url").toString();
                        const int year = root.value("release_date").toString().left(4).toInt();

                        QUrl tracksUrl(kApiBase + QStringLiteral("/albums/") + albumId
                                       + QStringLiteral("/tracks"));
                        QUrlQuery query;
                        query.addQueryItem("limit", QStringLiteral("50"));
                        tracksUrl.setQuery(query);
                        requestAlbumTracks(albumId, tracksUrl,
                                           std::make_shared<QVector<Track>>(), albumName,
                                           artworkUrl, year, generation);
                    },
                    [this, albumId, generation](const QString &error) {
                        if (generation == m_albumGeneration)
                            emit albumTracksFailed(albumId, error);
                    });
        },
        [this, albumId, generation](const QString &error) {
            if (generation == m_albumGeneration)
                emit albumTracksFailed(albumId, error);
        });
}

void SpotifyClient::requestAlbumTracks(const QString &albumId, const QUrl &url,
                                       std::shared_ptr<QVector<Track>> tracks,
                                       const QString &albumName, const QString &artworkUrl,
                                       int year, quint64 generation) {
    getJson(
        url,
        [this, albumId, tracks, albumName, artworkUrl, year, generation](const QJsonObject &root) {
            if (generation != m_albumGeneration)
                return;
            for (const QJsonValue &value : root.value("items").toArray()) {
                Track track = parseTrackObject(value.toObject());
                if (track.id.isEmpty())
                    continue;

                track.album = albumName;
                track.albumId = albumId;
                if (track.artworkUrl.isEmpty())
                    track.artworkUrl = artworkUrl;
                if (track.year == 0)
                    track.year = year;
                tracks->push_back(track);
            }

            const QString next = root.value("next").toString();
            if (!next.isEmpty() && tracks->size() < 1000) {
                requestAlbumTracks(albumId, QUrl(next), tracks, albumName, artworkUrl, year,
                                   generation);
                return;
            }
            emit albumTracksLoaded(albumId, *tracks);
        },
        [this, albumId, generation](const QString &error) {
            if (generation == m_albumGeneration)
                emit albumTracksFailed(albumId, error);
        });
}

void SpotifyClient::fetchAlbumTracksBySearch(const QString &albumTitle,
                                             const QString &artistHint) {
    const quint64 generation = ++m_albumGeneration;
    auto fail = [this, generation](const QString &error) {
        if (generation == m_albumGeneration)
            emit albumTracksFailed(QString(), error);
    };
    ensureToken(
        [this, albumTitle, artistHint, fail, generation]() {
            if (generation != m_albumGeneration)
                return;
            const QString primaryArtist =
                artistHint.split(QLatin1Char(',')).first().trimmed();
            QStringList queries;
            if (!primaryArtist.isEmpty())
                queries << QStringLiteral("album:\"%1\" artist:\"%2\"")
                               .arg(albumTitle, primaryArtist);
            queries << QStringLiteral("album:\"%1\"").arg(albumTitle);
            queries << (primaryArtist + QLatin1Char(' ') + albumTitle).trimmed();

            const QString wanted = normalizeForMatch(albumTitle);
            const QString wantedArtist = normalizeForMatch(primaryArtist);

            auto runQueryHolder =
                std::make_shared<std::function<void(int)>>(std::function<void(int)>());
            // The lambda is stored inside runQueryHolder, so it may only hold
            // a weak reference to it (a shared one is a cycle that leaks).
            *runQueryHolder = [this, queries, wanted, wantedArtist, fail, generation,
                               weakHolder = std::weak_ptr<std::function<void(int)>>(
                                   runQueryHolder)](int index) {
                const auto runQueryHolder = weakHolder.lock();
                if (!runQueryHolder || generation != m_albumGeneration)
                    return;
                if (index >= queries.size()) {
                    fail(tr("Album not found on Spotify."));
                    return;
                }
                QUrl url(kApiBase + QStringLiteral("/search"));
                QUrlQuery params;
                params.addQueryItem("q", queries.at(index));
                params.addQueryItem("type", "album");

                params.addQueryItem("limit", QStringLiteral("10"));
                url.setQuery(params);
                getJson(
                    url,
                    [this, wanted, wantedArtist, index, runQueryHolder,
                     generation](const QJsonObject &root) {
                        if (generation != m_albumGeneration)
                            return;
                        const QJsonArray items = root.value("albums")
                                                     .toObject()
                                                     .value("items")
                                                     .toArray();
                        QString bestId;
                        int bestScore = -1;
                        for (const QJsonValue &value : items) {
                            const QJsonObject album = value.toObject();
                            const QString id = album.value("id").toString();
                            if (id.isEmpty())
                                continue;
                            const QString name = normalizeForMatch(album.value("name").toString());
                            int score = 0;
                            if (name == wanted)
                                score = 100;
                            else if (name.startsWith(wanted))
                                score = 70;
                            else if (wanted.startsWith(name))
                                score = 60;
                            else if (name.contains(wanted) || wanted.contains(name))
                                score = 40;
                            else
                                continue;
                            if (!wantedArtist.isEmpty()) {
                                QStringList albumArtists;
                                for (const QJsonValue &a : album.value("artists").toArray())
                                    albumArtists << normalizeForMatch(
                                        a.toObject().value("name").toString());
                                if (albumArtists.contains(wantedArtist))
                                    score += 30;
                                else
                                    score -= 60;
                            }


                            const QString albumType = album.value("album_type").toString();
                            if (albumType == QLatin1String("single"))
                                score -= 45;
                            else if (albumType == QLatin1String("compilation"))
                                score -= 10;

                            if (score > bestScore) {
                                bestScore = score;
                                bestId = id;
                            }
                        }
                        qInfo() << "Spotify album search query" << index << "items"
                                << items.size() << "bestScore" << bestScore;
                        if (bestId.isEmpty() || bestScore < 50) {
                            (*runQueryHolder)(index + 1);
                            return;
                        }
                        fetchAlbumTracks(bestId);
                    },
                    [this, runQueryHolder, index, generation](const QString &error) {
                        if (generation != m_albumGeneration)
                            return;
                        qInfo() << "Spotify album search query" << index << "failed:" << error;
                        (*runQueryHolder)(index + 1);
                    });
            };
            (*runQueryHolder)(0);
        },
        fail);
}






} // namespace moodify