#include "ArtistCatalog.h"

#include "DeezerArtistClient.h"
#include "RecommendationClient.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QUrl>
#include <QUrlQuery>

namespace moodify {
namespace {

constexpr qint64 kMaxAgeSecs = 7 * 86400;
constexpr qint64 kForgetSecs = 60 * 86400;

QJsonObject trackToJson(const Track &track)
{
    return {{QStringLiteral("id"), track.id},
            {QStringLiteral("title"), track.title},
            {QStringLiteral("artist"), track.artist},
            {QStringLiteral("album"), track.album},
            {QStringLiteral("duration"), track.durationSec},
            {QStringLiteral("artwork"), track.artworkUrl}};
}

Track trackFromJson(const QJsonObject &object)
{
    Track track;
    track.source = TrackSource::YouTube;
    track.id = object.value(QStringLiteral("id")).toString();
    track.title = object.value(QStringLiteral("title")).toString();
    track.artist = object.value(QStringLiteral("artist")).toString();
    track.album = object.value(QStringLiteral("album")).toString();
    track.durationSec = object.value(QStringLiteral("duration")).toInt();
    track.artworkUrl = object.value(QStringLiteral("artwork")).toString();
    return track;
}

QUrl searchUrl(const QString &endpoint, QUrlQuery query, const QString &termKey, const QString &term)
{
    query.addQueryItem(termKey, QString::fromLatin1(QUrl::toPercentEncoding(term)));
    QUrl url(endpoint);
    url.setQuery(query);
    return url;
}

} // namespace

ArtistCatalog::ArtistCatalog(QNetworkAccessManager *network, const QString &filePath, QObject *parent)
    : QObject(parent)
    , m_network(network)
    , m_filePath(filePath)
{
    load();
}

void ArtistCatalog::ensure(const QStringList &artists)
{
    if (!m_network)
        return;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (const QString &artist : artists) {
        const QString key = artistKey(artist);
        if (key.isEmpty() || m_failed.contains(key) || m_queue.contains(artist, Qt::CaseInsensitive))
            continue;
        if (now - m_facts.value(key).fetchedAt > kMaxAgeSecs)
            m_queue.append(artist);
    }
    if (!m_busy)
        fetchNext();
}

void ArtistCatalog::fetchNext()
{
    m_busy = !m_queue.isEmpty();
    if (!m_busy) {
        if (m_changed) {
            m_changed = false;
            save();
            emit updated();
        }
        return;
    }
    const QString artist = m_queue.first();
    const QUrl url = searchUrl(QStringLiteral("https://api.deezer.com/search/artist"),
                               {{QStringLiteral("limit"), QStringLiteral("10")}}, QStringLiteral("q"), artist);
    get(url, [this, artist](const QByteArray &reply) {
        const QJsonObject root = QJsonDocument::fromJson(reply).object();
        if (!root.contains(QStringLiteral("data"))) { // offline or refused
            m_failed.insert(artistKey(artist));
            m_queue.removeFirst();
            fetchNext();
            return;
        }
        const QJsonObject found =
            DeezerArtistClient::pickArtist(root.value(QStringLiteral("data")).toArray(), artist);
        ArtistFacts facts;
        facts.genre = m_facts.value(artistKey(artist)).genre;
        facts.pictureUrl = found.value(QStringLiteral("picture_big")).toString();
        fetchRadio(artist, found.value(QStringLiteral("id")).toVariant().toString(), facts);
    });
}

void ArtistCatalog::fetchRadio(const QString &artist, const QString &deezerId, ArtistFacts facts)
{
    if (deezerId.isEmpty()) {
        fetchGenre(artist, facts);
        return;
    }
    get(QUrl(QStringLiteral("https://api.deezer.com/artist/%1/radio?limit=40").arg(deezerId)),
        [this, artist, facts](const QByteArray &reply) mutable {
            facts.related = RecommendationClient::parseDeezerRadioTracks(
                QJsonDocument::fromJson(reply).object().value(QStringLiteral("data")).toArray());
            fetchGenre(artist, facts);
        });
}

void ArtistCatalog::fetchGenre(const QString &artist, ArtistFacts facts)
{
    const QUrl url = searchUrl(QStringLiteral("https://itunes.apple.com/search"),
                               {{QStringLiteral("entity"), QStringLiteral("musicArtist")},
                                {QStringLiteral("limit"), QStringLiteral("5")}},
                               QStringLiteral("term"), artist);
    get(url, [this, artist, facts](const QByteArray &reply) mutable {
        if (const QString genre = parseGenre(reply, artist); !genre.isEmpty())
            facts.genre = genre;
        facts.fetchedAt = QDateTime::currentSecsSinceEpoch();
        m_facts.insert(artistKey(artist), facts);
        m_changed = true;
        m_queue.removeFirst();
        fetchNext();
    });
}

QString ArtistCatalog::parseGenre(const QByteArray &itunesReply, const QString &artist)
{
    const QJsonArray results =
        QJsonDocument::fromJson(itunesReply).object().value(QStringLiteral("results")).toArray();
    for (const QJsonValue &value : results) {
        const QJsonObject item = value.toObject();
        if (artistKey(item.value(QStringLiteral("artistName")).toString()) == artistKey(artist))
            return item.value(QStringLiteral("primaryGenreName")).toString();
    }
    return {};
}

void ArtistCatalog::get(const QUrl &url, const std::function<void(const QByteArray &)> &done)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Moodify/3.x"));
    request.setTransferTimeout(12000);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        done(reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray());
    });
}

void ArtistCatalog::load()
{
    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        const QJsonObject object = it.value().toObject();
        ArtistFacts facts;
        facts.fetchedAt = object.value(QStringLiteral("fetchedAt")).toInteger();
        if (now - facts.fetchedAt > kForgetSecs)
            continue;
        facts.genre = object.value(QStringLiteral("genre")).toString();
        facts.pictureUrl = object.value(QStringLiteral("picture")).toString();
        for (const QJsonValue &track : object.value(QStringLiteral("related")).toArray())
            facts.related.append(trackFromJson(track.toObject()));
        m_facts.insert(it.key(), facts);
    }
}

void ArtistCatalog::save() const
{
    QJsonObject root;
    for (auto it = m_facts.constBegin(); it != m_facts.constEnd(); ++it) {
        QJsonArray related;
        for (const Track &track : it->related)
            related.append(trackToJson(track));
        root.insert(it.key(), QJsonObject{{QStringLiteral("genre"), it->genre},
                                          {QStringLiteral("picture"), it->pictureUrl},
                                          {QStringLiteral("related"), related},
                                          {QStringLiteral("fetchedAt"), it->fetchedAt}});
    }
    QDir().mkpath(QFileInfo(m_filePath).absolutePath());
    QSaveFile file(m_filePath);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(root).toJson(QJsonDocument::Compact)) < 0
        || !file.commit())
        qWarning() << "Artist catalog could not be saved:" << file.errorString();
}

} // namespace moodify
