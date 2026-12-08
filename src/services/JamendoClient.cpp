#include "JamendoClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QThreadPool>
#include <QUrl>
#include <QUrlQuery>

namespace moodify {

JamendoClient::JamendoClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network)
{
}

QString JamendoClient::clientId() const
{
    return QSettings().value(QStringLiteral("moodify/jamendo/clientId")).toString().trimmed();
}

bool JamendoClient::isConfigured() const
{
    return !clientId().isEmpty();
}

void JamendoClient::cancelSearch()
{
    ++m_generation;
    if (m_currentReply) {
        // Disconnect first (see SpotifyClient::cancelSearch): the
        // aborted reply's finished lambda captures the raw pointer
        // and must not read/deleteLater it after our deletion lands.
        QNetworkReply *reply = m_currentReply;
        m_currentReply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void JamendoClient::searchTracks(const QString &query, int limit)
{
    if (query.trimmed().isEmpty()) {
        emit searchFailed(query, QStringLiteral("Empty search query."));
        return;
    }
    const QString id = clientId();
    if (id.isEmpty() || !m_network) {
        emit searchFailed(query, QStringLiteral("Jamendo Client ID not configured."));
        return;
    }

    QUrl url(QStringLiteral("https://api.jamendo.com/v3.0/tracks/"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("client_id"), id);
    params.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
    params.addQueryItem(QStringLiteral("search"), query);
    params.addQueryItem(QStringLiteral("limit"), QString::number(qBound(1, limit, 50)));
    params.addQueryItem(QStringLiteral("include"), QStringLiteral("musicinfo"));
    url.setQuery(params);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Moodify/1.0 (Windows)"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(12000);

    const quint64 generation = ++m_generation;
    if (m_currentReply) {
        // Disconnect-first supersede (see cancelSearch).
        QNetworkReply *reply = m_currentReply;
        m_currentReply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    QNetworkReply *reply = m_network->get(request);
    m_currentReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, query] {
        if (m_currentReply == reply)
            m_currentReply = nullptr;
        if (generation != m_generation) {
            reply->deleteLater();
            return;
        }
        // Snapshot off the reply before scheduling its deletion, then
        // parse on the thread pool (see SpotifyClient::searchRequest).
        const QNetworkReply::NetworkError networkError = reply->error();
        const QString errorString = reply->errorString();
        const QByteArray payload =
            networkError == QNetworkReply::NoError ? reply->readAll() : QByteArray();
        reply->deleteLater();
        if (networkError != QNetworkReply::NoError) {
            emit searchFailed(query, errorString);
            return;
        }

        QThreadPool::globalInstance()->start([this, generation, query, payload] {
            const QJsonDocument document = QJsonDocument::fromJson(payload);
            QVector<Track> tracks;
            for (const QJsonValue &value : document.object().value(QStringLiteral("results")).toArray()) {
                const QJsonObject object = value.toObject();
                Track track;
                track.source = TrackSource::YouTube;
                track.id = QStringLiteral("jamendo:%1").arg(object.value(QStringLiteral("id")).toVariant().toString());
                track.title = object.value(QStringLiteral("name")).toString().trimmed();
                track.artist = object.value(QStringLiteral("artist_name")).toString().trimmed();
                track.album = object.value(QStringLiteral("album_name")).toString().trimmed();
                track.albumId = QStringLiteral("jamendo:%1").arg(object.value(QStringLiteral("album_id")).toVariant().toString());
                track.durationSec = object.value(QStringLiteral("duration")).toInt();
                track.artworkUrl = object.value(QStringLiteral("image")).toString()
                                       .replace(QStringLiteral("width=300"),
                                                QStringLiteral("width=600"));
                track.localFile = object.value(QStringLiteral("audio")).toString();
                const QJsonArray tags = object.value(QStringLiteral("musicinfo"))
                                            .toObject()
                                            .value(QStringLiteral("tags"))
                                            .toArray();
                if (!tags.isEmpty())
                    track.genre = tags.first().toString().trimmed();
                if (track.title.isEmpty() || track.localFile.isEmpty())
                    continue;
                // Display enrichment stays on the GUI thread below.
                tracks.append(track);
            }
            QMetaObject::invokeMethod(
                this,
                [this, generation, query, tracks]() mutable {
                    if (generation != m_generation)
                        return; // superseded while parsing
                    for (Track &track : tracks)
                        ensureDisplayData(track);
                    emit tracksLoaded(query, tracks);
                },
                Qt::QueuedConnection);
        });
    });
}

} // namespace moodify
