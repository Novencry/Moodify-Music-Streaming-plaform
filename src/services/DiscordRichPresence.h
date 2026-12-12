#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QString>



class QLocalSocket;
class QTimer;
namespace moodify {


class DiscordRichPresence : public QObject {
    Q_OBJECT
public:
    explicit DiscordRichPresence(QObject *parent = nullptr);
    ~DiscordRichPresence() override;



    static constexpr const char *kDefaultApplicationId = "1471077862894207160";

    void setEnabled(bool enabled);
    bool isEnabled() const { return m_enabled; }
    void setApplicationId(const QString &applicationId);
    QString applicationId() const { return m_applicationId; }

    void updateTrack(const QString &title, const QString &artist, const QString &album,
                     qint64 startedEpochSec, const QString &artworkUrl = {},
                     int durationSec = 0);
    void clear();

    // Listen Along join: when non-empty, the activity carries
    // secrets.join (+ party) so friends can click Listen Along on
    // this profile to join the same Together room. Empty clears it.
    void setJoinSecret(const QString &secret, const QString &partyId = {}, int partySize = 0);
    void replyJoinRequest(const QString &userId, bool accept);

signals:
    void joinSecretReceived(const QString &secret);
    // A Discord user asked to join this profile's listening session.
    // The listener must answer with replyJoinRequest(); nothing is
    // accepted automatically.
    void joinRequested(const QString &userId, const QString &username);

private slots:
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onHandshakeTimeout();

private:
    bool connectIpc();
    void startConnectAttempt();
    void advanceConnectAttempt();
    void dropSocket();
    void scheduleReconnect(int delayMs);
    int nextBackoffMs();
    void sendFrame(int opcode, const QJsonObject &payload);
    void sendHandshake();
    void sendActivity(bool active, const QString &title, const QString &artist,
                      const QString &album, qint64 startedEpochSec,
                      const QString &artworkUrl = {});
    void sendActivityNow(bool active, const QString &title, const QString &artist,
                         const QString &album, qint64 startedEpochSec,
                         const QString &artworkUrl);
    QLocalSocket *m_socket = nullptr;
    QString m_applicationId = QString::fromLatin1(kDefaultApplicationId);
    bool m_enabled = false;
    bool m_ready = false;
    QByteArray m_receiveBuffer;
    QString m_lastDetails;
    QString m_lastState;
    QString m_lastAlbum;
    QString m_lastArtworkUrl;
    qint64 m_lastStartedEpochSec = 0;
    int m_lastDurationSec = 0;
    int m_connectAttempt = 0;
    bool m_connecting = false;
    QTimer *m_retryTimer = nullptr;
    QTimer *m_handshakeTimer = nullptr;
    int m_failures = 0;
    int m_pipeIndex = 0;
    int m_firstPipe = 0;
    bool m_loggedNoDiscord = false;
    bool m_trackActive = false;
    QTimer *m_activityRateTimer = nullptr;
    bool m_activityDirty = false;
    qint64 m_lastActivitySentMs = 0;
    QString m_joinSecret;
    QString m_partyId;
    int m_partySize = 0;
};

} // namespace moodify

