#include "DiscordRichPresence.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>
#include <QRandomGenerator>
#include <QStringList>
#include <QTimer>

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

}

DiscordRichPresence::DiscordRichPresence(QObject *parent) : QObject(parent) {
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

void DiscordRichPresence::setApplicationId(const QString &applicationId) {

    const QString trimmed = applicationId.trimmed();
    const QString effective = trimmed.isEmpty()
                                  ? QString::fromLatin1(kDefaultApplicationId)
                                  : trimmed;
    if (m_applicationId == effective)
        return;
    m_applicationId = effective;
    dropSocket();
    m_failures = 0;
    if (m_enabled)
        connectIpc();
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
            // A friend clicked Listen Along on this profile. Accept:
            // joining only exposes the room code they already used,
            // and the room's own approval flow still applies.
            const QString userId = frame.value(QStringLiteral("data"))
                                       .toObject()
                                       .value(QStringLiteral("user"))
                                       .toObject()
                                       .value(QStringLiteral("id"))
                                       .toString();
            if (!userId.isEmpty())
                replyJoinRequest(userId, true);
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

