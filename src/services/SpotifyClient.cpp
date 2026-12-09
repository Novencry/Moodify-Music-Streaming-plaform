#include "SpotifyClient.h"
#include "SpotifyClient_p.h"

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

using namespace detail;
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


} // namespace moodify