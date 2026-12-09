#include "SpotifyClient.h"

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
#include <QSettings>
#include <QMetaObject>
#include <QStringList>
#include <QThreadPool>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <memory>



namespace moodify {
namespace {

const QString kRedirectUri = QStringLiteral("http://127.0.0.1:8888/callback");
const QString kAuthorizeUrl = QStringLiteral("https://accounts.spotify.com/authorize");
const QString kTokenUrl = QStringLiteral("https://accounts.spotify.com/api/token");
const QString kApiBase = QStringLiteral("https://api.spotify.com/v1");

// Spotify Client IDs are 32 hexadecimal characters. Anything else
// (a Google OAuth secret "GOCSPX-...", a YouTube client ID, …) can
// never authorize — Spotify just shows "client_id: Invalid" in the
// browser, with no way back since Connect only prompts when the
// stored ID is empty. Validate up front instead.
bool looksLikeSpotifyClientId(const QString &value)
{
    const QString id = value.trimmed();
    if (id.size() != 32)
        return false;
    for (const QChar ch : id) {
        if (!ch.isDigit()
            && !(ch >= QLatin1Char('a') && ch <= QLatin1Char('f'))
            && !(ch >= QLatin1Char('A') && ch <= QLatin1Char('F')))
            return false;
    }
    return true;
}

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



QString normalizeForMatch(const QString &text) {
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

QString base64Url(const QByteArray &data) {
    return QString::fromLatin1(
        data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

Track parseTrackObject(const QJsonObject &object) {
    Track track;
    track.source = TrackSource::Spotify;
    track.id = object.value("id").toString();
    track.title = object.value("name").toString();

    QStringList artists;
    const QJsonArray artistArray = object.value("artists").toArray();
    for (const QJsonValue &artist : artistArray)
        artists << artist.toObject().value("name").toString();
    track.artist = artists.join(QStringLiteral(", "));

    const QJsonObject album = object.value("album").toObject();
    track.album = album.value("name").toString();
    track.albumId = album.value("id").toString();
    track.durationSec = object.value("duration_ms").toInt() / 1000;

    const QJsonArray images = album.value("images").toArray();
    if (!images.isEmpty())
        track.artworkUrl = images.first().toObject().value("url").toString();

    return track;
}

QString embedCoverUrl(const QJsonObject &entity) {
    const QJsonArray sources = entity.value("coverArt").toObject().value("sources").toArray();
    for (const QJsonValue &source : sources) {
        const QString url = source.toObject().value("url").toString();
        if (!url.isEmpty())
            return url;
    }
    const QJsonArray images = entity.value("visualIdentity").toObject().value("image").toArray();
    if (!images.isEmpty())
        return images.last().toObject().value("url").toString();
    return {};
}

// Reads the playlist from the embed page's __NEXT_DATA__ JSON:
// props.pageProps.state.data.entity { name, coverArt.sources[].url,
// trackList[] { uri, title, subtitle (artists), duration (ms) } }.
// The embed carries no per-track artwork.
bool parseEmbedPlaylist(const QByteArray &html, QString &title, QString &coverUrl,
                        QVector<Track> &tracks) {
    const int marker = html.indexOf("id=\"__NEXT_DATA__\"");
    if (marker < 0)
        return false;
    const int start = html.indexOf('>', marker);
    const int end = start < 0 ? -1 : html.indexOf("</script>", start);
    if (end < 0)
        return false;

    const QJsonDocument doc = QJsonDocument::fromJson(html.mid(start + 1, end - start - 1));
    const QJsonObject entity = doc.object()
                                   .value("props").toObject()
                                   .value("pageProps").toObject()
                                   .value("state").toObject()
                                   .value("data").toObject()
                                   .value("entity").toObject();
    if (entity.isEmpty())
        return false;

    title = entity.value("name").toString().trimmed();
    if (title.isEmpty())
        title = entity.value("title").toString().trimmed();
    coverUrl = embedCoverUrl(entity);

    static const QString trackPrefix = QStringLiteral("spotify:track:");
    for (const QJsonValue &value : entity.value("trackList").toArray()) {
        const QJsonObject item = value.toObject();
        const QString uri = item.value("uri").toString();
        if (!uri.startsWith(trackPrefix))
            continue;
        Track track;
        track.source = TrackSource::Spotify;
        track.id = uri.mid(trackPrefix.size());
        track.title = item.value("title").toString();
        track.artist = item.value("subtitle").toString().replace(QChar(0x00A0), QLatin1Char(' '));
        track.durationSec = item.value("duration").toInt() / 1000;
        track.explicitFlag = item.value("isExplicit").toBool();
        if (!track.id.isEmpty() && !track.title.isEmpty())
            tracks.push_back(track);
    }
    return true;
}

}

SpotifyClient::SpotifyClient(QObject *parent)
    : QObject(parent), m_net(new QNetworkAccessManager(this)) {
    qRegisterMetaType<SpotifyProfile>("SpotifyProfile");
    loadTokens();
}

SpotifyClient::~SpotifyClient() {
    if (m_server)
        m_server->close();
}

bool SpotifyClient::isAuthenticated() const {
    return !m_accessToken.isEmpty() || !m_refreshToken.isEmpty();
}

void SpotifyClient::loadTokens() {
    QSettings settings;
    m_clientId = settings.value("spotify/clientId").toString();
    if (m_clientId.isEmpty())
        m_clientId = qEnvironmentVariable("SPOTIFY_CLIENT_ID");
    // Tokens are DPAPI-protected at rest (readSecret also migrates any
    // legacy plaintext values written by older builds).
    m_accessToken = SecureTokenStore::readSecret("spotify/accessToken");
    m_refreshToken = SecureTokenStore::readSecret("spotify/refreshToken");
    m_expiresAt = settings.value("spotify/expiresAt").toLongLong();
}

void SpotifyClient::setClientId(const QString &clientId) {
    m_clientId = clientId.trimmed();

    QSettings settings;
    settings.setValue("spotify/clientId", m_clientId);


    m_accessToken.clear();
    m_refreshToken.clear();
    m_expiresAt = 0;
    SecureTokenStore::removeSecret("spotify/accessToken");
    SecureTokenStore::removeSecret("spotify/refreshToken");
    settings.remove("spotify/expiresAt");
}

void SpotifyClient::disconnectSpotify() {
    m_accessToken.clear();
    m_refreshToken.clear();
    m_expiresAt = 0;

    QSettings settings;
    SecureTokenStore::removeSecret("spotify/accessToken");
    SecureTokenStore::removeSecret("spotify/refreshToken");
    settings.remove("spotify/expiresAt");

    emit signedOut();
    emit authStatus(tr("Disconnected from Spotify."));
}

void SpotifyClient::clearCredentials() {
    m_clientId.clear();
    m_accessToken.clear();
    m_refreshToken.clear();
    m_expiresAt = 0;

    QSettings settings;
    settings.remove(QStringLiteral("spotify/clientId"));
    settings.remove(QStringLiteral("spotify/expiresAt"));
    SecureTokenStore::removeSecret(QStringLiteral("spotify/accessToken"));
    SecureTokenStore::removeSecret(QStringLiteral("spotify/refreshToken"));

    emit signedOut();
    emit authStatus(tr("Spotify credentials cleared — paste your Client ID again to reconnect."));
}

void SpotifyClient::beginAuth() {
    if (m_clientId.isEmpty()) {
        emit authFailed(tr("Set a Spotify Client ID first (Spotify → Set Client ID…)."));
        return;
    }

    if (!looksLikeSpotifyClientId(m_clientId)) {
        // Wrong-credential paste (commonly a Google OAuth secret or
        // YouTube ID saved earlier): clear the stored value so the
        // next Connect prompts again instead of looping on Spotify's
        // bare "client_id: Invalid" page.
        const bool googleSecret =
            m_clientId.trimmed().startsWith(QStringLiteral("GOCSPX-"));
        m_clientId.clear();
        QSettings().remove(QStringLiteral("spotify/clientId"));
        emit authFailed(
            googleSecret
                ? tr("Invalid Spotify Client ID — cleared (that looks like a "
                     "Google OAuth secret). Paste the ID from "
                     "developer.spotify.com/dashboard.")
                : tr("Invalid Spotify Client ID — cleared (Spotify IDs are "
                     "32 letters/digits). Paste the ID from "
                     "developer.spotify.com/dashboard."));
        return;
    }

    m_verifier = randomString(64);
    const QString challenge = base64Url(
        QCryptographicHash::hash(m_verifier.toUtf8(), QCryptographicHash::Sha256));

    if (!m_server) {
        m_server = new QTcpServer(this);
        connect(m_server, &QTcpServer::newConnection, this, &SpotifyClient::handleAuthCallback);
    }
    if (!m_server->isListening()) {
        if (!m_server->listen(QHostAddress::LocalHost, 8888)) {
            emit authFailed(tr("Cannot listen on 127.0.0.1:8888 (%1). "
                               "Close the other program using this port and try again.")
                                .arg(m_server->errorString()));
            return;
        }
    }

    QUrlQuery query;
    query.addQueryItem("client_id", m_clientId);
    query.addQueryItem("response_type", "code");
    query.addQueryItem("redirect_uri", kRedirectUri);
    query.addQueryItem("code_challenge_method", "S256");
    query.addQueryItem("code_challenge", challenge);
    // Write scopes (user-library-modify, playlist-modify-*) let the
// local heart button mirror to Spotify Liked Songs. Refresh tokens
// keep the originally granted set, so existing users grant these on
// their next interactive Connect.
query.addQueryItem("scope", "user-read-private playlist-read-private "
                                "playlist-read-collaborative user-library-read "
                                "user-top-read user-read-recently-played "
                                "user-follow-read user-read-email "
                                "user-library-modify playlist-modify-public "
                                "playlist-modify-private");

    QUrl url(kAuthorizeUrl);
    url.setQuery(query);

    emit authStatus(tr("Opening your browser so you can authorize Spotify…"));
    QDesktopServices::openUrl(url);
}

void SpotifyClient::handleAuthCallback() {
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
                            "Spotify connected. You can close this tab and return to Music Player.");
                        exchangeCode(code);
                    } else {
                        message = QStringLiteral("Spotify authorization failed");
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

void SpotifyClient::exchangeCode(const QString &code) {
    emit authStatus(tr("Exchanging the Spotify authorization code…"));

    QUrlQuery body;
    body.addQueryItem("grant_type", "authorization_code");
    body.addQueryItem("code", code);
    body.addQueryItem("redirect_uri", kRedirectUri);
    body.addQueryItem("client_id", m_clientId);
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
            emit authFailed(tr("Spotify token exchange failed: %1").arg(QString::fromUtf8(data)));
            return;
        }
        saveTokens(data);
        emit authStatus(tr("Connected to Spotify."));
        emit authenticated();
    });
}

void SpotifyClient::refreshAccessToken(std::function<void(bool refreshed)> onDone) {
    if (m_refreshToken.isEmpty()) {
        if (onDone)
            onDone(false);
        return;
    }
    // Single-flight: concurrent callers (startup fires profile +
    // playlists + recent in parallel; 401 retries likewise) queue
    // behind the one in-flight refresh instead of each POSTing /api/token.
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
            // Only a refusal from Spotify (revoked or invalid grant) ends the
            // login. A timeout or offline error keeps the tokens for later.
            m_accessToken.clear();
            m_refreshToken.clear();
            m_expiresAt = 0;
            QSettings settings;
            SecureTokenStore::removeSecret("spotify/accessToken");
            SecureTokenStore::removeSecret("spotify/refreshToken");
            settings.remove("spotify/expiresAt");
        }
        if (onDone)
            onDone(refreshed);
        for (auto &callback : callbacks)
            callback(refreshed);
    });
}

