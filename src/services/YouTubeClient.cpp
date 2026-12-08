#include "YouTubeClient.h"

#include "SecureTokenStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>

#include <memory>



namespace moodify {
namespace {

const QString kRedirectUri = QStringLiteral("http://127.0.0.1:8889/callback");
const QString kAuthorizeUrl = QStringLiteral("https://accounts.google.com/o/oauth2/v2/auth");
const QString kTokenUrl = QStringLiteral("https://oauth2.googleapis.com/token");
const QString kApiBase = QStringLiteral("https://www.googleapis.com/youtube/v3");
const QString kScope = QStringLiteral("https://www.googleapis.com/auth/youtube.readonly");

QString randomString(int length) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    QString result;
    result.reserve(length);
    for (int i = 0; i < length; ++i) {
        const int index = QRandomGenerator::system()->bounded(int(sizeof(alphabet) - 1));
        result.append(QLatin1Char(alphabet[index]));
    }
    return result;
}

QString base64Url(const QByteArray &data) {
    return QString::fromLatin1(
        data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QString bestThumbnail(const QJsonObject &snippet) {
    const QJsonObject thumbs = snippet.value("thumbnails").toObject();
    for (const char *key : {"maxres", "high", "medium", "default"}) {
        const QString url = thumbs.value(QLatin1String(key)).toObject().value("url").toString();
        if (!url.isEmpty())
            return url;
    }
    return QString();
}

}

YouTubeClient::YouTubeClient(QObject *parent)
    : QObject(parent), m_net(new QNetworkAccessManager(this)) {
    qRegisterMetaType<YouTubeChannel>("YouTubeChannel");
    loadTokens();
}

YouTubeClient::~YouTubeClient() {
    if (m_server)
        m_server->close();
}

bool YouTubeClient::isAuthenticated() const {
    return !m_accessToken.isEmpty() || !m_refreshToken.isEmpty();
}

void YouTubeClient::loadTokens() {
    QSettings settings;
    m_clientId = settings.value("youtube/clientId").toString();
    if (m_clientId.isEmpty())
        m_clientId = qEnvironmentVariable("YOUTUBE_CLIENT_ID");
    // Secrets are DPAPI-protected at rest (readSecret also migrates any
    // legacy plaintext values written by older builds).
    m_clientSecret = SecureTokenStore::readSecret("youtube/clientSecret");
    if (m_clientSecret.isEmpty())
        m_clientSecret = qEnvironmentVariable("YOUTUBE_CLIENT_SECRET");
    m_accessToken = SecureTokenStore::readSecret("youtube/accessToken");
    m_refreshToken = SecureTokenStore::readSecret("youtube/refreshToken");
    m_expiresAt = settings.value("youtube/expiresAt").toLongLong();
}

void YouTubeClient::setCredentials(const QString &clientId, const QString &clientSecret) {
    m_clientId = clientId.trimmed();
    m_clientSecret = clientSecret.trimmed();

    QSettings settings;
    settings.setValue("youtube/clientId", m_clientId);
    SecureTokenStore::writeSecret("youtube/clientSecret", m_clientSecret);


    m_accessToken.clear();
    m_refreshToken.clear();
    m_expiresAt = 0;
    SecureTokenStore::removeSecret("youtube/accessToken");
    SecureTokenStore::removeSecret("youtube/refreshToken");
    settings.remove("youtube/expiresAt");
}

void YouTubeClient::disconnectYouTube() {
    m_accessToken.clear();
    m_refreshToken.clear();
    m_expiresAt = 0;

    QSettings settings;
    SecureTokenStore::removeSecret("youtube/accessToken");
    SecureTokenStore::removeSecret("youtube/refreshToken");
    settings.remove("youtube/expiresAt");

    emit authStatus(tr("Disconnected from YouTube."));
}

void YouTubeClient::clearCredentials() {
    m_clientId.clear();
    m_clientSecret.clear();
    m_accessToken.clear();
    m_refreshToken.clear();
    m_expiresAt = 0;

    QSettings settings;
    settings.remove(QStringLiteral("youtube/clientId"));
    settings.remove(QStringLiteral("youtube/expiresAt"));
    SecureTokenStore::removeSecret(QStringLiteral("youtube/clientSecret"));
    SecureTokenStore::removeSecret(QStringLiteral("youtube/accessToken"));
    SecureTokenStore::removeSecret(QStringLiteral("youtube/refreshToken"));

    emit authStatus(tr("YouTube credentials cleared — paste your Client ID and secret again to reconnect."));
}

void YouTubeClient::beginAuth() {
    if (!hasCredentials()) {
        emit authFailed(tr("Set a Google Client ID and secret first."));
        return;
    }

    // Format-check before opening the browser: Google's authorize
    // page only says "401 invalid_client / OAuth client not found"
    // for a wrong Client ID, and a swapped ID/secret pair (a common
    // paste mistake — the secret starts "GOCSPX-", the ID ends
    // ".apps.googleusercontent.com") can never succeed. Clear the
    // stored pair so the next Connect re-prompts, instead of looping
    // on Google's error page (Connect only prompts when empty).
    {
        const QString id = m_clientId.trimmed();
        const QString secret = m_clientSecret.trimmed();
        const bool idOk = id.endsWith(QStringLiteral(".apps.googleusercontent.com"));
        const bool swapped = secret.endsWith(QStringLiteral(".apps.googleusercontent.com"))
                             || id.startsWith(QStringLiteral("GOCSPX-"));
        if (!idOk || swapped) {
            m_clientId.clear();
            m_clientSecret.clear();
            QSettings().remove(QStringLiteral("youtube/clientId"));
            SecureTokenStore::removeSecret(QStringLiteral("youtube/clientSecret"));
            emit authFailed(
                swapped
                    ? tr("YouTube credentials cleared — Client ID and Secret look "
                         "swapped (ID ends .apps.googleusercontent.com, Secret "
                         "starts GOCSPX-).")
                    : tr("Invalid YouTube Client ID — cleared (must end "
                         ".apps.googleusercontent.com; create a Desktop OAuth "
                         "client in Google Cloud Console)."));
            return;
        }
    }

    m_verifier = randomString(64);
    const QString challenge = base64Url(
        QCryptographicHash::hash(m_verifier.toUtf8(), QCryptographicHash::Sha256));

    if (!m_server) {
        m_server = new QTcpServer(this);
        connect(m_server, &QTcpServer::newConnection, this, &YouTubeClient::handleAuthCallback);
    }
    if (!m_server->isListening()) {
        if (!m_server->listen(QHostAddress::LocalHost, 8889)) {
            emit authFailed(tr("Cannot listen on 127.0.0.1:8889 (%1). "
                               "Close the other program using this port and try again.")
                                .arg(m_server->errorString()));
            return;
        }
    }

    QUrlQuery query;
    query.addQueryItem("client_id", m_clientId);
    query.addQueryItem("response_type", "code");
    query.addQueryItem("redirect_uri", kRedirectUri);
    query.addQueryItem("scope", kScope);
    query.addQueryItem("access_type", "offline");
    query.addQueryItem("prompt", "consent");
    query.addQueryItem("code_challenge_method", "S256");
    query.addQueryItem("code_challenge", challenge);

    QUrl url(kAuthorizeUrl);
    url.setQuery(query);

    emit authStatus(tr("Opening your browser so you can authorize YouTube…"));
    QDesktopServices::openUrl(url);
}

void YouTubeClient::handleAuthCallback() {
    if (!m_server)
        return;

    while (m_server->hasPendingConnections()) {
        QTcpSocket *socket = m_server->nextPendingConnection();
        auto processed = std::make_shared<bool>(false);

        auto handle = [this, socket, processed]() {
            if (*processed)
                return;
            *processed = true;

            const QByteArray request = socket->readAll();
            const QByteArray requestLine = request.left(request.indexOf('\n')).trimmed();
            const QList<QByteArray> parts = requestLine.split(' ');
            QString message = QStringLiteral("Unexpected request.");
            bool handled = false;

            if (parts.size() >= 2) {
                const QUrl url(QStringLiteral("http://127.0.0.1")
                               + QString::fromUtf8(parts.at(1)));
                if (url.path() == QStringLiteral("/callback")) {
                    const QUrlQuery query(url);
                    const QString code = query.queryItemValue("code");
                    const QString error = query.queryItemValue("error");
                    if (!code.isEmpty()) {
                        message = QStringLiteral(
                            "YouTube connected. You can close this tab and return to Music Player.");
                        exchangeCode(code);
                    } else {
                        message = QStringLiteral("YouTube authorization failed");
                        if (!error.isEmpty())
                            message += QStringLiteral(": ") + error;
                        message += QLatin1Char('.');
                        emit authFailed(message);
                    }
                    handled = true;
                }
            }

            const QString htmlText =
                QStringLiteral("<html><head><title>Music Player</title></head>"
                               "<body style=\"font-family:Segoe UI,sans-serif;background:#14161a;"
                               "color:#e8e8ea;padding:40px\"><h2>Music Player</h2><p>")
                + message + QStringLiteral("</p></body></html>");
            const QByteArray html = htmlText.toUtf8();

            QByteArray response = "HTTP/1.1 200 OK\r\n";
            response += "Content-Type: text/html; charset=utf-8\r\n";
            response += "Content-Length: " + QByteArray::number(html.size()) + "\r\n";
            response += "Connection: close\r\n\r\n";
            response += html;

            socket->write(response);
            socket->disconnectFromHost();

            if (handled)
                m_server->close();
        };

        connect(socket, &QTcpSocket::readyRead, this, handle);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        if (socket->bytesAvailable() > 0)
            handle();
    }
}

void YouTubeClient::exchangeCode(const QString &code) {
    emit authStatus(tr("Exchanging the Google authorization code…"));

    QUrlQuery body;
    body.addQueryItem("grant_type", "authorization_code");
    body.addQueryItem("code", code);
    body.addQueryItem("redirect_uri", kRedirectUri);
    body.addQueryItem("client_id", m_clientId);
    body.addQueryItem("client_secret", m_clientSecret);
    body.addQueryItem("code_verifier", m_verifier);

    QNetworkRequest request{QUrl(kTokenUrl)};
    request.setTransferTimeout(12000);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded"));

    QNetworkReply *reply = m_net->post(request, body.toString(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            emit authFailed(tr("Google token exchange failed: %1").arg(QString::fromUtf8(data)));
            return;
        }
        saveTokens(data);
        emit authStatus(tr("Connected to YouTube."));
        emit authenticated();
    });
}

void YouTubeClient::refreshAccessToken(std::function<void(bool refreshed)> onDone) {
    if (m_refreshToken.isEmpty() || !hasCredentials()) {
        if (onDone)
            onDone(false);
        return;
    }
    // Single-flight (see SpotifyClient): queue behind the in-flight
    // refresh instead of POSTing /api/token per concurrent caller.
    if (m_refreshInFlight) {
        if (onDone)
            m_refreshWaiters.append(std::move(onDone));
        return;
    }
    m_refreshInFlight = true;

    QUrlQuery body;
    body.addQueryItem("grant_type", "refresh_token");
    body.addQueryItem("refresh_token", m_refreshToken);
    body.addQueryItem("client_id", m_clientId);
    body.addQueryItem("client_secret", m_clientSecret);

    QNetworkRequest request{QUrl(kTokenUrl)};
    request.setTransferTimeout(12000);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded"));

    QNetworkReply *reply = m_net->post(request, body.toString(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply, onDone]() {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QList<std::function<void(bool)>> callbacks = m_refreshWaiters;
        m_refreshWaiters.clear();
        m_refreshInFlight = false;
        const bool refreshed = reply->error() == QNetworkReply::NoError;
        if (refreshed) {
            saveTokens(data);
        } else if (status == 400 || status == 401) {
            // Only a refusal from Google (revoked or invalid grant) ends the
            // login. A timeout or offline error keeps the tokens for later.
            m_accessToken.clear();
            m_refreshToken.clear();
            m_expiresAt = 0;
            QSettings settings;
            SecureTokenStore::removeSecret("youtube/accessToken");
            SecureTokenStore::removeSecret("youtube/refreshToken");
            settings.remove("youtube/expiresAt");
        }
        if (onDone)
            onDone(refreshed);
        for (auto &callback : callbacks)
            callback(refreshed);
    });
}

QString YouTubeClient::refreshFailureMessage() const {
    if (m_refreshToken.isEmpty() || !hasCredentials())
        return tr("YouTube session expired. Connect again.");
    return tr("Could not reach YouTube to refresh the session. Check your connection and try again.");
}

void YouTubeClient::saveTokens(const QByteArray &json) {
    const QJsonObject object = QJsonDocument::fromJson(json).object();

    const QString access = object.value("access_token").toString();
    if (!access.isEmpty())
        m_accessToken = access;

    const QString refresh = object.value("refresh_token").toString();
    if (!refresh.isEmpty())
        m_refreshToken = refresh;

    const int expiresIn = object.value("expires_in").toInt(3600);
    m_expiresAt = QDateTime::currentSecsSinceEpoch() + expiresIn - 60;

    SecureTokenStore::writeSecret("youtube/accessToken", m_accessToken);
    SecureTokenStore::writeSecret("youtube/refreshToken", m_refreshToken);
    QSettings().setValue("youtube/expiresAt", m_expiresAt);
}

void YouTubeClient::ensureToken(std::function<void()> onReady,
                                std::function<void(const QString &)> onError) {
    if (!isAuthenticated()) {
        if (onError)
            onError(tr("Not connected to YouTube."));
        return;
    }

    const bool expired = m_expiresAt > 0 && QDateTime::currentSecsSinceEpoch() >= m_expiresAt;
    if ((expired || m_accessToken.isEmpty()) && !m_refreshToken.isEmpty()) {
        refreshAccessToken([this, onReady, onError](bool refreshed) {
            if (!refreshed) {
                if (onError)
                    onError(refreshFailureMessage());
                return;
            }
            if (onReady)
                onReady();
        });
        return;
    }
    if (m_accessToken.isEmpty()) {
        if (onError)
            onError(tr("YouTube session expired. Connect again."));
        return;
    }
    if (onReady)
        onReady();
}

void YouTubeClient::getJson(const QUrl &url, std::function<void(const QJsonObject &)> onOk,
                            std::function<void(const QString &)> onError, bool retried) {
    if (m_accessToken.isEmpty()) {
        if (onError)
            onError(tr("YouTube session expired. Connect again."));
        return;
    }

    QNetworkRequest request(url);
    request.setTransferTimeout(12000);
    request.setRawHeader("Authorization", "Bearer " + m_accessToken.toUtf8());

    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, url, onOk, onError, retried]() {
                reply->deleteLater();
                const QByteArray data = reply->readAll();
                const int status =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

                if (status == 401 && !retried && !m_refreshToken.isEmpty()) {
                    refreshAccessToken([this, url, onOk, onError](bool refreshed) {
                        if (!refreshed) {
                            if (onError)
                                onError(refreshFailureMessage());
                            return;
                        }
                        getJson(url, onOk, onError, true);
                    });
                    return;
                }

                if (reply->error() != QNetworkReply::NoError) {
                    if (onError)
                        onError(tr("YouTube request failed (HTTP %1): %2")
                                    .arg(status)
                                    .arg(QString::fromUtf8(data).left(220)));
                    return;
                }

                if (onOk)
                    onOk(QJsonDocument::fromJson(data).object());
            });
}

