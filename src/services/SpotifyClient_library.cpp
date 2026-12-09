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



} // namespace moodify