QString SpotifyClient::refreshFailureMessage() const {
    if (m_refreshToken.isEmpty())
        return tr("Spotify session expired. Use Spotify → Connect again.");
    return tr("Could not reach Spotify to refresh the session. Check your connection and try again.");
}

void SpotifyClient::saveTokens(const QByteArray &json) {
    const QJsonObject object = QJsonDocument::fromJson(json).object();

    const QString access = object.value("access_token").toString();
    if (!access.isEmpty())
        m_accessToken = access;

    const QString refresh = object.value("refresh_token").toString();
    if (!refresh.isEmpty())
        m_refreshToken = refresh;

    const int expiresIn = object.value("expires_in").toInt(3600);
    m_expiresAt = QDateTime::currentSecsSinceEpoch() + expiresIn - 60;

    SecureTokenStore::writeSecret("spotify/accessToken", m_accessToken);
    SecureTokenStore::writeSecret("spotify/refreshToken", m_refreshToken);
    QSettings().setValue("spotify/expiresAt", m_expiresAt);
}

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





void SpotifyClient::ensureToken(std::function<void()> onReady,
                                std::function<void(const QString &)> onError) {
    if (!isAuthenticated()) {
        if (onError)
            onError(tr("Not connected to Spotify."));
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
            onError(tr("Spotify session expired. Connect again."));
        return;
    }
    if (onReady)
        onReady();
}

void SpotifyClient::getJson(const QUrl &url, std::function<void(const QJsonObject &)> onOk,
                            std::function<void(const QString &)> onError, bool retried) {
    if (m_accessToken.isEmpty()) {
        if (onError)
            onError(tr("Spotify session expired. Connect again."));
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
                        onError(tr("Spotify request failed (HTTP %1): %2")
                                    .arg(status)
                                    .arg(QString::fromUtf8(data).left(220)));
                    return;
                }

                if (onOk)
                    onOk(QJsonDocument::fromJson(data).object());
            });
}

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

