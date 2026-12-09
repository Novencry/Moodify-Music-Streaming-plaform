#include "SpotifyClient.h"
#include "SpotifyClient_p.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThreadPool>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace moodify {

using namespace detail;
void SpotifyClient::setTracksSaved(const QStringList &trackIds, bool saved)
{
    if (trackIds.isEmpty())
        return;
    ensureToken(
        [this, trackIds, saved]() {
            QUrl url(kApiBase + QStringLiteral("/me/tracks"));
            QUrlQuery query;
            query.addQueryItem(QStringLiteral("ids"),
                               trackIds.join(QLatin1Char(',')));
            url.setQuery(query);
            QNetworkRequest request(url);
            request.setTransferTimeout(12000);
            request.setRawHeader("Authorization",
                                 "Bearer " + m_accessToken.toUtf8());
            QNetworkReply *reply = saved
                                       ? m_net->put(request, QByteArray())
                                       : m_net->deleteResource(request);
            connect(reply, &QNetworkReply::finished, this, [this, reply, saved] {
                reply->deleteLater();
                if (reply->error() != QNetworkReply::NoError)
                    qWarning() << "Spotify saved-tracks sync failed (saved="
                               << saved << "):" << reply->errorString();
            });
        },
        [](const QString &error) {
            qWarning() << "Spotify saved-tracks sync skipped:" << error;
        });
}

