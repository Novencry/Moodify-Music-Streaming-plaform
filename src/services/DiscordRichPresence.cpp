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
        sendActivity(true, m_lastDetails, m_lastState, m_lastAlbum,
                     m_lastStartedEpochSec, m_lastArtworkUrl);
    });
}

DiscordRichPresence::~DiscordRichPresence() {
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
    }
}

void DiscordRichPresence::setEnabled(bool enabled) {
    if (m_enabled == enabled) {
        if (m_enabled && !m_applicationId.isEmpty() &&
            (!m_socket || m_socket->state() != QLocalSocket::ConnectedState))
            connectIpc(true);
        return;
    }
    m_enabled = enabled;
    if (!m_enabled) {
        clear();
        m_connecting = false;
        if (m_socket) {
            m_socket->disconnect(this);
            m_socket->abort();
            m_socket->deleteLater();
            m_socket = nullptr;
        }
        return;
    }
    if (!m_applicationId.isEmpty())
        connectIpc(true);
}

void DiscordRichPresence::setApplicationId(const QString &applicationId) {

    const QString trimmed = applicationId.trimmed();
    const QString effective = trimmed.isEmpty()
                                  ? QString::fromLatin1(kDefaultApplicationId)
                                  : trimmed;
    if (m_applicationId == effective)
        return;
    m_applicationId = effective;
    m_connecting = false;
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    m_ready = false;
    if (m_enabled)
        connectIpc(true);
}

bool DiscordRichPresence::connectIpc(bool force) {
    if (m_applicationId.isEmpty())
        return false;
    if (m_connecting)
        return true; // an async attempt sequence is already running

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (!force && m_lastConnectAttemptMs > 0 && nowMs - m_lastConnectAttemptMs < 30000)
        return false;
    m_lastConnectAttemptMs = nowMs;
    m_ready = false;
    m_receiveBuffer.clear();
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }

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
    QStringList names;
    for (int i = 0; i < 10; ++i) {
        const QString base = QStringLiteral("discord-ipc-%1").arg(i);
#ifdef Q_OS_WIN
        names << QStringLiteral("\\\\.\\pipe\\%1").arg(base);
#endif
        names << base;
    }
    if (m_connectAttempt >= names.size()) {
        m_connecting = false;
        qInfo() << "Discord RPC: no Discord IPC pipe available (is Discord running?)";
        return;
    }

    auto *socket = new QLocalSocket(this);
    m_socket = socket;
    connect(socket, &QLocalSocket::connected, this, &DiscordRichPresence::onConnected);
    connect(socket, &QLocalSocket::disconnected, this, &DiscordRichPresence::onDisconnected);
    connect(socket, &QLocalSocket::readyRead, this, &DiscordRichPresence::onReadyRead);
    connect(socket, &QLocalSocket::errorOccurred, this,
            [this](QLocalSocket::LocalSocketError) { advanceConnectAttempt(); });

    socket->connectToServer(names.at(m_connectAttempt));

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

void DiscordRichPresence::onConnected() {
    m_connecting = false;
    m_connectAttempt = 0;
    qInfo() << "Discord RPC connected";
    sendHandshake();
}

void DiscordRichPresence::onDisconnected() {
    if (m_connecting)
        return; // failed attempts are advanced by error/timeout instead
    m_ready = false;
    m_receiveBuffer.clear();
    if (auto *socket = qobject_cast<QLocalSocket *>(sender()))
        socket->deleteLater();
    m_socket = nullptr;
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
        // length means a corrupt/hostile peer — drop the buffer instead
        // of accumulating it without bound waiting for a frame that
        // will never complete.
        if (length > 1024 * 1024) {
            m_receiveBuffer.clear();
            break;
        }
        if (m_receiveBuffer.size() < 8 + int(length))
            break;
        const QByteArray payload = m_receiveBuffer.mid(8, int(length));
        m_receiveBuffer.remove(0, 8 + int(length));

        const QJsonObject frame = QJsonDocument::fromJson(payload).object();
        if (frame.value(QStringLiteral("cmd")).toString() == QStringLiteral("DISPATCH")
            && frame.value(QStringLiteral("evt")).toString() == QStringLiteral("READY")) {
            m_ready = true;
            const QString user = frame.value(QStringLiteral("data"))
                                     .toObject()
                                     .value(QStringLiteral("user"))
                                     .toObject()
                                     .value(QStringLiteral("username"))
                                     .toString();
            qInfo() << "Discord RPC ready" << user;

            if (!m_lastDetails.isEmpty())
                sendActivity(true, m_lastDetails, m_lastState, m_lastAlbum,
                             m_lastStartedEpochSec, m_lastArtworkUrl);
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
    if (!m_enabled || m_applicationId.isEmpty())
        return;
    m_lastDetails = title;
    m_lastState = artist;
    m_lastAlbum = album;
    m_lastArtworkUrl = artworkUrl;
    m_lastStartedEpochSec = startedEpochSec;
    m_lastDurationSec = durationSec;
    if (!m_socket || m_socket->state() != QLocalSocket::ConnectedState)
        connectIpc();
    sendActivity(true, title, artist, album, startedEpochSec, artworkUrl);
}

void DiscordRichPresence::clear() {
    m_lastDetails.clear();
    m_lastState.clear();
    m_lastAlbum.clear();
    m_lastArtworkUrl.clear();
    m_lastStartedEpochSec = 0;
    m_lastDurationSec = 0;
    sendActivity(false, QString(), QString(), QString(), 0);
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
    if (!m_enabled || m_applicationId.isEmpty())
        return;
    if (!m_socket || m_socket->state() != QLocalSocket::ConnectedState)
        return;


    if (!m_ready)
        return;

    m_lastActivitySentMs = QDateTime::currentMSecsSinceEpoch();

    QJsonObject args;
    args["pid"] = double(QCoreApplication::applicationPid());
    if (active) {
        // Listening activity (type 2, not Playing) for the track shown in
        // the bottom player bar, sent over the local IPC transport. No
        // party/secrets: Listen Along join was removed.
        // Layout mirrors Spotify's Discord widget (within generic RPC
        // limits): header "Listening to Moodify" (name), bold song
        // title (details), "by <artist>" (state), album as the artwork
        // hover text ("on <album>" — RPC has no third visible line),
        // and a start+end timestamp pair so Discord draws the
        // elapsed/total progress bar.
        QJsonObject activity;
        activity["type"] = 2; // ActivityTypes::Listening
        activity["name"] = QStringLiteral("Moodify");
        activity["details"] = title.isEmpty() ? QStringLiteral("Unknown title") : title;
        activity["state"] = artist.isEmpty() ? QStringLiteral("Unknown artist")
                                             : QStringLiteral("by %1").arg(artist);
        QJsonObject assets;
        if (artworkUrl.startsWith(QStringLiteral("http://"))
            || artworkUrl.startsWith(QStringLiteral("https://")))
            assets["large_image"] = artworkUrl;
        if (!album.isEmpty())
            assets["large_text"] = QStringLiteral("on %1").arg(album);
        if (!assets.isEmpty())
            activity["assets"] = assets;
        QJsonObject timestamps;
        timestamps["start"] = double(startedEpochSec);
        if (m_lastDurationSec > 0 && startedEpochSec > 0)
            timestamps["end"] = double(startedEpochSec + m_lastDurationSec);
        activity["timestamps"] = timestamps;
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

