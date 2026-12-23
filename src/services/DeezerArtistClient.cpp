#include "DeezerArtistClient.h"

#include <QDebug>
#include <QHash>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace moodify {
namespace {

const QString kDeezer = QStringLiteral("https://api.deezer.com");
const QString kWikipedia = QStringLiteral("https://en.wikipedia.org");

QString normalized(const QString &text)
{
    QString out;
    for (const QChar ch : text.toLower()) {
        if (ch.isLetterOrNumber())
            out.append(ch);
    }
    return out;
}

ArtistRelease::Type releaseType(const QString &recordType)
{
    if (recordType == QLatin1String("single"))
        return ArtistRelease::Single;
    if (recordType == QLatin1String("ep"))
        return ArtistRelease::Ep;
    if (recordType == QLatin1String("compile"))
        return ArtistRelease::Compilation;
    return ArtistRelease::Album;
}

} // namespace

DeezerArtistClient::DeezerArtistClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network)
{
}

DeezerArtistClient::~DeezerArtistClient()
{
    // The replies belong to the shared network manager and outlive this
    // page-owned client: stop them and let them go.
    for (QNetworkReply *reply : std::as_const(m_replies)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

QJsonObject DeezerArtistClient::pickArtist(const QJsonArray &searchData, const QString &name)
{
    const QString want = normalized(name);
    QJsonObject best;
    for (const QJsonValue &value : searchData) {
        const QJsonObject artist = value.toObject();
        if (want.isEmpty() || normalized(artist.value(QStringLiteral("name")).toString()) != want)
            continue;
        if (best.isEmpty()
            || artist.value(QStringLiteral("nb_fan")).toDouble()
                   > best.value(QStringLiteral("nb_fan")).toDouble())
            best = artist;
    }
    return best;
}

QVector<Track> DeezerArtistClient::parseTopTracks(const QJsonArray &data)
{
    QVector<Track> tracks;
    for (const QJsonValue &value : data) {
        const QJsonObject item = value.toObject();
        Track track;
        // Same convention as DeezerAlbumClient: no audio of its own,
        // resolved through yt-dlp by artist and title.
        track.source = TrackSource::Spotify;
        track.id = QStringLiteral("deezer:%1")
                       .arg(item.value(QStringLiteral("id")).toVariant().toString());
        track.title = item.value(QStringLiteral("title")).toString().trimmed();
        track.artist = item.value(QStringLiteral("artist")).toObject()
                           .value(QStringLiteral("name")).toString().trimmed();
        const QJsonObject album = item.value(QStringLiteral("album")).toObject();
        track.album = album.value(QStringLiteral("title")).toString().trimmed();
        track.artworkUrl = album.value(QStringLiteral("cover_big")).toString();
        track.durationSec = item.value(QStringLiteral("duration")).toInt();
        track.explicitFlag = item.value(QStringLiteral("explicit_lyrics")).toBool();
        if (track.title.isEmpty() || track.artist.isEmpty())
            continue;
        tracks.append(track);
    }
    return tracks;
}

QVector<ArtistRelease> DeezerArtistClient::parseReleases(const QJsonArray &data)
{
    QVector<ArtistRelease> releases;
    QHash<QString, int> indexByKey;
    for (const QJsonValue &value : data) {
        const QJsonObject item = value.toObject();
        ArtistRelease release;
        release.deezerId = item.value(QStringLiteral("id")).toVariant().toString();
        release.title = item.value(QStringLiteral("title")).toString().trimmed();
        release.coverUrl = item.value(QStringLiteral("cover_big")).toString();
        release.releaseDate = item.value(QStringLiteral("release_date")).toString();
        release.type = releaseType(item.value(QStringLiteral("record_type")).toString());
        release.fans = qint64(item.value(QStringLiteral("fans")).toDouble());
        if (release.deezerId.isEmpty() || release.title.isEmpty())
            continue;
        const QString key = normalized(release.title) + QLatin1Char('|') + QString::number(release.type);
        const int existing = indexByKey.value(key, -1);
        if (existing < 0) {
            indexByKey.insert(key, releases.size());
            releases.append(release);
        } else if (release.fans > releases.at(existing).fans) {
            releases[existing] = release;
        }
    }
    std::stable_sort(releases.begin(), releases.end(),
                     [](const ArtistRelease &a, const ArtistRelease &b) {
                         return a.releaseDate > b.releaseDate;
                     });
    return releases;
}

QVector<ArtistRelease> DeezerArtistClient::popularReleases(const QVector<ArtistRelease> &releases,
                                                           int count)
{
    QVector<ArtistRelease> pool;
    for (const ArtistRelease &release : releases) {
        if (release.type != ArtistRelease::Compilation)
            pool.append(release);
    }
    if (pool.isEmpty())
        return {};
    // `releases` is newest first.
    QVector<ArtistRelease> popular{pool.takeFirst()};
    std::stable_sort(pool.begin(), pool.end(), [](const ArtistRelease &a, const ArtistRelease &b) {
        return a.fans > b.fans;
    });
    for (const ArtistRelease &release : std::as_const(pool)) {
        if (popular.size() >= count)
            break;
        popular.append(release);
    }
    return popular;
}

QString DeezerArtistClient::pickWikipediaPage(const QJsonArray &pages, const QString &name)
{
    static const QRegularExpression musician(
        QStringLiteral("\\b(rapper|singer|musician|band|group|duo|trio|dj|producer|songwriter|"
                       "composer|vocalist|guitarist|pianist|drummer|artist|orchestra|ensemble)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    const QString want = normalized(name);
    for (const QJsonValue &value : pages) {
        const QJsonObject page = value.toObject();
        const QString title = page.value(QStringLiteral("title")).toString();
        const QString description = page.value(QStringLiteral("description")).toString();
        // "Lil Tjay" or "Drake (musician)", never "Lil Tjay discography".
        QString base = title;
        base.remove(QRegularExpression(QStringLiteral("\\s*\\(.*\\)$")));
        if (normalized(base) == want && musician.match(description).hasMatch())
            return page.value(QStringLiteral("key")).toString();
    }
    return {};
}

void DeezerArtistClient::get(const QUrl &url, std::function<void(const QJsonObject &)> onJson)
{
    if (!m_network)
        return;
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Moodify/1.0 (Windows)"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(12000);
    QNetworkReply *reply = m_network->get(request);
    m_replies.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, onJson = std::move(onJson)] {
        m_replies.removeAll(reply);
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            qInfo() << "Artist page request failed:" << reply->url().path() << reply->errorString();
            return;
        }
        onJson(QJsonDocument::fromJson(reply->readAll()).object());
    });
}

void DeezerArtistClient::fetchAbout(const QString &artistName)
{
    fetchBio(artistName);
    findArtist(artistName, [](const QString &) {});
}

void DeezerArtistClient::findArtist(const QString &artistName, std::function<void(const QString &id)> onId)
{
    QUrl url(kDeezer + QStringLiteral("/search/artist"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), artistName);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("10"));
    url.setQuery(query);
    get(url, [this, artistName, onId = std::move(onId)](const QJsonObject &root) {
        const QJsonObject artist =
            pickArtist(root.value(QStringLiteral("data")).toArray(), artistName);
        const QString id = artist.value(QStringLiteral("id")).toVariant().toString();
        if (id.isEmpty()) {
            qInfo() << "Artist page: no Deezer artist named" << artistName;
            return;
        }
        emit artistFound(qint64(artist.value(QStringLiteral("nb_fan")).toDouble()),
                         artist.value(QStringLiteral("picture_xl")).toString());
        onId(id);
    });
}