int YouTubeClient::parseIsoDuration(const QString &iso) {

    static const QRegularExpression re(QStringLiteral(
        "^P(?:(\\d+)D)?T(?:(\\d+)H)?(?:(\\d+)M)?(?:(\\d+)S)?$"));
    const QRegularExpressionMatch match = re.match(iso);
    if (!match.hasMatch())
        return 0;
    int seconds = match.captured(1).toInt() * 86400;
    seconds += match.captured(2).toInt() * 3600;
    seconds += match.captured(3).toInt() * 60;
    seconds += match.captured(4).toInt();
    return seconds;
}

Track YouTubeClient::parseVideo(const QJsonObject &object) {
    Track track;
    track.source = TrackSource::YouTube;
    track.id = object.value("id").toString();
    if (track.id.isEmpty())
        track.id = object.value("contentDetails").toObject().value("videoId").toString();

    const QJsonObject snippet = object.value("snippet").toObject();
    track.title = snippet.value("title").toString();
    track.artist = snippet.value("channelTitle").toString();
    if (track.artist.endsWith(QStringLiteral(" - Topic")))
        track.artist.chop(8);
    track.artworkUrl = bestThumbnail(snippet);

    const QString duration =
        object.value("contentDetails").toObject().value("duration").toString();
    if (!duration.isEmpty())
        track.durationSec = parseIsoDuration(duration);

    return track;
}

