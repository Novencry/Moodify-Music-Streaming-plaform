#include "ScrobbleClient.h"

#include "SecureTokenStore.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QUrl>

namespace moodify {
namespace {
const QString kApiBase = QStringLiteral("https://api.listenbrainz.org/1");
} // namespace

ScrobbleClient::ScrobbleClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_net(network)
{
    const QSettings settings;
    m_enabled = settings.value(QStringLiteral("moodify/scrobble/enabled"), false).toBool();
    m_token = SecureTokenStore::readSecret(QStringLiteral("moodify/scrobble/listenbrainzToken"));
}

void ScrobbleClient::setEnabled(bool enabled)
{
    m_enabled = enabled;
    QSettings().setValue(QStringLiteral("moodify/scrobble/enabled"), enabled);
}

void ScrobbleClient::setToken(const QString &token)
{
    m_token = token.trimmed();
    SecureTokenStore::writeSecret(QStringLiteral("moodify/scrobble/listenbrainzToken"), m_token);
}

void ScrobbleClient::submitListen(const Track &track, qint64 listenedAtSecs)
{
    if (!m_enabled || m_token.isEmpty() || !m_net || track.title.trimmed().isEmpty())
        return;
    if (m_reply) {
        QNetworkReply *old = m_reply;
        m_reply = nullptr;
        old->abort();
        old->deleteLater();
    }

    QJsonObject metadata;
    metadata.insert(QStringLiteral("track_name"), track.title);
    metadata.insert(QStringLiteral("artist_name"),
                    track.artist.isEmpty() ? QStringLiteral("Unknown Artist") : track.artist);
    if (!track.album.isEmpty())
        metadata.insert(QStringLiteral("release_name"), track.album);

    QJsonObject listen;
    listen.insert(QStringLiteral("listened_at"),
                  listenedAtSecs > 0 ? listenedAtSecs : QDateTime::currentSecsSinceEpoch());
    listen.insert(QStringLiteral("track_metadata"), metadata);

    QJsonObject root;
    root.insert(QStringLiteral("listen_type"), QStringLiteral("single"));
    root.insert(QStringLiteral("payload"), QJsonArray{listen});

    QNetworkRequest request(QUrl(kApiBase + QStringLiteral("/submit-listens")));
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/json"));
    request.setRawHeader("Authorization",
                         QStringLiteral("Token %1").arg(m_token).toUtf8());
    request.setTransferTimeout(12000);

    QNetworkReply *reply =
        m_net->post(request, QJsonDocument(root).toJson(QJsonDocument::Compact));
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (m_reply == reply)
            m_reply = nullptr;
        if (reply->error() != QNetworkReply::NoError)
            emit submitFailed(reply->errorString());
    });
}

bool ScrobbleClient::tokenAccepted(const QByteArray &reply, QString *userName)
{
    const QJsonObject root = QJsonDocument::fromJson(reply).object();
    *userName = root.value(QStringLiteral("user_name")).toString();
    return root.value(QStringLiteral("valid")).toBool();
}

void ScrobbleClient::validateToken()
{
    if (!m_net || m_token.isEmpty())
        return;
    QNetworkRequest request(QUrl(kApiBase + QStringLiteral("/validate-token")));
    request.setRawHeader("Authorization",
                         QStringLiteral("Token %1").arg(m_token).toUtf8());
    request.setTransferTimeout(12000);
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError && status != 401) {
            emit tokenCheckFailed();
            return;
        }
        QString userName;
        const bool valid = tokenAccepted(body, &userName);
        emit tokenValid(valid, userName);
    });
}

} // namespace moodify
