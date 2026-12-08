#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QVector>

#include <functional>

#include "Track.h"



class QNetworkAccessManager;
class QJsonObject;
class QTcpServer;
namespace moodify {


struct YouTubeChannel {
    QString id;
    QString title;
    QString thumbnailUrl;
};

Q_DECLARE_METATYPE(YouTubeChannel)







class YouTubeClient : public QObject {
    Q_OBJECT
public:
    explicit YouTubeClient(QObject *parent = nullptr);
    ~YouTubeClient() override;

    bool hasCredentials() const { return !m_clientId.isEmpty() && !m_clientSecret.isEmpty(); }
    bool isAuthenticated() const;
    QString clientId() const { return m_clientId; }
    QString clientSecret() const { return m_clientSecret; }

    void setCredentials(const QString &clientId, const QString &clientSecret);
    void disconnectYouTube();
    // Forget the stored Client ID and secret as well (disconnect
    // keeps them for reconnect convenience): the recovery path for
    // a wrong/swapped credential pair. Tokens go with them. A
    // YOUTUBE_CLIENT_ID / YOUTUBE_CLIENT_SECRET env var, when set,
    // still applies at next launch.
    void clearCredentials();

    void beginAuth();

    void fetchProfile();

    void fetchLikedVideos(int maxResults = 30);
    void fetchSubscriptions(int maxResults = 30);

    void fetchChannelUploads(const QString &channelId, int maxResults = 5);

    void fetchChannelsUploads(const QStringList &channelIds, int perChannel = 4);

    void searchMusic(const QString &query, int maxResults = 8);

signals:
    void authStatus(const QString &message);
    void authenticated();
    void authFailed(const QString &error);
    void profileLoaded(const QString &name, const QString &imageUrl);
    void likedVideosLoaded(const QVector<Track> &tracks);
    void subscriptionsLoaded(const QVector<YouTubeChannel> &channels);
    void channelUploadsLoaded(const QVector<Track> &tracks);
    void musicSearchLoaded(const QString &query, const QVector<Track> &tracks);
    void feedFailed(const QString &error);

private:
    void handleAuthCallback();
    void exchangeCode(const QString &code);
    void refreshAccessToken(std::function<void(bool refreshed)> onDone = {});
    QString refreshFailureMessage() const;
    void getJson(const QUrl &url, std::function<void(const QJsonObject &)> onOk,
                 std::function<void(const QString &)> onError, bool retried = false);
    void ensureToken(std::function<void()> onReady, std::function<void(const QString &)> onError);
    void saveTokens(const QByteArray &json);
    void loadTokens();
    void fetchPlaylistVideosDetails(const QStringList &videoIds);
    static Track parseVideo(const QJsonObject &object);
    static int parseIsoDuration(const QString &iso);

    QNetworkAccessManager *m_net = nullptr;
    QTcpServer *m_server = nullptr;
    QString m_verifier;
    QString m_clientId;
    QString m_clientSecret;
    QString m_accessToken;
    bool m_refreshInFlight = false;
    QList<std::function<void(bool)>> m_refreshWaiters;
    QString m_refreshToken;
    qint64 m_expiresAt = 0;
    quint64 m_searchGeneration = 0;
};

} // namespace moodify

