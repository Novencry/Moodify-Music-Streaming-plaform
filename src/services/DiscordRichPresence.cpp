#include "DiscordRichPresence.h"

#include "SecureTokenStore.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace moodify {
namespace {
void append32(QByteArray &out, quint32 value) {
    for (int i = 0; i < 4; ++i)
        out.append(char((value >> (i * 8)) & 0xff));
}

// Discord rejects an activity (error 4000) when details, state or
// large_text is shorter than 2 or longer than 128 characters, and rejects
// large_image URLs over 256 characters (error 1000). One rejected field
// drops the whole update, so every free-text field goes through here.
constexpr int kMinFieldChars = 2;
constexpr int kMaxFieldChars = 128;
constexpr int kMaxImageUrlChars = 256;
constexpr int kHandshakeTimeoutMs = 5000;
constexpr int kNoDiscordPollMs = 10000;
constexpr int kMaxBackoffMs = 60000;
constexpr int kPipeCount = 10;
constexpr int kMaxAuthMessageChars = 200;
#ifdef Q_OS_WIN
constexpr int kNamesPerPipe = 2;
#else
constexpr int kNamesPerPipe = 1;
#endif

QString fitField(const QString &raw, const QString &fallback = QString()) {
    QString text = raw.simplified();
    if (text.isEmpty())
        text = fallback;
    if (text.isEmpty())
        return text;
    if (text.size() > kMaxFieldChars) {
        int keep = kMaxFieldChars - 1;
        if (text.at(keep - 1).isHighSurrogate())
            --keep;
        text = text.left(keep) + QChar(0x2026);
    }
    if (text.size() < kMinFieldChars)
        text += QLatin1Char(' ');
    return text;
}

// Discord OAuth sign-in endpoints. The authorize URL, PKCE flow,
// scopes and redirect URI mirror the Android app
// (DiscordOAuthRepository): Discord only accepts redirect URIs
// registered in the Developer Portal, and the registered one for
// this app is the custom-scheme discord-<applicationId> callback
// Android uses — a loopback redirect is rejected as invalid.
inline const QString kDiscordAuthorizeUrl = QStringLiteral("https://discord.com/oauth2/authorize");
inline const QString kDiscordTokenUrl = QStringLiteral("https://discord.com/api/oauth2/token");
inline const QString kDiscordUserUrl = QStringLiteral("https://discord.com/api/v10/users/@me");
inline const QString kDiscordAuthScope = QStringLiteral("openid identify sdk.social_layer_presence");

QString discordRedirectUriFor(const QString &applicationId) {
    return QStringLiteral("discord-%1:/authorize/callback").arg(applicationId);
}

#ifdef Q_OS_WIN
// Register the discord-<applicationId> URL protocol for the current
// user so Discord's redirect relaunches this exe with the callback
// in its arguments (main() forwards it to the running instance when
// one exists). Default values are written with the Win32 API
// because QSettings cannot address a key's unnamed (Default) value
// reliably.
void registerDiscordProtocolHandler(const QString &applicationId) {
    const QString scheme = QStringLiteral("discord-%1").arg(applicationId);
    const QString command = QStringLiteral("\"%1\" \"%2\"")
                                .arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()),
                                     QStringLiteral("%1"));
    const QString classesKey = QStringLiteral("Software\\Classes\\") + scheme;
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
                        reinterpret_cast<const wchar_t *>(classesKey.utf16()), 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &key, nullptr)
        != ERROR_SUCCESS)
        return;
    const wchar_t empty[] = L"";
    RegSetValueExW(key, L"URL Protocol", 0, REG_SZ,
                   reinterpret_cast<const BYTE *>(empty), sizeof(empty));
    const QString description = QStringLiteral("URL:Moodify Discord authorization callback");
    RegSetValueExW(key, nullptr, 0, REG_SZ,
                   reinterpret_cast<const BYTE *>(description.utf16()),
                   int((description.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);

    const QString commandKey = classesKey + QStringLiteral("\\shell\\open\\command");
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
                        reinterpret_cast<const wchar_t *>(commandKey.utf16()), 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &key, nullptr)
        != ERROR_SUCCESS)
        return;
    RegSetValueExW(key, nullptr, 0, REG_SZ,
                   reinterpret_cast<const BYTE *>(command.utf16()),
                   int((command.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
}

void unregisterDiscordProtocolHandler(const QString &applicationId) {
    if (!DiscordRichPresence::isValidApplicationId(applicationId))
        return;
    const QString classesKey = QStringLiteral("Software\\Classes\\discord-") + applicationId;
    RegDeleteTreeW(HKEY_CURRENT_USER, reinterpret_cast<const wchar_t *>(classesKey.utf16()));
}
#else
void registerDiscordProtocolHandler(const QString &) {}
void unregisterDiscordProtocolHandler(const QString &) {}
#endif

QString sanitizeAuthMessage(const QString &raw) {
    QString text;
    text.reserve(raw.size());
    for (const QChar ch : raw) {
        switch (ch.category()) {
        case QChar::Other_Control:
        case QChar::Other_Format:
        case QChar::Separator_Line:
        case QChar::Separator_Paragraph:
            text += QLatin1Char(' ');
            break;
        default:
            text += ch;
        }
    }
    text = text.simplified();
    if (text.size() > kMaxAuthMessageChars) {
        int keep = kMaxAuthMessageChars;
        if (text.at(keep - 1).isHighSurrogate())
            --keep;
        text.truncate(keep);
    }
    return text;
}

QString randomAuthString(int length) {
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

inline QString base64Url(const QByteArray &data) {
    return QString::fromLatin1(
        data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

}

DiscordRichPresence::DiscordRichPresence(QObject *parent) : QObject(parent) {
    m_net = new QNetworkAccessManager(this);
    loadTokens();
    QTimer::singleShot(0, this, [this] { maybeRefreshToken(); });
    m_activityRateTimer = new QTimer(this);
    m_activityRateTimer->setSingleShot(true);
    connect(m_activityRateTimer, &QTimer::timeout, this, [this] {
        if (!m_activityDirty)
            return;
        m_activityDirty = false;
        // Route back through sendActivity() so the 2-second window is
        // re-checked: if an immediate send happened in the meantime, this
        // reschedules instead of emitting a duplicate inside the window.
        if (m_trackActive)
            sendActivity(true, m_lastDetails, m_lastState, m_lastAlbum,
                         m_lastStartedEpochSec, m_lastArtworkUrl);
    });

    m_retryTimer = new QTimer(this);
    m_retryTimer->setSingleShot(true);
    connect(m_retryTimer, &QTimer::timeout, this, [this] { connectIpc(); });

    m_handshakeTimer = new QTimer(this);
    m_handshakeTimer->setSingleShot(true);
    m_handshakeTimer->setInterval(kHandshakeTimeoutMs);
    connect(m_handshakeTimer, &QTimer::timeout, this, &DiscordRichPresence::onHandshakeTimeout);
}

DiscordRichPresence::~DiscordRichPresence() {
    dropSocket();
}

void DiscordRichPresence::dropSocket() {
    m_ready = false;
    m_connecting = false;
    m_receiveBuffer.clear();
    if (m_handshakeTimer)
        m_handshakeTimer->stop();
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
}

int DiscordRichPresence::nextBackoffMs() {
    const int delay = qMin(kMaxBackoffMs, 5000 << qMin(m_failures, 4));
    ++m_failures;
    return delay;
}

void DiscordRichPresence::scheduleReconnect(int delayMs) {
    if (m_enabled && !m_applicationId.isEmpty())
        m_retryTimer->start(delayMs);
}

void DiscordRichPresence::setEnabled(bool enabled) {
    if (m_enabled == enabled) {
        if (m_enabled && !m_socket && !m_connecting && !m_retryTimer->isActive())
            connectIpc();
        return;
    }
    if (!enabled) {
        // Clear the shown activity while still enabled (sendActivityNow
        // ignores calls once disabled); the last track is kept so turning
        // the setting back on republishes it.
        sendActivity(false, QString(), QString(), QString(), 0);
        m_enabled = false;
        m_retryTimer->stop();
        dropSocket();
        return;
    }
    m_enabled = true;
    m_failures = 0;
    connectIpc();
}

bool DiscordRichPresence::isValidApplicationId(const QString &applicationId) {
    static const QRegularExpression pattern(QStringLiteral("\\A\\d{17,20}\\z"));
    return pattern.match(applicationId).hasMatch();
}

bool DiscordRichPresence::setApplicationId(const QString &applicationId) {
    const QString trimmed = applicationId.trimmed();
    const QString effective = trimmed.isEmpty()
                                  ? QString::fromLatin1(kDefaultApplicationId)
                                  : trimmed;
    if (!isValidApplicationId(effective)) {
        qWarning() << "Discord: rejected an invalid Application ID";
        emit authFailed(tr("Discord Application ID must be 17 to 20 digits."));
        return false;
    }
    if (m_applicationId == effective)
        return true;
    m_applicationId = effective;
    // A stored token was issued for the previous Application ID (the
    // OAuth client_id), so it no longer applies under the new one;
    // tell listeners so Settings drops back to "Not connected".
    if ((!m_accessToken.isEmpty() || !m_refreshToken.isEmpty())
        && !m_tokenApplicationId.isEmpty()
        && m_tokenApplicationId != m_applicationId)
        emit signedOut();
    maybeRefreshToken();
    dropSocket();
    m_failures = 0;
    if (m_enabled)
        connectIpc();
    return true;
}

bool DiscordRichPresence::connectIpc() {
    if (!m_enabled || m_applicationId.isEmpty())
        return false;
    if (m_connecting)
        return true; // an async attempt sequence is already running

    m_retryTimer->stop();
    dropSocket();

    // Async connect: probe the pipes one at a time via connected/error
    // signals instead of waitForConnected() loops, which blocked the UI
    // thread for up to ~2 s when Discord was not running.
    m_connectAttempt = 0;
    m_connecting = true;
    startConnectAttempt();
    return m_connecting;
}

void DiscordRichPresence::startConnectAttempt()
{
    if (m_connectAttempt >= kPipeCount * kNamesPerPipe) {
        m_connecting = false;
        if (!m_loggedNoDiscord)
            qInfo() << "Discord RPC: no Discord IPC pipe available (is Discord running?), retrying";
        m_loggedNoDiscord = true;
        scheduleReconnect(kNoDiscordPollMs);
        return;
    }

    m_pipeIndex = (m_firstPipe + m_connectAttempt / kNamesPerPipe) % kPipeCount;
    const QString base = QStringLiteral("discord-ipc-%1").arg(m_pipeIndex);
    const bool fullPath = kNamesPerPipe == 2 && m_connectAttempt % 2 == 0;
    const QString name = fullPath ? QStringLiteral("\\\\.\\pipe\\%1").arg(base) : base;

    auto *socket = new QLocalSocket(this);
    m_socket = socket;
    connect(socket, &QLocalSocket::connected, this, &DiscordRichPresence::onConnected);
    connect(socket, &QLocalSocket::disconnected, this, &DiscordRichPresence::onDisconnected);
    connect(socket, &QLocalSocket::readyRead, this, &DiscordRichPresence::onReadyRead);
    connect(socket, &QLocalSocket::errorOccurred, this,
            [this](QLocalSocket::LocalSocketError) { advanceConnectAttempt(); });

    socket->connectToServer(name);

    const QPointer<QLocalSocket> guard(socket);
    QTimer::singleShot(150, this, [this, guard] {
        if (!m_connecting || guard.isNull() || m_socket != guard.data())
            return;
        if (guard->state() == QLocalSocket::ConnectingState)
            advanceConnectAttempt();
    });
}

void DiscordRichPresence::advanceConnectAttempt()
{
    if (!m_connecting)
        return;
    QLocalSocket *socket = m_socket;
    m_socket = nullptr;
    ++m_connectAttempt;
    if (socket) {
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
    startConnectAttempt();
}

void DiscordRichPresence::onHandshakeTimeout() {
    qWarning() << "Discord RPC: no READY from pipe" << m_pipeIndex << "within"
               << kHandshakeTimeoutMs << "ms, trying the next pipe";
    m_firstPipe = (m_pipeIndex + 1) % kPipeCount;
    dropSocket();
    scheduleReconnect(nextBackoffMs());
}

void DiscordRichPresence::onConnected() {
    m_connecting = false;
    m_connectAttempt = 0;
    m_loggedNoDiscord = false;
    qInfo() << "Discord RPC connected on pipe" << m_pipeIndex;
    sendHandshake();
    m_handshakeTimer->start();
}

void DiscordRichPresence::onDisconnected() {
    if (m_connecting)
        return; // failed attempts are advanced by error/timeout instead
    qInfo() << "Discord RPC disconnected (Discord closed or restarted)";
    dropSocket();
    scheduleReconnect(nextBackoffMs());
}

void DiscordRichPresence::onReadyRead() {
    auto *socket = qobject_cast<QLocalSocket *>(sender());
    if (!socket)
        return;
    m_receiveBuffer.append(socket->readAll());

    const auto readU32 = [](const QByteArray &data, int offset) {
        return quint32(quint8(data[offset])) | (quint32(quint8(data[offset + 1])) << 8)
               | (quint32(quint8(data[offset + 2])) << 16)
               | (quint32(quint8(data[offset + 3])) << 24);
    };

    while (m_receiveBuffer.size() >= 8) {
        const quint32 length = readU32(m_receiveBuffer, 4);
        // Discord RPC frames are a few KB at most; a larger declared
        // length means a corrupt/hostile peer. The rest of that frame is
        // still in flight, so the stream can no longer be framed: drop
        // the connection rather than parse its tail as new headers.
        if (length > 1024 * 1024) {
            qWarning() << "Discord RPC: oversized frame (" << length
                       << "bytes), reconnecting to resynchronize";
            dropSocket();
            scheduleReconnect(nextBackoffMs());
            return;
        }
        if (m_receiveBuffer.size() < 8 + int(length))
            break;
        const QByteArray payload = m_receiveBuffer.mid(8, int(length));
        m_receiveBuffer.remove(0, 8 + int(length));

        const QJsonObject frame = QJsonDocument::fromJson(payload).object();
        if (frame.value(QStringLiteral("cmd")).toString() == QStringLiteral("DISPATCH")
            && frame.value(QStringLiteral("evt")).toString() == QStringLiteral("READY")) {
            m_ready = true;
            m_failures = 0;
            m_firstPipe = m_pipeIndex;
            m_handshakeTimer->stop();
            const QString user = frame.value(QStringLiteral("data"))
                                     .toObject()
                                     .value(QStringLiteral("user"))
                                     .toObject()
                                     .value(QStringLiteral("username"))
                                     .toString();
            qInfo() << "Discord RPC ready" << user;

            if (m_trackActive)
                sendActivity(true, m_lastDetails, m_lastState, m_lastAlbum,
                             m_lastStartedEpochSec, m_lastArtworkUrl);
        } else if (frame.value(QStringLiteral("evt")) == QStringLiteral("JOIN")
                   || frame.value(QStringLiteral("cmd")) == QStringLiteral("JOIN")) {
            // Listen Along click: Discord delivers the join secret we
            // advertised; the listener routes it to Together.
            const QString secret =
                frame.value(QStringLiteral("data")).toObject().value(QStringLiteral("secret")).toString();
            if (!secret.isEmpty()) {
                qInfo() << "Discord RPC: Listen Along join secret received";
                emit joinSecretReceived(secret);
            }
        } else if (frame.value(QStringLiteral("evt")) == QStringLiteral("JOIN_REQUEST")) {
            // Someone asked to join. Accepting hands them this profile's
            // join secret (the Together room code), so the host decides.
            const QJsonObject user = frame.value(QStringLiteral("data"))
                                         .toObject()
                                         .value(QStringLiteral("user"))
                                         .toObject();
            const QString userId = user.value(QStringLiteral("id")).toString();
            if (!userId.isEmpty())
                emit joinRequested(userId, user.value(QStringLiteral("username")).toString());
        } else if (frame.value(QStringLiteral("cmd")) == QStringLiteral("SET_ACTIVITY")
                   && frame.value(QStringLiteral("evt")) != QStringLiteral("ERROR")
                   && !frame.value(QStringLiteral("data")).toObject().contains(QStringLiteral("code"))) {
            // UpdateRichPresence completion callback (result.Successful()):
            // Discord echoes each SET_ACTIVITY with its resulting activity.
            const QJsonObject data = frame.value(QStringLiteral("data")).toObject();
            qInfo() << "Discord RPC activity updated:" << data.value(QStringLiteral("details")).toString()
                    << "-" << data.value(QStringLiteral("state")).toString();
        } else if (frame.contains(QStringLiteral("code"))
                   || frame.value(QStringLiteral("evt")) == QStringLiteral("ERROR")) {
            qWarning() << "Discord RPC error frame:" << frame;
        }
    }
}

void DiscordRichPresence::sendHandshake() {
    QJsonObject payload;
    payload["v"] = 1;
    payload["client_id"] = m_applicationId;
    sendFrame(0, payload);
}

void DiscordRichPresence::sendFrame(int opcode, const QJsonObject &payload) {
    if (!m_socket || m_socket->state() != QLocalSocket::ConnectedState)
        return;
    const QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    QByteArray out;
    out.reserve(8 + body.size());
    append32(out, quint32(opcode));
    append32(out, quint32(body.size()));
    out.append(body);
    m_socket->write(out);
    m_socket->flush();
}

void DiscordRichPresence::updateTrack(const QString &title, const QString &artist,
                                      const QString &album, qint64 startedEpochSec,
                                      const QString &artworkUrl, int durationSec) {
    const qint64 start =
        startedEpochSec > 0 ? startedEpochSec : QDateTime::currentSecsSinceEpoch();
    m_lastDetails = title;
    m_lastState = artist;
    m_lastAlbum = album;
    m_lastArtworkUrl = artworkUrl;
    m_lastStartedEpochSec = start;
    m_lastDurationSec = durationSec;
    m_trackActive = true;
    sendActivity(true, title, artist, album, start, artworkUrl);
}

void DiscordRichPresence::clear() {
    m_trackActive = false;
    sendActivity(false, QString(), QString(), QString(), 0);
}

void DiscordRichPresence::setJoinSecret(const QString &secret, const QString &partyId, int partySize)
{
    if (m_joinSecret == secret && m_partyId == partyId && m_partySize == partySize)
        return;
    m_joinSecret = secret;
    m_partyId = partyId;
    m_partySize = partySize;
    if (m_trackActive)
        sendActivity(true, m_lastDetails, m_lastState, m_lastAlbum, m_lastStartedEpochSec,
                     m_lastArtworkUrl);
}

void DiscordRichPresence::replyJoinRequest(const QString &userId, bool accept)
{
    QJsonObject args;
    args["user_id"] = userId;
    args["accept"] = accept;
    QJsonObject frame;
    frame["cmd"] = QStringLiteral("JOIN_REQUEST_REPLY");
    frame["args"] = args;
    frame["nonce"] = QString::number(QRandomGenerator::global()->generate64(), 16);
    sendFrame(1, frame);
}

bool DiscordRichPresence::isSignedIn() const {
    if (m_accessToken.isEmpty() && m_refreshToken.isEmpty())
        return false;
    // Tokens are bound to the Application ID they were issued for
    // (the OAuth client_id); a different ID in Settings means the
    // stored session no longer applies.
    return m_tokenApplicationId.isEmpty() || m_tokenApplicationId == m_applicationId;
}

void DiscordRichPresence::loadTokens() {
    QSettings settings;
    // Tokens are DPAPI-protected at rest via SecureTokenStore, like
    // the Spotify/YouTube tokens.
    m_accessToken = SecureTokenStore::readSecret(QStringLiteral("discord/accessToken"));
    m_refreshToken = SecureTokenStore::readSecret(QStringLiteral("discord/refreshToken"));
    m_tokenApplicationId = settings.value(QStringLiteral("discord/tokenApplicationId")).toString();
    m_expiresAt = settings.value(QStringLiteral("discord/expiresAt")).toLongLong();
    m_accountName = settings.value(QStringLiteral("discord/accountName")).toString();
    m_accountUsername = settings.value(QStringLiteral("discord/accountUsername")).toString();
    m_accountAvatarUrl = settings.value(QStringLiteral("discord/accountAvatarUrl")).toString();
    // A sign-in started by a previous process (closed before the
    // browser redirected back) carries its PKCE verifier/state
    // here so the relaunched instance can still complete it.
    m_verifier = SecureTokenStore::readSecret(QStringLiteral("discord/authVerifier"));
    m_authState = SecureTokenStore::readSecret(QStringLiteral("discord/authState"));
}

void DiscordRichPresence::clearPendingAuth() {
    m_verifier.clear();
    m_authState.clear();
    SecureTokenStore::removeSecret(QStringLiteral("discord/authVerifier"));
    SecureTokenStore::removeSecret(QStringLiteral("discord/authState"));
}

void DiscordRichPresence::clearTokens() {
    clearPendingAuth();
    m_accessToken.clear();
    m_refreshToken.clear();
    m_tokenApplicationId.clear();
    m_expiresAt = 0;
    m_accountName.clear();
    m_accountUsername.clear();
    m_accountAvatarUrl.clear();

    QSettings settings;
    SecureTokenStore::removeSecret(QStringLiteral("discord/accessToken"));
    SecureTokenStore::removeSecret(QStringLiteral("discord/refreshToken"));
    settings.remove(QStringLiteral("discord/tokenApplicationId"));
    settings.remove(QStringLiteral("discord/expiresAt"));
    settings.remove(QStringLiteral("discord/accountName"));
    settings.remove(QStringLiteral("discord/accountUsername"));
    settings.remove(QStringLiteral("discord/accountAvatarUrl"));
}

void DiscordRichPresence::disconnectDiscord() {
    const QString tokenApplicationId = m_tokenApplicationId;
    clearTokens();
    unregisterDiscordProtocolHandler(m_applicationId);
    if (tokenApplicationId != m_applicationId)
        unregisterDiscordProtocolHandler(tokenApplicationId);
    emit signedOut();
    emit authStatus(tr("Disconnected from Discord."));
}

void DiscordRichPresence::saveTokens(const QByteArray &json) {
    const QJsonObject object = QJsonDocument::fromJson(json).object();

    const QString access = object.value(QStringLiteral("access_token")).toString();
    if (!access.isEmpty())
        m_accessToken = access;

    const QString refresh = object.value(QStringLiteral("refresh_token")).toString();
    if (!refresh.isEmpty())
        m_refreshToken = refresh;

    const int expiresIn = object.value(QStringLiteral("expires_in")).toInt(3600);
    m_expiresAt = QDateTime::currentSecsSinceEpoch() + expiresIn - 60;
    m_tokenApplicationId = m_applicationId;

    SecureTokenStore::writeSecret(QStringLiteral("discord/accessToken"), m_accessToken);
    SecureTokenStore::writeSecret(QStringLiteral("discord/refreshToken"), m_refreshToken);
    QSettings settings;
    settings.setValue(QStringLiteral("discord/tokenApplicationId"), m_tokenApplicationId);
    settings.setValue(QStringLiteral("discord/expiresAt"), m_expiresAt);
}

void DiscordRichPresence::beginAuth() {
    if (!isValidApplicationId(m_applicationId)) {
        emit authFailed(tr("Set a valid Discord Application ID first (Discord Application ID…)."));
        return;
    }

    m_verifier = randomAuthString(64);
    m_authState = randomAuthString(32);
    // Persisted so a callback that relaunches the app (it was
    // closed while the browser was open) can still be completed;
    // cleared when the exchange finishes either way.
    SecureTokenStore::writeSecret(QStringLiteral("discord/authVerifier"), m_verifier);
    SecureTokenStore::writeSecret(QStringLiteral("discord/authState"), m_authState);
    const QString challenge = base64Url(
        QCryptographicHash::hash(m_verifier.toUtf8(), QCryptographicHash::Sha256));

    // Same redirect registration as Android: the
    // discord-<applicationId> scheme must be handled by this exe
    // before Discord redirects the browser back to it.
    registerDiscordProtocolHandler(m_applicationId);

    QUrlQuery query;
    query.addQueryItem(QStringLiteral("client_id"), m_applicationId);
    query.addQueryItem(QStringLiteral("response_type"), QStringLiteral("code"));
    query.addQueryItem(QStringLiteral("redirect_uri"), discordRedirectUriFor(m_applicationId));
    query.addQueryItem(QStringLiteral("scope"), kDiscordAuthScope);
    query.addQueryItem(QStringLiteral("state"), m_authState);
    query.addQueryItem(QStringLiteral("code_challenge"), challenge);
    query.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));

    QUrl url(kDiscordAuthorizeUrl);
    url.setQuery(query);

    emit authStatus(tr("Opening your browser so you can authorize Discord…"));
    QDesktopServices::openUrl(url);
}

void DiscordRichPresence::completeAuthRedirect(const QUrl &url) {
    const QString expectedScheme = QStringLiteral("discord-") + m_applicationId;
    if (!url.isValid() || url.scheme().compare(expectedScheme, Qt::CaseInsensitive) != 0
        || !url.authority().isEmpty()
        || url.path() != QStringLiteral("/authorize/callback")) {
        qInfo() << "Discord: ignored a callback with an unexpected scheme or path";
        return;
    }

    const QUrlQuery query(url);
    const QString state = query.queryItemValue(QStringLiteral("state"));
    if (m_authState.isEmpty() || state.isEmpty() || state != m_authState) {
        qInfo() << "Discord: ignored a callback that does not match a pending sign-in";
        return;
    }

    const QString code = query.queryItemValue(QStringLiteral("code"));
    if (!code.isEmpty()) {
        exchangeCode(code);
        return;
    }

    const QString error = sanitizeAuthMessage(query.queryItemValue(QStringLiteral("error"), QUrl::FullyDecoded));
    const QString description =
        sanitizeAuthMessage(query.queryItemValue(QStringLiteral("error_description"), QUrl::FullyDecoded));
    clearPendingAuth();
    if (!error.isEmpty() || !description.isEmpty()) {
        emit authFailed(tr("Discord authorization failed: %1")
                            .arg(!description.isEmpty() ? description : error));
        return;
    }
    emit authFailed(tr("Discord authorization failed: the response carried no code. "
                      "Start the sign-in again from Settings."));
}

void DiscordRichPresence::exchangeCode(const QString &code) {
    emit authStatus(tr("Exchanging the Discord authorization code…"));

    QUrlQuery body;
    body.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("authorization_code"));
    body.addQueryItem(QStringLiteral("code"), code);
    body.addQueryItem(QStringLiteral("redirect_uri"), discordRedirectUriFor(m_applicationId));
    body.addQueryItem(QStringLiteral("client_id"), m_applicationId);
    body.addQueryItem(QStringLiteral("code_verifier"), m_verifier);

    QNetworkRequest request{QUrl(kDiscordTokenUrl)};
    request.setTransferTimeout(12000);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded"));

    QNetworkReply *reply = m_net->post(request, body.toString(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        clearPendingAuth();
        if (reply->error() != QNetworkReply::NoError) {
            emit authFailed(tr("Discord token exchange failed: %1")
                                .arg(sanitizeAuthMessage(QString::fromUtf8(data))));
            return;
        }
        saveTokens(data);
        emit authStatus(tr("Connected to Discord."));
        emit authenticated();
        fetchAccount();
    });
}

void DiscordRichPresence::maybeRefreshToken() {
    if (!isSignedIn() || m_refreshInFlight)
        return;
    const bool expired = m_expiresAt > 0 && QDateTime::currentSecsSinceEpoch() >= m_expiresAt;
    if ((expired || m_accessToken.isEmpty()) && !m_refreshToken.isEmpty())
        refreshAccessToken();
    else if (m_accountName.isEmpty() && !m_accessToken.isEmpty())
        fetchAccount();
}

void DiscordRichPresence::refreshAccessToken() {
    if (m_refreshToken.isEmpty() || m_refreshInFlight)
        return;
    m_refreshInFlight = true;

    QUrlQuery body;
    body.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("refresh_token"));
    body.addQueryItem(QStringLiteral("refresh_token"), m_refreshToken);
    body.addQueryItem(QStringLiteral("client_id"), m_applicationId);

    QNetworkRequest request{QUrl(kDiscordTokenUrl)};
    request.setTransferTimeout(12000);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded"));

    QNetworkReply *reply = m_net->post(request, body.toString(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        m_refreshInFlight = false;
        if (reply->error() == QNetworkReply::NoError) {
            saveTokens(data);
            fetchAccount();
        } else if (status == 400 || status == 401) {
            // Only a refusal from Discord (revoked or invalid grant)
            // ends the login. A timeout or offline error keeps the
            // tokens for later.
            clearTokens();
            emit signedOut();
        }
    });
}

void DiscordRichPresence::fetchAccount() {
    if (m_accessToken.isEmpty() || !m_net)
        return;

    QNetworkRequest request{QUrl(kDiscordUserUrl)};
    request.setTransferTimeout(12000);
    request.setRawHeader("Authorization", ("Bearer " + m_accessToken).toUtf8());

    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            return; // best-effort account label only
        const QJsonObject user = QJsonDocument::fromJson(reply->readAll()).object();

        const QString id = user.value(QStringLiteral("id")).toString();
        m_accountUsername = user.value(QStringLiteral("username")).toString();
        const QString display = user.value(QStringLiteral("global_name")).toString();
        m_accountName = !display.isEmpty() ? display : m_accountUsername;

        const QString avatarHash = user.value(QStringLiteral("avatar")).toString();
        if (!id.isEmpty()) {
            if (!avatarHash.isEmpty()) {
                const QString extension = avatarHash.startsWith(QStringLiteral("a_"))
                                              ? QStringLiteral("gif")
                                              : QStringLiteral("png");
                m_accountAvatarUrl = QStringLiteral(
                                         "https://cdn.discordapp.com/avatars/%1/%2.%3?size=256")
                                         .arg(id, avatarHash, extension);
            } else {
                const int discriminator = user.value(QStringLiteral("discriminator")).toInt();
                const int index = discriminator > 0
                                      ? discriminator % 6
                                      : int((id.toLongLong() >> 22) % 6);
                m_accountAvatarUrl = QStringLiteral(
                                         "https://cdn.discordapp.com/embed/avatars/%1.png")
                                         .arg(index);
            }
        }

        QSettings settings;
        settings.setValue(QStringLiteral("discord/accountName"), m_accountName);
        settings.setValue(QStringLiteral("discord/accountUsername"), m_accountUsername);
        settings.setValue(QStringLiteral("discord/accountAvatarUrl"), m_accountAvatarUrl);
        emit authenticated();
    });
}

