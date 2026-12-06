#include "DiscordRichPresence.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>
#include <QUuid>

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

#ifdef Q_OS_WIN
// Discord launches an app when a friend clicks Join via the protocol
// `discord-<application_id>://` (see discord-rpc "hard mode" docs). This is
// NOT the custom URL scheme in the Dev Portal (that one is for activity
// buttons). Registering it on the friend's machine is what lets a Join click
// start Moodify there; the join secret itself then arrives over IPC as an
// ACTIVITY_JOIN dispatch once the launched instance connects.
void registerDiscordProtocol(const QString &applicationId) {
    const QString id = applicationId.trimmed();
    if (id.isEmpty() || id.contains(QRegularExpression(QStringLiteral("[^A-Za-z0-9-]"))))
        return;
    const QString exe = QCoreApplication::applicationFilePath();
    if (exe.isEmpty())
        return;
    const std::wstring keyPath =
        L"Software\\Classes\\discord-" + id.toStdWString();
    HKEY rootKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, keyPath.c_str(), 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &rootKey, nullptr) != ERROR_SUCCESS)
        return;
    const auto setDefault = [](HKEY key, const std::wstring &value) {
        RegSetValueExW(key, nullptr, 0, REG_SZ,
                       reinterpret_cast<const BYTE *>(value.c_str()),
                       DWORD((value.size() + 1) * sizeof(wchar_t)));
    };
    setDefault(rootKey, L"URL:Discord Protocol");
    RegSetValueExW(rootKey, L"URL Protocol", 0, REG_SZ,
                   reinterpret_cast<const BYTE *>(L""), DWORD(sizeof(wchar_t)));
    HKEY commandKey = nullptr;
    if (RegCreateKeyExW(rootKey, L"shell\\open\\command", 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &commandKey, nullptr) == ERROR_SUCCESS) {
        setDefault(commandKey, L"\"" + exe.toStdWString() + L"\" \"%1\"");
        RegCloseKey(commandKey);
    }
    RegCloseKey(rootKey);
}

void unregisterDiscordProtocol(const QString &applicationId) {
    const QString id = applicationId.trimmed();
    if (id.isEmpty() || id.contains(QRegularExpression(QStringLiteral("[^A-Za-z0-9-]"))))
        return;
    const std::wstring keyPath =
        L"Software\\Classes\\discord-" + id.toStdWString();
    RegDeleteTreeW(HKEY_CURRENT_USER, keyPath.c_str());
}
#endif
}

