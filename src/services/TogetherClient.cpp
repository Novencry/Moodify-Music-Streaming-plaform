#include "TogetherClient.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

#ifdef MOODIFY_TOGETHER_WS
#include <QWebSocket>
#endif

namespace moodify {
namespace {

QString errorText(const QJsonObject &body, const QString &fallback)
{
    const QString error = body.value(QStringLiteral("error")).toString().trimmed();
    return error.isEmpty() ? fallback : error;
}

} // namespace

TogetherClient::TogetherClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent)
    , m_network(network)
{
    m_clock.start();
    m_heartbeat = new QTimer(this);
    m_heartbeat->setInterval(20'000);
    connect(m_heartbeat, &QTimer::timeout, this, [this] {
        if (!isSocketConnected())
            return;
        QJsonObject ping;
        ping.insert(QStringLiteral("type"), QStringLiteral("heartbeat_ping"));
        ping.insert(QStringLiteral("sessionId"), m_sessionId);
        ping.insert(QStringLiteral("pingId"), ++m_pingId);
        ping.insert(QStringLiteral("clientElapsedRealtimeMs"), m_clock.elapsed());
        sendMessage(ping);
    });
}

bool TogetherClient::webSocketModuleAvailable()
{
#ifdef MOODIFY_TOGETHER_WS
    return true;
#else
    return false;
#endif
}

void TogetherClient::setServerBaseUrl(const QString &url)
{
    m_baseUrl = url.trimmed();
    while (m_baseUrl.endsWith(QLatin1Char('/')))
        m_baseUrl.chop(1);
}

void TogetherClient::setBearerToken(const QString &token)
{
    m_token = token.trimmed();
}

QString TogetherClient::v1Url(const QString &path) const
{
    QString base = m_baseUrl;
    if (!base.endsWith(QStringLiteral("/v1")))
        base += QStringLiteral("/v1");
    return base + path;
}

QJsonObject TogetherClient::helloMessage() const
{
    QJsonObject hello;
    hello.insert(QStringLiteral("type"), QStringLiteral("client_hello"));
    hello.insert(QStringLiteral("protocolVersion"), 1);
    hello.insert(QStringLiteral("sessionId"), m_sessionId);
    hello.insert(QStringLiteral("sessionKey"), m_sessionKey);
    hello.insert(QStringLiteral("clientId"), m_clientId);
    hello.insert(QStringLiteral("displayName"), m_displayName);
    return hello;
}

void TogetherClient::postJson(const QString &path, const QJsonObject &body, const QString &bearer,
                              JsonHandler handler)
{
    if (!m_network || m_baseUrl.isEmpty()) {
        emit requestFailed(tr("Together server URL is not set"));
        return;
    }
    QNetworkRequest request{QUrl{v1Url(path)}};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const QString token = bearer.isEmpty() ? m_token : bearer;
    if (!token.isEmpty())
        request.setRawHeader("Authorization", ("Bearer " + token).toUtf8());
    const QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QNetworkReply *reply = m_network->post(request, payload);
    connect(reply, &QNetworkReply::finished, this, [this, reply, handler] {
        onRequestFinished(reply, handler);
    });
}

void TogetherClient::onRequestFinished(QNetworkReply *reply, JsonHandler handler)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = reply->readAll();
    reply->deleteLater();

    QJsonObject body;
    if (!data.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(data);
        if (doc.isObject())
            body = doc.object();
    }

    if (status < 200 || status >= 300) {
        const QString fallback = status == 404 ? tr("Session not found")
                                 : status == 401 ? tr("Together server rejected the token")
                                                 : tr("Together server error (%1)").arg(status);
        emit requestFailed(errorText(body, fallback));
        return;
    }
    (this->*handler)(body);
}

void TogetherClient::createSession(const QString &hostDisplayName, const QJsonObject &settings)
{
    QJsonObject body;
    body.insert(QStringLiteral("hostDisplayName"), hostDisplayName);
    body.insert(QStringLiteral("settings"), settings);
    postJson(QStringLiteral("/together/sessions"), body, {},
             &TogetherClient::sessionCreated);
}

void TogetherClient::resolveCode(const QString &code)
{
    QJsonObject body;
    body.insert(QStringLiteral("code"), code.trimmed().toUpper());
    postJson(QStringLiteral("/together/sessions/resolve"), body, {},
             &TogetherClient::sessionResolved);
}

void TogetherClient::endSession(const QString &sessionId, const QString &hostKey)
{
    if (!m_network || m_baseUrl.isEmpty())
        return;
    QNetworkRequest request{QUrl{v1Url(QStringLiteral("/together/sessions/%1/end").arg(sessionId))}};
    request.setRawHeader("Authorization", ("Bearer " + hostKey).toUtf8());
    QNetworkReply *reply = m_network->post(request, QByteArray());
    connect(reply, &QNetworkReply::finished, this, [reply] { reply->deleteLater(); });
}

void TogetherClient::connectToRoom(const QString &wsUrl, const QString &sessionId,
                                   const QString &sessionKey, const QString &clientId,
                                   const QString &displayName)
{
#ifdef MOODIFY_TOGETHER_WS
    disconnectFromRoom();
    m_sessionId = sessionId;
    m_sessionKey = sessionKey;
    m_clientId = clientId;
    m_displayName = displayName;

    if (!m_socket) {
        m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
        connect(m_socket, &QWebSocket::connected, this, [this] {
        m_heartbeat->start();
        sendMessage(helloMessage());
        emit socketConnected();
    });
    connect(m_socket, &QWebSocket::disconnected, this, [this] {
        m_heartbeat->stop();
        emit socketDisconnected();
    });
    connect(m_socket, &QWebSocket::textMessageReceived, this,
            [this](const QString &text) {
                QJsonParseError parseError;
                const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &parseError);
                if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                    emit socketError(tr("Together server sent an unreadable message"));
                    return;
                }
                emit messageReceived(doc.object());
            });
    connect(m_socket, QOverload<QAbstractSocket::SocketError>::of(&QWebSocket::errorOccurred),
            this, [this](QAbstractSocket::SocketError) {
                emit socketError(m_socket ? m_socket->errorString() : tr("Together connection failed"));
            });
    }

    QNetworkRequest request{QUrl{wsUrl}};
    if (!m_token.isEmpty())
        request.setRawHeader("Authorization", ("Bearer " + m_token).toUtf8());
    m_socket->open(request);
#else
    Q_UNUSED(wsUrl);
    Q_UNUSED(sessionId);
    Q_UNUSED(sessionKey);
    Q_UNUSED(clientId);
    Q_UNUSED(displayName);
    emit socketError(tr("This build has no WebSocket support (Qt WebSockets module missing)"));
#endif
}

void TogetherClient::disconnectFromRoom()
{
    m_heartbeat->stop();
#ifdef MOODIFY_TOGETHER_WS
    if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState)
        m_socket->close();
#endif
}

bool TogetherClient::isSocketConnected() const
{
#ifdef MOODIFY_TOGETHER_WS
    return m_socket && m_socket->state() == QAbstractSocket::ConnectedState;
#else
    return false;
#endif
}

void TogetherClient::sendMessage(const QJsonObject &message)
{
#ifdef MOODIFY_TOGETHER_WS
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState)
        m_socket->sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
#else
    Q_UNUSED(message);
#endif
}

} // namespace moodify