void DiscordRichPresence::sendActivity(bool active, const QString &title, const QString &artist,
                                       const QString &album, qint64 startedEpochSec,
                                       const QString &artworkUrl) {
    if (!active) {
        m_activityDirty = false;
        if (m_activityRateTimer)
            m_activityRateTimer->stop();
        sendActivityNow(false, title, artist, album, startedEpochSec, artworkUrl);
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 elapsed = now - m_lastActivitySentMs;
    if (elapsed >= 2000) {
        // Sending now supersedes any coalesced update still pending.
        m_activityDirty = false;
        if (m_activityRateTimer)
            m_activityRateTimer->stop();
        sendActivityNow(active, title, artist, album, startedEpochSec, artworkUrl);
        return;
    }
    m_activityDirty = true;
    if (m_activityRateTimer && !m_activityRateTimer->isActive())
        m_activityRateTimer->start(int(2000 - elapsed));
}

void DiscordRichPresence::sendActivityNow(bool active, const QString &title, const QString &artist,
                                          const QString &album, qint64 startedEpochSec,
                                          const QString &artworkUrl) {
    if (!m_enabled || m_applicationId.isEmpty() || !m_ready || !m_socket
        || m_socket->state() != QLocalSocket::ConnectedState)
        return;

    m_lastActivitySentMs = QDateTime::currentMSecsSinceEpoch();

    QJsonObject args;
    args["pid"] = double(QCoreApplication::applicationPid());
    if (active) {
        // Listening activity (type 2, not Playing) for the track shown in
        // the bottom player bar, sent over the local IPC transport. When
        // a Together room is active, secrets.join + party make Discord
        // show Listen Along on this profile; clicking it delivers a
        // JOIN dispatch with the room code (see onReadyRead).
        // Layout mirrors Spotify's Discord widget (within generic RPC
        // limits): header "Listening to Moodify" (name), bold song
        // title (details), "by <artist>" (state), album as the artwork
        // hover text ("on <album>" — RPC has no third visible line),
        // and a start+end timestamp pair so Discord draws the
        // elapsed/total progress bar.
        QJsonObject activity;
        activity["type"] = 2; // ActivityTypes::Listening
        activity["name"] = QStringLiteral("Moodify");
        activity["details"] = fitField(title, QStringLiteral("Unknown title"));
        activity["state"] = fitField(artist.simplified().isEmpty()
                                         ? QStringLiteral("Unknown artist")
                                         : QStringLiteral("by %1").arg(artist));
        QJsonObject assets;
        if ((artworkUrl.startsWith(QStringLiteral("http://"))
             || artworkUrl.startsWith(QStringLiteral("https://")))
            && artworkUrl.size() <= kMaxImageUrlChars)
            assets["large_image"] = artworkUrl;
        if (!album.simplified().isEmpty())
            assets["large_text"] = fitField(QStringLiteral("on %1").arg(album));
        if (!assets.isEmpty())
            activity["assets"] = assets;
        QJsonObject timestamps;
        timestamps["start"] = double(startedEpochSec);
        if (m_lastDurationSec > 0)
            timestamps["end"] = double(startedEpochSec + m_lastDurationSec);
        activity["timestamps"] = timestamps;
        if (!m_joinSecret.isEmpty()) {
            QJsonObject secrets;
            secrets["join"] = m_joinSecret;
            activity["secrets"] = secrets;
            if (!m_partyId.isEmpty()) {
                QJsonObject party;
                party["id"] = m_partyId;
                party["size"] = QJsonArray{qMax(1, m_partySize), 99};
                activity["party"] = party;
            }
        }
        args["activity"] = activity;
    } else {
        args["activity"] = QJsonValue::Null;
    }

    QJsonObject frame;
    frame["cmd"] = QStringLiteral("SET_ACTIVITY");
    frame["args"] = args;
    frame["nonce"] = QString::number(QRandomGenerator::global()->generate64(), 16);
    sendFrame(1, frame);
    if (active)
        qInfo() << "Discord RPC activity:" << title << "-" << artist
                << (artworkUrl.isEmpty() ? QString() : QStringLiteral("[cover art]"));
}

} // namespace moodify