void DeezerArtistClient::fetch(const QString &artistName)
{
    fetchBio(artistName);
    findArtist(artistName, [this](const QString &id) {
        const QString base = kDeezer + QStringLiteral("/artist/") + id;

        get(QUrl(base + QStringLiteral("/top?limit=10")), [this](const QJsonObject &top) {
            QVector<Track> tracks = parseTopTracks(top.value(QStringLiteral("data")).toArray());
            for (Track &track : tracks)
                ensureDisplayData(track);
            if (!tracks.isEmpty())
                emit topTracksLoaded(tracks);
        });
        get(QUrl(base + QStringLiteral("/albums?limit=200")), [this](const QJsonObject &albums) {
            const QVector<ArtistRelease> releases =
                parseReleases(albums.value(QStringLiteral("data")).toArray());
            if (!releases.isEmpty())
                emit releasesLoaded(releases);
        });
        get(QUrl(base + QStringLiteral("/related?limit=8")), [this](const QJsonObject &related) {
            QVector<RelatedArtist> artists;
            for (const QJsonValue &value : related.value(QStringLiteral("data")).toArray()) {
                const QJsonObject item = value.toObject();
                const QString name = item.value(QStringLiteral("name")).toString().trimmed();
                if (!name.isEmpty())
                    artists.append({name, item.value(QStringLiteral("picture_big")).toString()});
            }
            if (!artists.isEmpty())
                emit relatedLoaded(artists);
        });
    });
}

void DeezerArtistClient::fetchBio(const QString &artistName)
{
    QUrl url(kWikipedia + QStringLiteral("/w/rest.php/v1/search/page"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), artistName);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("10"));
    url.setQuery(query);
    get(url, [this, artistName](const QJsonObject &root) {
        const QString key =
            pickWikipediaPage(root.value(QStringLiteral("pages")).toArray(), artistName);
        if (key.isEmpty())
            return;
        // Encoded whole: a key such as "AC/DC" is one path segment.
        const QUrl summary = QUrl::fromEncoded(
            (kWikipedia + QStringLiteral("/api/rest_v1/page/summary/")).toUtf8()
            + QUrl::toPercentEncoding(key));
        get(summary, [this](const QJsonObject &page) {
            if (page.value(QStringLiteral("type")).toString() == QLatin1String("disambiguation"))
                return;
            const QString extract = page.value(QStringLiteral("extract")).toString().trimmed();
            if (!extract.isEmpty())
                emit bioLoaded(extract);
        });
    });
}

} // namespace moodify