void YouTubeClient::fetchProfile() {
    ensureToken(
        [this]() {
            QUrl url(kApiBase + QStringLiteral("/channels"));
            QUrlQuery query;
            query.addQueryItem("part", "snippet");
            query.addQueryItem("mine", "true");
            url.setQuery(query);

            getJson(
                url,
                [this](const QJsonObject &root) {
                    const QJsonArray items = root.value("items").toArray();
                    if (items.isEmpty()) {
                        emit profileLoaded(QStringLiteral("YouTube"), QString());
                        return;
                    }
                    const QJsonObject snippet = items.first().toObject().value("snippet").toObject();
                    emit profileLoaded(snippet.value("title").toString(),
                                       bestThumbnail(snippet));
                },
                [this](const QString &error) { emit feedFailed(error); });
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void YouTubeClient::fetchLikedVideos(int maxResults) {
    ensureToken(
        [this, maxResults]() {
            QUrl url(kApiBase + QStringLiteral("/videos"));
            QUrlQuery query;
            query.addQueryItem("part", "snippet,contentDetails");
            query.addQueryItem("myRating", "like");
            query.addQueryItem("maxResults", QString::number(qBound(1, maxResults, 50)));
            url.setQuery(query);

            getJson(
                url,
                [this](const QJsonObject &root) {
                    QVector<Track> tracks;
                    for (const QJsonValue &value : root.value("items").toArray()) {
                        const Track track = parseVideo(value.toObject());
                        if (!track.id.isEmpty())
                            tracks.push_back(track);
                    }
                    emit likedVideosLoaded(tracks);
                },
                [this](const QString &error) { emit feedFailed(error); });
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void YouTubeClient::fetchSubscriptions(int maxResults) {
    ensureToken(
        [this, maxResults]() {
            QUrl url(kApiBase + QStringLiteral("/subscriptions"));
            QUrlQuery query;
            query.addQueryItem("part", "snippet");
            query.addQueryItem("mine", "true");
            query.addQueryItem("maxResults", QString::number(qBound(1, maxResults, 50)));
            url.setQuery(query);

            getJson(
                url,
                [this](const QJsonObject &root) {
                    QVector<YouTubeChannel> channels;
                    for (const QJsonValue &value : root.value("items").toArray()) {
                        const QJsonObject object = value.toObject();
                        const QJsonObject snippet = object.value("snippet").toObject();
                        YouTubeChannel channel;
                        channel.id = snippet.value("resourceId")
                                         .toObject()
                                         .value("channelId")
                                         .toString();
                        channel.title = snippet.value("title").toString();
                        channel.thumbnailUrl = bestThumbnail(snippet);
                        if (!channel.id.isEmpty())
                            channels.push_back(channel);
                    }
                    emit subscriptionsLoaded(channels);
                },
                [this](const QString &error) { emit feedFailed(error); });
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void YouTubeClient::fetchChannelUploads(const QString &channelId, int maxResults) {
    if (channelId.isEmpty())
        return;
    fetchChannelsUploads({channelId}, maxResults);
}

void YouTubeClient::fetchChannelsUploads(const QStringList &channelIds, int perChannel) {
    if (channelIds.isEmpty()) {
        emit channelUploadsLoaded({});
        return;
    }

    const QStringList batch = channelIds.mid(0, 12);
    ensureToken(
        [this, batch, perChannel]() {
            QUrl url(kApiBase + QStringLiteral("/channels"));
            QUrlQuery query;
            query.addQueryItem("part", "contentDetails");
            query.addQueryItem("id", batch.join(QLatin1Char(',')));
            url.setQuery(query);

            getJson(
                url,
                [this, perChannel](const QJsonObject &root) {
                    QStringList uploadPlaylists;
                    for (const QJsonValue &val : root.value("items").toArray()) {
                        const QString uploadsId = val.toObject()
                                                      .value("contentDetails")
                                                      .toObject()
                                                      .value("relatedPlaylists")
                                                      .toObject()
                                                      .value("uploads")
                                                      .toString();
                        if (!uploadsId.isEmpty())
                            uploadPlaylists << uploadsId;
                    }
                    if (uploadPlaylists.isEmpty()) {
                        emit channelUploadsLoaded({});
                        return;
                    }

                    auto pending = std::make_shared<int>(uploadPlaylists.size());
                    auto collectedIds = std::make_shared<QStringList>();

                    for (const QString &playlistId : uploadPlaylists) {
                        QUrl plUrl(kApiBase + QStringLiteral("/playlistItems"));
                        QUrlQuery plQuery;
                        plQuery.addQueryItem("part", "contentDetails");
                        plQuery.addQueryItem("playlistId", playlistId);
                        plQuery.addQueryItem("maxResults",
                                             QString::number(qBound(1, perChannel, 10)));
                        plUrl.setQuery(plQuery);

                        getJson(
                            plUrl,
                            [this, pending, collectedIds](const QJsonObject &plRoot) {
                                for (const QJsonValue &item : plRoot.value("items").toArray()) {
                                    const QString vid = item.toObject()
                                                            .value("contentDetails")
                                                            .toObject()
                                                            .value("videoId")
                                                            .toString();
                                    if (!vid.isEmpty() && !collectedIds->contains(vid))
                                        collectedIds->append(vid);
                                }
                                if (--(*pending) == 0)
                                    fetchPlaylistVideosDetails(*collectedIds);
                            },
                            [this, pending, collectedIds](const QString &) {
                                if (--(*pending) == 0)
                                    fetchPlaylistVideosDetails(*collectedIds);
                            });
                    }
                },
                [this](const QString &error) { emit feedFailed(error); });
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void YouTubeClient::fetchPlaylistVideosDetails(const QStringList &videoIds) {
    if (videoIds.isEmpty()) {
        emit channelUploadsLoaded({});
        return;
    }


    const QStringList ids = videoIds.mid(0, 50);
    QUrl url(kApiBase + QStringLiteral("/videos"));
    QUrlQuery query;
    query.addQueryItem("part", "snippet,contentDetails");
    query.addQueryItem("id", ids.join(QLatin1Char(',')));
    url.setQuery(query);

    getJson(
        url,
        [this](const QJsonObject &root) {
            QVector<Track> musicTracks;
            QVector<Track> allTracks;
            for (const QJsonValue &value : root.value("items").toArray()) {
                const QJsonObject object = value.toObject();
                const Track track = parseVideo(object);
                if (track.id.isEmpty())
                    continue;
                allTracks.push_back(track);
                if (object.value("snippet").toObject().value("categoryId").toString()
                    == QStringLiteral("10")) {
                    musicTracks.push_back(track);
                }
            }
            emit channelUploadsLoaded(musicTracks.isEmpty() ? allTracks : musicTracks);
        },
        [this](const QString &error) { emit feedFailed(error); });
}

void YouTubeClient::searchMusic(const QString &queryText, int maxResults) {
    if (queryText.trimmed().isEmpty())
        return;

    const quint64 generation = ++m_searchGeneration;
    ensureToken(
        [this, queryText, maxResults, generation]() {
            if (generation != m_searchGeneration)
                return;
            QUrl url(kApiBase + QStringLiteral("/search"));
            QUrlQuery query;
            query.addQueryItem("part", "snippet");
            query.addQueryItem("q", queryText);
            query.addQueryItem("type", "video");
            query.addQueryItem("videoCategoryId", "10");
            query.addQueryItem("maxResults", QString::number(qBound(1, maxResults, 25)));
            url.setQuery(query);

            getJson(
                url,
                [this, queryText, generation](const QJsonObject &root) {
                    if (generation != m_searchGeneration)
                        return;
                    QVector<Track> tracks;
                    for (const QJsonValue &value : root.value("items").toArray()) {
                        QJsonObject object = value.toObject();
                        const QString videoId =
                            object.value("id").toObject().value("videoId").toString();
                        if (!videoId.isEmpty())
                            object.insert(QStringLiteral("id"), videoId);
                        const Track track = parseVideo(object);
                        if (!track.id.isEmpty())
                            tracks.push_back(track);
                    }
                    emit musicSearchLoaded(queryText, tracks);
                },
                [this, generation](const QString &error) {
                    if (generation == m_searchGeneration)
                        emit feedFailed(error);
                });
        },
        [this, generation](const QString &error) {
            if (generation == m_searchGeneration)
                emit feedFailed(error);
        });
}

} // namespace moodify

