#pragma once

#include "Track.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QVector>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QUrl;
namespace moodify {

// One release on an artist's page (Deezer /artist/{id}/albums item).
struct ArtistRelease {
    enum Type { Album, Single, Ep, Compilation };
    QString deezerId;
    QString title;
    QString coverUrl;
    QString releaseDate; // yyyy-mm-dd
    Type type = Album;
    qint64 fans = 0;
    int year() const { return releaseDate.left(4).toInt(); }
};

struct RelatedArtist {
    QString name;
    QString pictureUrl;
};

// Fills an artist page from keyless public sources, the way Spotify's
// page reads: Deezer for the artist's fans, top tracks, releases and
// related artists, Wikipedia for the About text. Each part arrives on
// its own signal; a part that fails is simply never emitted.
class DeezerArtistClient : public QObject
{
    Q_OBJECT
public:
    explicit DeezerArtistClient(QNetworkAccessManager *network, QObject *parent = nullptr);
    ~DeezerArtistClient() override;

    void fetch(const QString &artistName);
    // Only artistFound and bioLoaded.
    void fetchAbout(const QString &artistName);

    // Pure parsers, unit-tested.
    // The search hit named exactly `name` (case and punctuation ignored)
    // with the most fans, or an empty object.
    static QJsonObject pickArtist(const QJsonArray &searchData, const QString &name);
    static QVector<Track> parseTopTracks(const QJsonArray &data);
    // Releases newest first, one per title and type (Deezer lists clean
    // and explicit editions separately: the one with more fans stays).
    static QVector<ArtistRelease> parseReleases(const QJsonArray &data);
    // Spotify's "Popular releases": the newest release, then the rest
    // by fans.
    static QVector<ArtistRelease> popularReleases(const QVector<ArtistRelease> &releases,
                                                  int count);
    // Wikipedia search hit for a musician named `name`, as a page key.
    static QString pickWikipediaPage(const QJsonArray &pages, const QString &name);

signals:
    void artistFound(qint64 fans, const QString &pictureUrl);
    void topTracksLoaded(const QVector<Track> &tracks);
    void releasesLoaded(const QVector<ArtistRelease> &releases);
    void relatedLoaded(const QVector<RelatedArtist> &artists);
    void bioLoaded(const QString &bio);

private:
    void get(const QUrl &url, std::function<void(const QJsonObject &)> onJson);
    void fetchBio(const QString &artistName);
    // Finds the artist on Deezer, emits artistFound, then calls `onId`.
    void findArtist(const QString &artistName, std::function<void(const QString &id)> onId);

    QNetworkAccessManager *m_network = nullptr;
    QList<QNetworkReply *> m_replies;
};

} // namespace moodify
