#pragma once

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QTimer;

namespace moodify {

class PlayerController;
class TogetherClient;

// Together listening sessions over the shared relay protocol (the
// same one the Android client uses). The host is the playback
// authority: it broadcasts RoomState (queue, position, play state)
// and applies guest control/add-track requests. Guests follow the
// host's RoomState. Host approvals, kick/ban and host transfer are
// forwarded to the server, which enforces them.
class TogetherSession : public QObject
{
    Q_OBJECT
public:
    enum class Role { None, Host, Guest };
    Q_ENUM(Role)

    explicit TogetherSession(QNetworkAccessManager *network, QObject *parent = nullptr);

    Role role() const { return m_role; }
    bool isActive() const { return m_role != Role::None; }
    bool isPendingApproval() const { return m_pendingApproval; }
    QString sessionCode() const { return m_code; }
    QString sessionId() const { return m_sessionId; }
    QString statusText() const { return m_status; }
    QJsonArray participants() const { return m_participants; }
    QString serverBaseUrl() const;
    QString displayName() const;

    void setServerBaseUrl(const QString &url);
    void setDisplayName(const QString &name);

    void createSession(bool allowGuestsToAddTracks, bool allowGuestsToControlPlayback,
                       bool requireHostApprovalToJoin);
    void joinWithCode(const QString &code);
    void leave();
    void approveParticipant(const QString &participantId, bool approved);
    void kickParticipant(const QString &participantId);
    void banParticipant(const QString &participantId);

signals:
    void stateChanged();
    void errorOccurred(const QString &message);

private:
    void setStatus(const QString &status);
    void connectSocket(const QString &wsUrl, const QString &sessionKey);
    void onWelcome(const QJsonObject &message);
    void onRoomState(const QJsonObject &state);
    void onControlRequest(const QJsonObject &message);
    void onAddTrackRequest(const QJsonObject &message);
    bool isKnownApprovedSender(const QJsonObject &message) const;
    void scheduleBroadcast();
    void broadcastNow();
    QJsonObject buildRoomState() const;
    void applyRoomState(const QJsonObject &state);
    void upsertParticipant(const QJsonObject &participant);
    void removeParticipant(const QString &participantId);
    QString clientId() const { return m_clientId; }

    TogetherClient *m_client = nullptr;
    PlayerController *m_player = nullptr;
    QTimer *m_broadcastTimer = nullptr;
    QTimer *m_positionTimer = nullptr;
    QElapsedTimer m_clock;
    Role m_role = Role::None;
    bool m_pendingApproval = false;
    bool m_applyingRoomState = false;
    QString m_sessionId;
    QString m_code;
    QString m_hostKey;
    QString m_guestKey;
    QString m_selfParticipantId;
    QString m_clientId;
    QString m_status;
    QString m_lastSignature;
    QJsonArray m_participants;
    bool m_allowGuestsToAddTracks = true;
    bool m_allowGuestsToControlPlayback = false;
    bool m_requireHostApprovalToJoin = false;
};

} // namespace moodify
