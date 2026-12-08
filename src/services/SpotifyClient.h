#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

#include "Track.h"



class QNetworkAccessManager;
class QNetworkReply;
class QJsonObject;
class QTcpServer;
class QUrl;
namespace moodify {


struct SpotifyPlaylist {
    QString id;
    QString name;
    QString owner;
    int trackCount = 0;
    QString imageUrl;
};


struct SpotifyProfile {
    QString name;
    QString imageUrl;
    QString country;
    bool valid = false;
};

Q_DECLARE_METATYPE(SpotifyProfile)






class SpotifyClient : public QObject {
    Q_OBJECT
public:
    explicit SpotifyClient(QObject *parent = nullptr);
    ~SpotifyClient() override;

    bool hasClientId() const { return !m_clientId.isEmpty(); }
    bool isAuthenticated() const;
    QString clientId() const { return m_clientId; }

    void setClientId(const QString &clientId);
    void disconnectSpotify();
    // Forget the stored Client ID as well (disconnect keeps it for
    // reconnect convenience): the recovery path for a wrong/pasted-
    // by-mistake ID. Tokens go with it. An SPOTIFY_CLIENT_ID env var,
    // when set, still applies at next launch.
    void clearCredentials();

    void beginAuth();
    void searchTracks(const QString &query, int limit = 20);
    void searchPodcasts(const QString &query, int limit = 10);

    // Abandon any in-flight track/podcast search: aborts the tracked
    // reply and invalidates both search generations (including a
    // parse already queued on the thread pool). Emits no signals.
    void cancelSearch();


    void fetchPlaylists();


    void fetchPlaylistTracks(const QString &playlistId);


    void fetchAlbumTracks(const QString &albumId);




    void fetchAlbumTracksBySearch(const QString &albumTitle, const QString &artistHint);


    void fetchProfile();
    void fetchSavedTracks(int limit = 30);
    void fetchTopTracks(int limit = 30);
    void fetchTopArtists(int limit = 10);
    void fetchRecentlyPlayed(int limit = 30);

    void fetchArtistTopTracks(const QString &artistId, int limit = 5);

    void fetchFollowedArtists(int limit = 10);

    // Mirrors the local heart to Spotify Liked Songs (PUT/DELETE
    // /v1/me/tracks). Fire-and-forget: failures only log — the local
    // like already landed and stays the source of truth.
    void setTracksSaved(const QStringList &trackIds, bool saved);

signals:
    void authStatus(const QString &message);
    void authenticated();
    // Emitted by disconnectSpotify() (sign-out from Settings or the
    // profile menu) so the sidebar can drop Spotify-only entries.
    void signedOut();
    void authFailed(const QString &error);
    void searchFinished(const QVector<Track> &tracks);
    void searchFailed(const QString &error);
    void podcastSearchFinished(const QVector<Track> &tracks);
    void podcastSearchFailed(const QString &error);
    void playlistsLoaded(const QVector<SpotifyPlaylist> &playlists);
    void playlistsFailed(const QString &error);
    void playlistTracksLoaded(const QString &playlistId, const QVector<Track> &tracks);
    void playlistTracksFailed(const QString &playlistId, const QString &error);
    void albumTracksLoaded(const QString &albumId, const QVector<Track> &tracks);
    void albumTracksFailed(const QString &albumId, const QString &error);

    void profileLoaded(const SpotifyProfile &profile);
    void savedTracksLoaded(const QVector<Track> &tracks);
    void topTracksLoaded(const QVector<Track> &tracks);
    void topArtistsLoaded(const QStringList &artistIds, const QStringList &names);
    void recentlyPlayedLoaded(const QVector<Track> &tracks);
    void followedArtistsLoaded(const QStringList &artistIds, const QStringList &names);
    void artistTracksLoaded(const QString &artistId, const QVector<Track> &tracks);
    void feedFailed(const QString &error);

private:
    void handleAuthCallback();
    void exchangeCode(const QString &code);
    void refreshAccessToken(std::function<void()> onDone = {});
    void searchRequest(const QString &query, int limit, bool retried, quint64 generation);
    void requestPlaylists(const QUrl &url, bool retried,
                          std::shared_ptr<QVector<SpotifyPlaylist>> playlists,
                          quint64 generation);
    void requestPlaylistTracks(const QString &playlistId, const QUrl &url, bool retried,
                               std::shared_ptr<QVector<Track>> tracks, quint64 generation);
    void requestAlbumTracks(const QString &albumId, const QUrl &url,
                            std::shared_ptr<QVector<Track>> tracks, const QString &albumName,
                            const QString &artworkUrl, int year, quint64 generation);
    void getJson(const QUrl &url, std::function<void(const QJsonObject &)> onOk,
                 std::function<void(const QString &)> onError, bool retried = false);
    void ensureToken(std::function<void()> onReady, std::function<void(const QString &)> onError);
    void saveTokens(const QByteArray &json);
    void loadTokens();

    QNetworkAccessManager *m_net = nullptr;
    QTcpServer *m_server = nullptr;
    QString m_verifier;
    QString m_clientId;
    QString m_accessToken;
    bool m_refreshInFlight = false;
    QList<std::function<void()>> m_refreshWaiters;
    QString m_refreshToken;
    QString m_market;
    qint64 m_expiresAt = 0;
    // Supersede guards: a newer search/fetch increments its generation
    // and aborts the previous reply; stale completions are dropped.
    quint64 m_searchGeneration = 0;
    quint64 m_podcastGeneration = 0;
    quint64 m_playlistsGeneration = 0;
    quint64 m_playlistTracksGeneration = 0;
    quint64 m_albumGeneration = 0;
    QNetworkReply *m_searchReply = nullptr;
    QNetworkReply *m_playlistsReply = nullptr;
    QNetworkReply *m_playlistTracksReply = nullptr;
};

} // namespace moodify

