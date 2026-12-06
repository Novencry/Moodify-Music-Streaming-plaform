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

    void setListenAlongEnabled(bool enabled);
    bool listenAlongEnabled() const;

    void updateTrack(const QString &title, const QString &artist, const QString &album,
                     qint64 startedEpochSec, const QString &artworkUrl = {},
                     int durationSec = 0);
    void clear();

signals:
    void joinGameReceived(const QString &secret);
    void joinRequestReceived(const QString &username);

private slots:
    void onConnected();
    void onDisconnected();
    void onReadyRead();

private:
    bool connectIpc(bool force = false);
    void sendFrame(int opcode, const QJsonObject &payload);
    void sendHandshake();
    void sendSubscribe(const QString &eventName);
    void sendActivity(bool active, const QString &title, const QString &artist,
                      const QString &album, qint64 startedEpochSec,
                      const QString &artworkUrl = {});
    void sendActivityNow(bool active, const QString &title, const QString &artist,
                         const QString &album, qint64 startedEpochSec,
                         const QString &artworkUrl);
    QString buildJoinToken(const QString &title, const QString &artist,
                           qint64 startedEpochSec, int durationSec);
    void sendJoinRequestResponse(const QString &userId, bool accept);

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
    qint64 m_lastConnectAttemptMs = 0;
    QString m_partyId;
    QTimer *m_activityRateTimer = nullptr;
    bool m_activityDirty = false;
    qint64 m_lastActivitySentMs = 0;
    QString m_joinToken;
    QString m_tokenTrackKey;
    qint64 m_lastTokenMs = 0;
    int m_listenerCount = 0;
};

} // namespace moodify