DiscordRichPresence::DiscordRichPresence(QObject *parent) : QObject(parent) {
    m_partyId = QUuid::createUuid().toString(QUuid::WithoutBraces);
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

bool DiscordRichPresence::listenAlongEnabled() const {
    return QSettings().value(QStringLiteral("moodify/discord/listenAlong"), true).toBool();
}

void DiscordRichPresence::setListenAlongEnabled(bool enabled) {
    QSettings().setValue(QStringLiteral("moodify/discord/listenAlong"), enabled);
    if (!enabled) {
        m_listenerCount = 0;
        m_joinToken.clear();
        m_tokenTrackKey.clear();
    }
    if (m_enabled && !m_lastDetails.isEmpty())
        sendActivity(true, m_lastDetails, m_lastState, m_lastAlbum,
                     m_lastStartedEpochSec, m_lastArtworkUrl);
    qInfo() << "Discord Listen Along" << (enabled ? "enabled" : "disabled");
}

QString DiscordRichPresence::buildJoinToken(const QString &title, const QString &artist,
                                            qint64 startedEpochSec, int durationSec) {
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const qint64 positionMs = startedEpochSec > 0
        ? qMax<qint64>(0, nowMs - startedEpochSec * 1000)
        : 0;

    QString trimmedTitle = title;
    QString trimmedArtist = artist;
    QString token;
    for (int attempt = 0; attempt < 24; ++attempt) {
        QJsonObject payload;
        payload["v"] = 1;
        payload["t"] = trimmedTitle;
        payload["a"] = trimmedArtist;
        payload["p"] = double(positionMs);
        payload["ts"] = double(nowMs);
        payload["d"] = durationSec;
        const QByteArray json = QJsonDocument(payload).toJson(QJsonDocument::Compact);
        token = QString::fromLatin1(
            json.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        if (token.size() <= 120)
            break;
        if (trimmedTitle.size() > 1)
            trimmedTitle.chop(4);
        else if (trimmedArtist.size() > 1)
            trimmedArtist.chop(4);
        else
            break;
    }
    return token;
}

void DiscordRichPresence::sendJoinRequestResponse(const QString &userId, bool accept) {
    // Documented RPC commands for an Ask-to-Join request are
    // SEND_ACTIVITY_JOIN_INVITE (accept) / CLOSE_ACTIVITY_REQUEST (reject).
    QJsonObject frame;
    frame["cmd"] = accept ? QStringLiteral("SEND_ACTIVITY_JOIN_INVITE")
                          : QStringLiteral("CLOSE_ACTIVITY_REQUEST");
    QJsonObject args;
    args["user_id"] = userId;
    frame["args"] = args;
    frame["nonce"] = QString::number(QRandomGenerator::global()->generate64(), 16);
    sendFrame(1, frame);
}

void DiscordRichPresence::sendSubscribe(const QString &eventName) {
    QJsonObject frame;
    frame["cmd"] = QStringLiteral("SUBSCRIBE");
    frame["evt"] = eventName;
    frame["args"] = QJsonObject();
    frame["nonce"] = QString::number(QRandomGenerator::global()->generate64(), 16);
    sendFrame(1, frame);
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
#ifdef Q_OS_WIN
    if (!m_applicationId.isEmpty() && m_applicationId != effective)
        unregisterDiscordProtocol(m_applicationId);
    registerDiscordProtocol(effective);
#endif
    if (m_applicationId == effective)
        return;
    m_applicationId = effective;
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

    for (int i = 0; i < 10; ++i) {
        auto *socket = new QLocalSocket(this);


        m_socket = socket;
        connect(socket, &QLocalSocket::connected, this, &DiscordRichPresence::onConnected);
        connect(socket, &QLocalSocket::disconnected, this, &DiscordRichPresence::onDisconnected);
        connect(socket, &QLocalSocket::readyRead, this, &DiscordRichPresence::onReadyRead);



        const QString base = QStringLiteral("discord-ipc-%1").arg(i);
#ifdef Q_OS_WIN
        const QString winName = QStringLiteral("\\\\.\\pipe\\%1").arg(base);
        socket->connectToServer(winName);
        bool ok = socket->waitForConnected(100);
        if (!ok) {
            socket->abort();
            socket->connectToServer(base);
            ok = socket->waitForConnected(100);
        }
#else
        socket->connectToServer(base);
        const bool ok = socket->waitForConnected(100);
#endif
        if (ok && socket->state() == QLocalSocket::ConnectedState) {

            return true;
        }
        m_socket = nullptr;
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
    qInfo() << "Discord RPC: no Discord IPC pipe available (is Discord running?)";
    return false;
}

void DiscordRichPresence::onConnected() {
    qInfo() << "Discord RPC connected";
    sendHandshake();
}

void DiscordRichPresence::onDisconnected() {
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

            // ACTIVITY_JOIN / ACTIVITY_JOIN_REQUEST are only dispatched to
            // clients that subscribed to them.
            sendSubscribe(QStringLiteral("ACTIVITY_JOIN"));
            sendSubscribe(QStringLiteral("ACTIVITY_JOIN_REQUEST"));

            if (!m_lastDetails.isEmpty())
                sendActivity(true, m_lastDetails, m_lastState, m_lastAlbum,
                             m_lastStartedEpochSec, m_lastArtworkUrl);
        } else if (frame.value(QStringLiteral("evt")) == QStringLiteral("ACTIVITY_JOIN")
                   || frame.value(QStringLiteral("evt")) == QStringLiteral("GAME_JOIN")
                   || frame.value(QStringLiteral("evt")) == QStringLiteral("JOIN_GAME")
                   || frame.value(QStringLiteral("cmd")) == QStringLiteral("ACTIVITY_JOIN")
                   || frame.value(QStringLiteral("cmd")) == QStringLiteral("JOIN_GAME")) {
            const QString secret = frame.value(QStringLiteral("data"))
                                       .toObject()
                                       .value(QStringLiteral("secret"))
                                       .toString();
            qInfo() << "Discord Listen Along: join game received";
            if (!secret.isEmpty())
                emit joinGameReceived(secret);
        } else if (frame.value(QStringLiteral("evt")) == QStringLiteral("ACTIVITY_JOIN_REQUEST")
                   || frame.value(QStringLiteral("evt")) == QStringLiteral("JOIN_REQUEST")) {
            const QJsonObject user = frame.value(QStringLiteral("data"))
                                           .toObject()
                                           .value(QStringLiteral("user"))
                                           .toObject();
            const QString username = user.value(QStringLiteral("username")).toString();
            const QString userId = user.value(QStringLiteral("id")).toString();
            qInfo() << "Discord Listen Along: join request from" << username;
            emit joinRequestReceived(username);
            if (listenAlongEnabled()) {
                if (m_listenerCount < 9)
                    ++m_listenerCount;
                sendJoinRequestResponse(userId, true);
                if (!m_lastDetails.isEmpty())
                    sendActivity(true, m_lastDetails, m_lastState, m_lastAlbum,
                                 m_lastStartedEpochSec, m_lastArtworkUrl);
            }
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
    m_joinToken.clear();
    m_tokenTrackKey.clear();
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
        // Wire equivalent of the discordpp::Activity example
        // (SetType(Playing) / SetDetails / SetState / SetParty / SetSecrets),
        // published for the track shown in the bottom player bar. The
        // Social SDK itself needs a Dev-Portal download plus a per-user
        // OAuth sign-in, so the same activity is sent over the local IPC
        // transport Discord already accepts from this app.
        QJsonObject activity;
        activity["type"] = 0; // ActivityTypes::Playing
        activity["name"] = QStringLiteral("Moodify");
        activity["details"] = title.isEmpty() ? QStringLiteral("Unknown title") : title;
        activity["state"] = artist.isEmpty() ? QStringLiteral("Unknown artist") : artist;
        QJsonObject assets;
        if (artworkUrl.startsWith(QStringLiteral("http://"))
            || artworkUrl.startsWith(QStringLiteral("https://")))
            assets["large_image"] = artworkUrl;
        if (!album.isEmpty())
            assets["large_text"] = album;
        if (!assets.isEmpty())
            activity["assets"] = assets;
        QJsonObject timestamps;
        timestamps["start"] = double(startedEpochSec);
        activity["timestamps"] = timestamps;
        if (listenAlongEnabled()) {
            const QString trackKey = title + QLatin1Char('|') + artist;
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            if (m_joinToken.isEmpty() || trackKey != m_tokenTrackKey
                || nowMs - m_lastTokenMs >= 5000) {
                m_joinToken = buildJoinToken(title, artist, startedEpochSec,
                                             m_lastDurationSec);
                m_tokenTrackKey = trackKey;
                m_lastTokenMs = nowMs;
            }
            if (!m_joinToken.isEmpty() && !m_partyId.isEmpty()) {
                QJsonObject party;
                party["id"] = m_partyId;
                party["size"] = QJsonArray{1 + m_listenerCount, 10};
                party["privacy"] = 1; // ActivityPartyPrivacy::Public
                activity["party"] = party;
                QJsonObject secrets;
                secrets["join"] = m_joinToken;
                activity["secrets"] = secrets;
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

