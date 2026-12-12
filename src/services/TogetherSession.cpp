#include "TogetherSession.h"

#include "PlayerController.h"
#include "TogetherClient.h"
#include "Track.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QUuid>

namespace moodify {
namespace {

// Deployed Together relay (see server/together-worker in the Android
// repo). Overridable in Settings -> Together via QSettings.
const QString kDefaultServerUrl =
    QStringLiteral("https://moodify-together.denzellrosales.workers.dev");
const QString kDefaultToken = QStringLiteral("moodify-together");

QString settingsServerUrl()
{
    const QString url =
        QSettings().value(QStringLiteral("moodify/together/serverUrl")).toString().trimmed();
    return url.isEmpty() ? kDefaultServerUrl : url;
}

QString settingsDisplayName()
{
    const QString name =
        QSettings().value(QStringLiteral("moodify/together/displayName")).toString().trimmed();
    return name.isEmpty() ? QStringLiteral("Moodify PC") : name;
}

QString settingsToken()
{
    const QString token =
        QSettings().value(QStringLiteral("moodify/together/token")).toString().trimmed();
    return token.isEmpty() ? kDefaultToken : token;
}

QString httpArtworkUrl(const QString &candidate)
{
    const QUrl url(candidate.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty())
        return {};
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return {};
    return url.toString();
}

Track trackFromTogether(const QJsonObject &object)
{
    Track track;
    track.source = TrackSource::YouTube;
    track.id = object.value(QStringLiteral("id")).toString();
    track.title = object.value(QStringLiteral("title")).toString();
    const QJsonArray artists = object.value(QStringLiteral("artists")).toArray();
    QStringList names;
    for (const QJsonValue &artist : artists)
        names.append(artist.toString());
    track.artist = names.join(QStringLiteral(", "));
    track.durationSec = object.value(QStringLiteral("durationSec")).toInt();
    track.artworkUrl = httpArtworkUrl(object.value(QStringLiteral("thumbnailUrl")).toString());
    ensureDisplayData(track);
    return track;
}

QJsonObject trackToTogether(const Track &track)
{
    QJsonObject object;
    object.insert(QStringLiteral("id"), track.id);
    object.insert(QStringLiteral("title"), track.title);
    object.insert(QStringLiteral("artists"), QJsonArray{track.artist});
    object.insert(QStringLiteral("durationSec"), track.durationSec);
    object.insert(QStringLiteral("thumbnailUrl"), track.artworkUrl);
    return object;
}

} // namespace

TogetherSession::TogetherSession(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent)
    , m_client(new TogetherClient(network, this))
    , m_player(PlayerController::instance())
    , m_clientId(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    m_clock.start();
    m_client->setServerBaseUrl(settingsServerUrl());
    m_client->setBearerToken(settingsToken());

    m_broadcastTimer = new QTimer(this);
    m_broadcastTimer->setSingleShot(true);
    m_broadcastTimer->setInterval(250);
    connect(m_broadcastTimer, &QTimer::timeout, this, [this] { broadcastNow(); });

    m_positionTimer = new QTimer(this);
    m_positionTimer->setInterval(2'000);
    connect(m_positionTimer, &QTimer::timeout, this, [this] {
        if (m_role == Role::Host && m_player->isPlaying())
            broadcastNow();
    });

    connect(m_client, &TogetherClient::sessionCreated, this, [this](const QJsonObject &body) {
        m_sessionId = body.value(QStringLiteral("sessionId")).toString();
        m_code = body.value(QStringLiteral("code")).toString();
        m_hostKey = body.value(QStringLiteral("hostKey")).toString();
        m_guestKey = body.value(QStringLiteral("guestKey")).toString();
        const QString wsUrl = body.value(QStringLiteral("wsUrl")).toString();
        setStatus(tr("Session %1 created — waiting for the host connection").arg(m_code));
        emit stateChanged();
        connectSocket(wsUrl, m_hostKey);
    });
    connect(m_client, &TogetherClient::sessionResolved, this, [this](const QJsonObject &body) {
        m_sessionId = body.value(QStringLiteral("sessionId")).toString();
        m_guestKey = body.value(QStringLiteral("guestKey")).toString();
        const QString wsUrl = body.value(QStringLiteral("wsUrl")).toString();
        setStatus(tr("Connecting…"));
        connectSocket(wsUrl, m_guestKey);
    });
    connect(m_client, &TogetherClient::requestFailed, this,
            [this](const QString &error) {
                if (m_sessionId.isEmpty()) {
                    m_role = Role::None;
                    emit stateChanged();
                }
                emit errorOccurred(error);
            });
    connect(m_client, &TogetherClient::socketError, this,
            [this](const QString &error) { emit errorOccurred(error); });
    connect(m_client, &TogetherClient::socketDisconnected, this, [this] {
        if (isActive()) {
            m_positionTimer->stop();
            setStatus(tr("Disconnected from the Together server"));
            emit stateChanged();
        }
    });
    connect(m_client, &TogetherClient::messageReceived, this, [this](const QJsonObject &message) {
        const QString type = message.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("server_welcome")) {
            onWelcome(message);
        } else if (type == QLatin1String("room_state")) {
            onRoomState(message.value(QStringLiteral("state")).toObject());
        } else if (type == QLatin1String("control_request")) {
            onControlRequest(message);
        } else if (type == QLatin1String("add_track_request")) {
            onAddTrackRequest(message);
        } else if (type == QLatin1String("join_request")) {
            upsertParticipant(message.value(QStringLiteral("participant")).toObject());
            emit stateChanged();
        } else if (type == QLatin1String("participant_joined")) {
            upsertParticipant(message.value(QStringLiteral("participant")).toObject());
            emit stateChanged();
        } else if (type == QLatin1String("participant_left")) {
            removeParticipant(message.value(QStringLiteral("participantId")).toString());
            emit stateChanged();
        } else if (type == QLatin1String("join_decision")) {
            const bool approved = message.value(QStringLiteral("approved")).toBool();
            if (m_role == Role::Guest) {
                m_pendingApproval = !approved;
                if (approved) {
                    setStatus(tr("Join approved — following the host"));
                } else {
                    emit errorOccurred(tr("The host rejected this join request"));
                    leave();
                }
                emit stateChanged();
            }
        } else if (type == QLatin1String("host_transferred")) {
            setStatus(tr("Host changed"));
            emit stateChanged();
        } else if (type == QLatin1String("server_error")) {
            emit errorOccurred(message.value(QStringLiteral("message")).toString());
        }
    });

    // Host-side broadcast triggers. Guest-side these are ignored by
    // the role checks in broadcastNow().
    connect(m_player, &PlayerController::trackChanged, this,
            [this](const Track &) { scheduleBroadcast(); });
    connect(m_player, &PlayerController::playbackStateChanged, this,
            [this](bool) { scheduleBroadcast(); });
    connect(m_player, &PlayerController::queueChanged, this,
            [this] { scheduleBroadcast(); });
    connect(m_player, &PlayerController::shuffleChanged, this,
            [this](bool) { scheduleBroadcast(); });
    connect(m_player, &PlayerController::repeatChanged, this,
            [this](int) { scheduleBroadcast(); });
}

QString TogetherSession::serverBaseUrl() const
{
    return m_client->serverBaseUrl();
}

QString TogetherSession::displayName() const
{
    return settingsDisplayName();
}

void TogetherSession::setServerBaseUrl(const QString &url)
{
    const QString trimmed = url.trimmed();
    m_client->setServerBaseUrl(trimmed);
    QSettings().setValue(QStringLiteral("moodify/together/serverUrl"), trimmed);
}

void TogetherSession::setDisplayName(const QString &name)
{
    QSettings().setValue(QStringLiteral("moodify/together/displayName"), name.trimmed());
}

void TogetherSession::setStatus(const QString &status)
{
    m_status = status;
    emit stateChanged();
}

void TogetherSession::createSession(bool allowGuestsToAddTracks, bool allowGuestsToControlPlayback,
                                    bool requireHostApprovalToJoin)
{
    if (isActive())
        leave();
    m_allowGuestsToAddTracks = allowGuestsToAddTracks;
    m_allowGuestsToControlPlayback = allowGuestsToControlPlayback;
    m_requireHostApprovalToJoin = requireHostApprovalToJoin;
    m_role = Role::Host;

    QJsonObject settings;
    settings.insert(QStringLiteral("allowGuestsToAddTracks"), allowGuestsToAddTracks);
    settings.insert(QStringLiteral("allowGuestsToControlPlayback"), allowGuestsToControlPlayback);
    settings.insert(QStringLiteral("requireHostApprovalToJoin"), requireHostApprovalToJoin);
    setStatus(tr("Creating session…"));
    m_client->createSession(displayName(), settings);
}

void TogetherSession::joinWithCode(const QString &code)
{
    if (isActive())
        leave();
    m_role = Role::Guest;
    setStatus(tr("Looking up code %1…").arg(code.trimmed().toUpper()));
    m_client->resolveCode(code);
}

void TogetherSession::connectSocket(const QString &wsUrl, const QString &sessionKey)
{
    m_client->connectToRoom(wsUrl, m_sessionId, sessionKey, m_clientId, displayName());
}

void TogetherSession::leave()
{
    if (m_role == Role::Host && !m_hostKey.isEmpty())
        m_client->endSession(m_sessionId, m_hostKey);
    QJsonObject leaveMessage;
    leaveMessage.insert(QStringLiteral("type"), QStringLiteral("client_leave"));
    leaveMessage.insert(QStringLiteral("sessionId"), m_sessionId);
    leaveMessage.insert(QStringLiteral("participantId"), m_selfParticipantId);
    m_client->sendMessage(leaveMessage);
    m_client->disconnectFromRoom();

    m_role = Role::None;
    m_pendingApproval = false;
    m_sessionId.clear();
    m_code.clear();
    m_hostKey.clear();
    m_guestKey.clear();
    m_selfParticipantId.clear();
    m_lastSignature.clear();
    m_participants = QJsonArray{};
    m_positionTimer->stop();
    setStatus(tr("Not connected"));
    emit stateChanged();
}

void TogetherSession::approveParticipant(const QString &participantId, bool approved)
{
    QJsonObject message;
    message.insert(QStringLiteral("type"), QStringLiteral("join_decision"));
    message.insert(QStringLiteral("sessionId"), m_sessionId);
    message.insert(QStringLiteral("participantId"), participantId);
    message.insert(QStringLiteral("approved"), approved);
    m_client->sendMessage(message);

    if (!approved)
        return;
    for (int i = 0; i < m_participants.size(); ++i) {
        QJsonObject participant = m_participants[i].toObject();
        if (participant.value(QStringLiteral("id")).toString() == participantId) {
            participant.insert(QStringLiteral("isPending"), false);
            m_participants.replace(i, participant);
            emit stateChanged();
            return;
        }
    }
}

void TogetherSession::kickParticipant(const QString &participantId)
{
    QJsonObject message;
    message.insert(QStringLiteral("type"), QStringLiteral("kick"));
    message.insert(QStringLiteral("sessionId"), m_sessionId);
    message.insert(QStringLiteral("participantId"), participantId);
    m_client->sendMessage(message);
}

void TogetherSession::banParticipant(const QString &participantId)
{
    QJsonObject message;
    message.insert(QStringLiteral("type"), QStringLiteral("ban"));
    message.insert(QStringLiteral("sessionId"), m_sessionId);
    message.insert(QStringLiteral("participantId"), participantId);
    m_client->sendMessage(message);
}

void TogetherSession::onWelcome(const QJsonObject &message)
{
    m_selfParticipantId = message.value(QStringLiteral("participantId")).toString();
    const QString role = message.value(QStringLiteral("role")).toString();
    m_pendingApproval = message.value(QStringLiteral("isPending")).toBool();
    if (role == QLatin1String("HOST")) {
        m_role = Role::Host;
        setStatus(tr("Hosting session %1 — share the code to invite").arg(m_code));
        m_positionTimer->start();
        scheduleBroadcast();
    } else {
        m_role = Role::Guest;
        setStatus(m_pendingApproval ? tr("Waiting for the host to approve…")
                                    : tr("Connected — following the host"));
    }
    emit stateChanged();
}

void TogetherSession::scheduleBroadcast()
{
    if (m_role != Role::Host)
        return;
    m_broadcastTimer->start();
}

void TogetherSession::broadcastNow()
{
    if (m_role != Role::Host || !m_client->isSocketConnected())
        return;
    QJsonObject message;
    message.insert(QStringLiteral("type"), QStringLiteral("room_state"));
    message.insert(QStringLiteral("state"), buildRoomState());
    m_client->sendMessage(message);
}

QJsonObject TogetherSession::buildRoomState() const
{
    QJsonArray queue;
    QStringList ids;
    for (const Track &track : m_player->queue()) {
        if (track.id.isEmpty())
            continue;
        queue.append(trackToTogether(track));
        ids.append(track.id);
    }

    QJsonObject settings;
    settings.insert(QStringLiteral("allowGuestsToAddTracks"), m_allowGuestsToAddTracks);
    settings.insert(QStringLiteral("allowGuestsToControlPlayback"),
                    m_allowGuestsToControlPlayback);
    settings.insert(QStringLiteral("requireHostApprovalToJoin"), m_requireHostApprovalToJoin);

    QJsonObject state;
    state.insert(QStringLiteral("sessionId"), m_sessionId);
    state.insert(QStringLiteral("hostId"), m_selfParticipantId);
    state.insert(QStringLiteral("participants"), m_participants);
    state.insert(QStringLiteral("settings"), settings);
    state.insert(QStringLiteral("queue"), queue);
    state.insert(QStringLiteral("queueHash"),
                 QString::number(qHash(ids.join(QLatin1Char('|'))), 16));
    state.insert(QStringLiteral("currentIndex"), m_player->currentIndex());
    state.insert(QStringLiteral("isPlaying"), m_player->isPlaying());
    state.insert(QStringLiteral("positionMs"), m_player->positionMilliseconds());
    state.insert(QStringLiteral("repeatMode"), static_cast<int>(m_player->repeatMode()));
    state.insert(QStringLiteral("shuffleEnabled"), m_player->shuffleEnabled());
    state.insert(QStringLiteral("sentAtElapsedRealtimeMs"), m_clock.elapsed());
    return state;
}

void TogetherSession::onRoomState(const QJsonObject &state)
{
    if (state.isEmpty())
        return;
    if (state.value(QStringLiteral("participants")).isArray())
        m_participants = state.value(QStringLiteral("participants")).toArray();
    if (m_role == Role::Guest && !m_pendingApproval)
        applyRoomState(state);
    emit stateChanged();
}

void TogetherSession::applyRoomState(const QJsonObject &state)
{
    if (m_applyingRoomState)
        return;
    m_applyingRoomState = true;

    const QJsonArray queueJson = state.value(QStringLiteral("queue")).toArray();
    QVector<Track> tracks;
    QStringList ids;
    for (const QJsonValue &value : queueJson) {
        const Track track = trackFromTogether(value.toObject());
        if (track.id.isEmpty())
            continue;
        tracks.append(track);
        ids.append(track.id);
    }
    const int index = state.value(QStringLiteral("currentIndex")).toInt();
    const qint64 positionMs = state.value(QStringLiteral("positionMs")).toVariant().toLongLong();
    const bool playing = state.value(QStringLiteral("isPlaying")).toBool();
    const QString signature =
        ids.join(QLatin1Char('|')) + QLatin1Char('#') + QString::number(index);

    const bool sameTrack = index >= 0 && index < tracks.size() && m_player->hasTrack()
        && m_player->currentTrack().id == tracks[index].id
        && signature == m_lastSignature;

    if (!sameTrack && index >= 0 && index < tracks.size()) {
        const Track target = tracks[index];
        m_player->playTrackAtPosition(target, tracks, static_cast<int>(positionMs));
        if (!playing) {
            QTimer::singleShot(400, this, [this] {
                if (m_role == Role::Guest && m_player->isPlaying())
                    m_player->togglePlay();
            });
        }
    } else {
        if (playing != m_player->isPlaying())
            m_player->togglePlay();
        const qint64 drift = positionMs - m_player->positionMilliseconds();
        if (drift > 3'000 || drift < -3'000)
            m_player->seekTo(static_cast<int>(positionMs / 1000));
    }

    const int repeat = state.value(QStringLiteral("repeatMode")).toInt();
    for (int i = 0; i < 3 && static_cast<int>(m_player->repeatMode()) != repeat; ++i)
        m_player->cycleRepeat();
    const bool shuffle = state.value(QStringLiteral("shuffleEnabled")).toBool();
    if (m_player->shuffleEnabled() != shuffle)
        m_player->toggleShuffle();

    m_lastSignature = signature;
    m_applyingRoomState = false;
}

bool TogetherSession::isKnownApprovedSender(const QJsonObject &message) const
{
    const QString senderId = message.value(QStringLiteral("participantId")).toString();
    // Without a sender id the pending state cannot be checked; the relay
    // protocol (Android repo) does not guarantee the field.
    if (senderId.isEmpty())
        return !m_requireHostApprovalToJoin;
    for (const QJsonValue &value : m_participants) {
        const QJsonObject participant = value.toObject();
        if (participant.value(QStringLiteral("id")).toString() != senderId)
            continue;
        return !(m_requireHostApprovalToJoin
                 && participant.value(QStringLiteral("isPending")).toBool());
    }
    // A guest who joined after the last participant list: trusted only when
    // the room lets anyone in without approval.
    return !m_requireHostApprovalToJoin;
}

void TogetherSession::onControlRequest(const QJsonObject &message)
{
    if (m_role != Role::Host || !m_allowGuestsToControlPlayback
        || !isKnownApprovedSender(message))
        return;
    const QJsonObject action = message.value(QStringLiteral("action")).toObject();
    const QString type = action.value(QStringLiteral("type")).toString();
    if (type == QLatin1String("play")) {
        if (!m_player->isPlaying())
            m_player->togglePlay();
    } else if (type == QLatin1String("pause")) {
        if (m_player->isPlaying())
            m_player->togglePlay();
    } else if (type == QLatin1String("seek_to")) {
        m_player->seekTo(static_cast<int>(action.value(QStringLiteral("positionMs"))
                                              .toVariant()
                                              .toLongLong()
                                          / 1000));
    } else if (type == QLatin1String("skip_next")) {
        m_player->next();
    } else if (type == QLatin1String("skip_previous")) {
        m_player->previous();
    } else if (type == QLatin1String("seek_to_index")) {
        const int index = action.value(QStringLiteral("index")).toInt();
        const QVector<Track> &queue = m_player->queue();
        if (index >= 0 && index < queue.size()) {
            const int positionMs =
                static_cast<int>(action.value(QStringLiteral("positionMs")).toVariant().toLongLong());
            m_player->playTrackAtPosition(queue[index], queue, positionMs);
        }
    } else if (type == QLatin1String("seek_to_track")) {
        const QString trackId = action.value(QStringLiteral("trackId")).toString();
        const QVector<Track> &queue = m_player->queue();
        for (int i = 0; i < queue.size(); ++i) {
            if (queue[i].id == trackId) {
                const int positionMs = static_cast<int>(
                    action.value(QStringLiteral("positionMs")).toVariant().toLongLong());
                m_player->playTrackAtPosition(queue[i], queue, positionMs);
                break;
            }
        }
    } else if (type == QLatin1String("set_repeat_mode")) {
        const int repeat = action.value(QStringLiteral("repeatMode")).toInt();
        for (int i = 0; i < 3 && static_cast<int>(m_player->repeatMode()) != repeat; ++i)
            m_player->cycleRepeat();
    } else if (type == QLatin1String("set_shuffle_enabled")) {
        const bool shuffle = action.value(QStringLiteral("shuffleEnabled")).toBool();
        if (m_player->shuffleEnabled() != shuffle)
            m_player->toggleShuffle();
    }
    scheduleBroadcast();
}

void TogetherSession::onAddTrackRequest(const QJsonObject &message)
{
    if (m_role != Role::Host || !m_allowGuestsToAddTracks || !isKnownApprovedSender(message))
        return;
    const Track track = trackFromTogether(message.value(QStringLiteral("track")).toObject());
    if (track.id.isEmpty())
        return;
    const QString mode = message.value(QStringLiteral("mode")).toString();
    if (mode == QLatin1String("PLAY_NEXT"))
        m_player->playNext(track);
    else
        m_player->addToQueue(track);
    scheduleBroadcast();
}

void TogetherSession::upsertParticipant(const QJsonObject &participant)
{
    const QString id = participant.value(QStringLiteral("id")).toString();
    if (id.isEmpty())
        return;
    for (int i = 0; i < m_participants.size(); ++i) {
        if (m_participants[i].toObject().value(QStringLiteral("id")).toString() == id) {
            m_participants.replace(i, participant);
            return;
        }
    }
    m_participants.append(participant);
}

void TogetherSession::removeParticipant(const QString &participantId)
{
    for (int i = 0; i < m_participants.size(); ++i) {
        if (m_participants[i].toObject().value(QStringLiteral("id")).toString() == participantId) {
            m_participants.removeAt(i);
            return;
        }
    }
}

} // namespace moodify
