#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
class QWebSocket;

namespace moodify {

// Transport for Together listening rooms: the REST session endpoints
// (create / resolve / end) plus the room WebSocket. The wire protocol
// is shared with the Android client; TogetherSession implements the
// playback-sync policy that rides on top of this transport.
class TogetherClient : public QObject
{
    Q_OBJECT
public:
    explicit TogetherClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    void setServerBaseUrl(const QString &url);
    void setBearerToken(const QString &token);
    QString serverBaseUrl() const { return m_baseUrl; }

    // True when this build linked QtWebSockets (see CMakeLists); the
    // REST calls work either way, the room socket does not.
    static bool webSocketModuleAvailable();

    void createSession(const QString &hostDisplayName, const QJsonObject &settings);
    void resolveCode(const QString &code);
    void endSession(const QString &sessionId, const QString &hostKey);

    void connectToRoom(const QString &wsUrl, const QString &sessionId, const QString &sessionKey,
                       const QString &clientId, const QString &displayName);
    void disconnectFromRoom();
    bool isSocketConnected() const;
    void sendMessage(const QJsonObject &message);

signals:
    void sessionCreated(const QJsonObject &response);
    void sessionResolved(const QJsonObject &response);
    void requestFailed(const QString &error);
    void socketConnected();
    void socketDisconnected();
    void socketError(const QString &error);
    void messageReceived(const QJsonObject &message);

private:
    using JsonHandler = void (TogetherClient::*)(const QJsonObject &);
    void postJson(const QString &path, const QJsonObject &body, const QString &bearer,
                  JsonHandler handler);
    void onRequestFinished(QNetworkReply *reply, JsonHandler handler);
    QJsonObject helloMessage() const;
    QString v1Url(const QString &path) const;

    QNetworkAccessManager *m_network = nullptr;
    QWebSocket *m_socket = nullptr;
    QTimer *m_heartbeat = nullptr;
    QElapsedTimer m_clock;
    QString m_baseUrl;
    QString m_token;
    QString m_sessionId;
    QString m_sessionKey;
    QString m_clientId;
    QString m_displayName;
    qint64 m_pingId = 0;
};

} // namespace moodify