void SpotifyClient::fetchProfile() {
    ensureToken(
        [this]() {
            getJson(QUrl(kApiBase + QStringLiteral("/me")),
                    [this](const QJsonObject &object) {
                        SpotifyProfile profile;
                        profile.name = object.value("display_name").toString();
                        if (profile.name.isEmpty())
                            profile.name = object.value("id").toString();
                        profile.country = object.value("country").toString();
                        if (!profile.country.isEmpty())
                            m_market = profile.country;
                        const QJsonArray images = object.value("images").toArray();
                        if (!images.isEmpty())
                            profile.imageUrl =
                                images.first().toObject().value("url").toString();
                        profile.valid = true;
                        emit profileLoaded(profile);
                    },
                    [this](const QString &error) { emit feedFailed(error); });
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void SpotifyClient::fetchSavedTracks(int limit) {
    ensureToken(
        [this, limit]() {
            QUrl url(kApiBase + QStringLiteral("/me/tracks"));
            QUrlQuery query;
            query.addQueryItem("limit", QString::number(qBound(1, limit, 50)));
            url.setQuery(query);

            getJson(
                url,
                [this](const QJsonObject &root) {
                    QVector<Track> tracks;
                    for (const QJsonValue &value : root.value("items").toArray()) {
                        const Track track =
                            parseTrackObject(value.toObject().value("track").toObject());
                        if (!track.id.isEmpty())
                            tracks.push_back(track);
                    }
                    emit savedTracksLoaded(tracks);
                },
                [this](const QString &error) { emit feedFailed(error); });
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void SpotifyClient::fetchTopTracks(int limit) {
    ensureToken(
        [this, limit]() {
            QUrl url(kApiBase + QStringLiteral("/me/top/tracks"));
            QUrlQuery query;
            query.addQueryItem("limit", QString::number(qBound(1, limit, 50)));
            query.addQueryItem("time_range", "medium_term");
            url.setQuery(query);

            getJson(
                url,
                [this](const QJsonObject &root) {
                    QVector<Track> tracks;
                    for (const QJsonValue &value : root.value("items").toArray()) {
                        const Track track = parseTrackObject(value.toObject());
                        if (!track.id.isEmpty())
                            tracks.push_back(track);
                    }
                    emit topTracksLoaded(tracks);
                },
                [this](const QString &error) { emit feedFailed(error); });
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void SpotifyClient::fetchTopArtists(int limit) {
    ensureToken(
        [this, limit]() {
            QUrl url(kApiBase + QStringLiteral("/me/top/artists"));
            QUrlQuery query;
            query.addQueryItem("limit", QString::number(qBound(1, limit, 50)));
            query.addQueryItem("time_range", "medium_term");
            url.setQuery(query);

            getJson(
                url,
                [this](const QJsonObject &root) {
                    QStringList ids;
                    QStringList names;
                    for (const QJsonValue &value : root.value("items").toArray()) {
                        const QJsonObject artist = value.toObject();
                        const QString id = artist.value("id").toString();
                        if (id.isEmpty())
                            continue;
                        ids << id;
                        names << artist.value("name").toString();
                    }
                    emit topArtistsLoaded(ids, names);
                },
                [this](const QString &error) { emit feedFailed(error); });
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void SpotifyClient::fetchRecentlyPlayed(int limit) {
    ensureToken(
        [this, limit]() {
            QUrl url(kApiBase + QStringLiteral("/me/player/recently-played"));
            QUrlQuery query;
            query.addQueryItem("limit", QString::number(qBound(1, limit, 50)));
            url.setQuery(query);

            getJson(
                url,
                [this](const QJsonObject &root) {
                    QVector<Track> tracks;
                    for (const QJsonValue &value : root.value("items").toArray()) {
                        const QJsonObject entry = value.toObject();
                        const Track track =
                            parseTrackObject(entry.value("track").toObject());
                        if (!track.id.isEmpty())
                            tracks.push_back(track);
                    }
                    emit recentlyPlayedLoaded(tracks);
                },
                [this](const QString &error) { emit feedFailed(error); });
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void SpotifyClient::fetchFollowedArtists(int limit) {
    ensureToken(
        [this, limit]() {
            QUrl url(kApiBase + QStringLiteral("/me/following"));
            QUrlQuery query;
            query.addQueryItem("type", "artist");
            query.addQueryItem("limit", QString::number(qBound(1, limit, 50)));
            url.setQuery(query);

            getJson(
                url,
                [this](const QJsonObject &root) {
                    QStringList ids;
                    QStringList names;
                    const QJsonObject artists =
                        root.value("artists").toObject();
                    for (const QJsonValue &value : artists.value("items").toArray()) {
                        const QJsonObject artist = value.toObject();
                        const QString id = artist.value("id").toString();
                        if (id.isEmpty())
                            continue;
                        ids << id;
                        names << artist.value("name").toString();
                    }
                    emit followedArtistsLoaded(ids, names);
                },
                [this](const QString &error) { emit feedFailed(error); });
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void SpotifyClient::fetchArtistTopTracks(const QString &artistId, int limit) {
    if (artistId.isEmpty())
        return;

    ensureToken(
        [this, artistId, limit]() {
            QUrl url(kApiBase + QStringLiteral("/artists/") + artistId
                     + QStringLiteral("/top-tracks"));
            QUrlQuery query;
            query.addQueryItem("market", m_market.isEmpty() ? QStringLiteral("US") : m_market);
            url.setQuery(query);

            getJson(
                url,
                [this, artistId, limit](const QJsonObject &root) {
                    QVector<Track> tracks;
                    const QJsonArray items = root.value("tracks").toArray();
                    for (const QJsonValue &value : items) {
                        if (tracks.size() >= limit)
                            break;
                        const QJsonObject object = value.toObject();
                        Track track = parseTrackObject(object);
                        if (track.id.isEmpty())
                            continue;
                        if (track.album.isEmpty())
                            track.album = object.value("album").toObject().value("name").toString();
                        tracks.push_back(track);
                    }
                    emit artistTracksLoaded(artistId, tracks);
                },
                [](const QString &) {});
        },
        [](const QString &) {});
}



void SpotifyClient::importPlaylist(const QString &playlistId) {
    const quint64 generation = ++m_importGeneration;
    if (m_importReply) {
        QNetworkReply *previous = m_importReply;
        m_importReply = nullptr;
        previous->abort();
    }
    // The id is interpolated into request URLs; Spotify ids are base62.
    const bool validId = !playlistId.isEmpty() && playlistId.size() <= 64
        && std::all_of(playlistId.cbegin(), playlistId.cend(),
                       [](QChar ch) { return ch.isLetterOrNumber() && ch.unicode() < 128; });
    if (!validId) {
        emit playlistImportFailed(tr("That is not a valid Spotify playlist link."));
        return;
    }
    if (isAuthenticated())
        importViaApi(playlistId, generation);
    else
        importViaEmbed(playlistId, generation);
}

void SpotifyClient::importViaApi(const QString &playlistId, quint64 generation) {
    ensureToken(
        [this, playlistId, generation]() {
            if (generation != m_importGeneration)
                return;
            QUrl url(kApiBase + QStringLiteral("/playlists/") + playlistId);
            QUrlQuery query;
            query.addQueryItem("fields", QStringLiteral("name,images"));
            url.setQuery(query);
            getJson(
                url,
                [this, playlistId, generation](const QJsonObject &root) {
                    if (generation != m_importGeneration)
                        return;
                    QUrl items(kApiBase + QStringLiteral("/playlists/") + playlistId
                               + QStringLiteral("/items"));
                    QUrlQuery itemQuery;
                    itemQuery.addQueryItem("limit", QStringLiteral("100"));
                    items.setQuery(itemQuery);
                    const QJsonArray images = root.value("images").toArray();
                    const QString coverUrl =
                        images.isEmpty() ? QString()
                                         : images.first().toObject().value("url").toString();
                    importApiPage(playlistId, generation, root.value("name").toString(), coverUrl,
                                  items, {});
                },
                [this, playlistId, generation](const QString &) {
                    if (generation == m_importGeneration)
                        importViaEmbed(playlistId, generation);
                });
        },
        [this, playlistId, generation](const QString &) {
            if (generation == m_importGeneration)
                importViaEmbed(playlistId, generation);
        });
}

void SpotifyClient::importApiPage(const QString &playlistId, quint64 generation,
                                  const QString &title, const QString &coverUrl, const QUrl &url,
                                  QVector<Track> tracks) {
    getJson(
        url,
        [this, playlistId, generation, title, coverUrl, tracks](const QJsonObject &root) mutable {
            if (generation != m_importGeneration)
                return;
            for (const QJsonValue &value : root.value("items").toArray()) {
                const QJsonObject entry = value.toObject();
                QJsonObject object = entry.value("item").toObject();
                if (object.isEmpty())
                    object = entry.value("track").toObject();
                if (object.isEmpty() || object.value("type").toString() == "episode")
                    continue;
                const Track track = parseTrackObject(object);
                if (!track.id.isEmpty())
                    tracks.push_back(track);
            }

            const QString next = root.value("next").toString();
            if (!next.isEmpty()) {
                importApiPage(playlistId, generation, title, coverUrl, QUrl(next), tracks);
                return;
            }
            if (tracks.isEmpty()) {
                importViaEmbed(playlistId, generation);
                return;
            }
            emit playlistImported(title, coverUrl, tracks, false);
        },
        [this, playlistId, generation](const QString &) {
            if (generation == m_importGeneration)
                importViaEmbed(playlistId, generation);
        });
}

void SpotifyClient::importViaEmbed(const QString &playlistId, quint64 generation) {
    QNetworkRequest request(QUrl(QStringLiteral("https://open.spotify.com/embed/playlist/")
                                  + playlistId));
    request.setTransferTimeout(12000);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
                                     "AppleWebKit/537.36 (KHTML, like Gecko) "
                                     "Chrome/124.0.0.0 Safari/537.36"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply *reply = m_net->get(request);
    m_importReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation]() {
        reply->deleteLater();
        if (m_importReply == reply)
            m_importReply = nullptr;
        if (generation != m_importGeneration)
            return;

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 404 || status == 400) {
            emit playlistImportFailed(
                tr("Spotify could not find that playlist. It may be private or deleted."));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            emit playlistImportFailed(
                tr("Could not reach Spotify (%1).").arg(reply->errorString()));
            return;
        }

        QString title;
        QString coverUrl;
        QVector<Track> tracks;
        if (!parseEmbedPlaylist(reply->readAll(), title, coverUrl, tracks)) {
            emit playlistImportFailed(
                tr("Spotify returned an unexpected page for that playlist."));
            return;
        }
        if (tracks.isEmpty()) {
            emit playlistImportFailed(tr("That playlist has no songs to import."));
            return;
        }
        emit playlistImported(title, coverUrl, tracks, tracks.size() >= kEmbedTrackCap);
    });
}

struct SpotifyClient::ArtworkJob {
    QStringList queue;
    QHash<QString, QString> found;
    int active = 0;
    std::function<void(const QHash<QString, QString> &)> onDone;
};

void SpotifyClient::resolveTrackArtwork(
    const QStringList &trackIds,
    std::function<void(const QHash<QString, QString> &)> onDone) {
    if (trackIds.isEmpty())
        return;
    auto job = std::make_shared<ArtworkJob>();
    job->queue = trackIds;
    job->onDone = std::move(onDone);
    pumpArtworkJob(job);
}

void SpotifyClient::pumpArtworkJob(const std::shared_ptr<ArtworkJob> &job) {
    while (job->active < kArtworkConcurrency && !job->queue.isEmpty()) {
        const QString trackId = job->queue.takeFirst();
        QUrl url(QStringLiteral("https://open.spotify.com/oembed"));
        QUrlQuery query;
        query.addQueryItem("url", QStringLiteral("https://open.spotify.com/track/") + trackId);
        url.setQuery(query);

        ++job->active;
        QNetworkRequest request(url);
        request.setTransferTimeout(12000);
        QNetworkReply *reply = m_net->get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply, job, trackId]() {
            reply->deleteLater();
            --job->active;
            if (reply->error() == QNetworkReply::NoError) {
                const QString thumbnail = QJsonDocument::fromJson(reply->readAll())
                                              .object()
                                              .value("thumbnail_url")
                                              .toString();
                if (!thumbnail.isEmpty())
                    job->found.insert(trackId, thumbnail);
            }
            if (!job->queue.isEmpty()) {
                pumpArtworkJob(job);
            } else if (job->active == 0 && job->onDone) {
                job->onDone(job->found);
            }
        });
    }
}

} // namespace moodify