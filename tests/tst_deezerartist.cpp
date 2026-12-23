#include "DeezerArtistClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QtTest>

using namespace moodify;

namespace {

QJsonArray array(const char *json)
{
    // Fixtures use ' for " so they stay plain string literals.
    return QJsonDocument::fromJson(QByteArray(json).replace('\'', '"')).array();
}

} // namespace

class TestDeezerArtist : public QObject
{
    Q_OBJECT

private slots:
    void picksTheExactNameWithMostFans()
    {
        const QJsonArray data = array("["
            "{'id': 3, 'name': 'Lil Tjay', 'nb_fan': 2},"
            "{'id': 1, 'name': 'Lil Tjay', 'nb_fan': 708406},"
            "{'id': 9, 'name': 'Lil Tjay Fan Club', 'nb_fan': 999999999}"
            "]");
        QCOMPARE(DeezerArtistClient::pickArtist(data, QStringLiteral("lil tjay"))
                     .value(QStringLiteral("id")).toInt(),
                 1);
        QVERIFY(DeezerArtistClient::pickArtist(data, QStringLiteral("Polo G")).isEmpty());
        QVERIFY(DeezerArtistClient::pickArtist(data, QString()).isEmpty());
    }

    void topTracksResolveThroughSearch()
    {
        const QVector<Track> tracks = DeezerArtistClient::parseTopTracks(array("["
            "{'id': 1186283662, 'title': 'Sex Sounds', 'duration': 162, 'explicit_lyrics': true,"
            "'artist': {'name': 'Lil Tjay'},"
            "'album': {'title': 'True 2 Myself', 'cover_big': 'https://cdn/x.jpg'}},"
            "{'id': 2, 'title': '', 'artist': {'name': 'Lil Tjay'}, 'album': {}}"
            "]"));
        QCOMPARE(tracks.size(), 1);
        const Track &track = tracks.first();
        QCOMPARE(track.source, TrackSource::Spotify);
        QCOMPARE(track.id, QStringLiteral("deezer:1186283662"));
        QCOMPARE(track.searchQuery(), QStringLiteral("Lil Tjay - Sex Sounds"));
        QCOMPARE(track.album, QStringLiteral("True 2 Myself"));
        QCOMPARE(track.durationSec, 162);
        QVERIFY(track.explicitFlag);
        QCOMPARE(track.artworkUrl, QStringLiteral("https://cdn/x.jpg"));
    }

    void releasesAreDedupedAndNewestFirst()
    {
        const QVector<ArtistRelease> releases = DeezerArtistClient::parseReleases(array("["
            "{'id': 10, 'title': 'Destined 2 Win', 'record_type': 'album', 'release_date': '2021-04-02', 'fans': 24413},"
            "{'id': 11, 'title': 'Destined 2 Win', 'record_type': 'album', 'release_date': '2021-03-31', 'fans': 2040},"
            "{'id': 12, 'title': 'Destined 2 Win', 'record_type': 'single', 'release_date': '2021-01-01', 'fans': 5},"
            "{'id': 20, 'title': 'Intro / Public Figure', 'record_type': 'single', 'release_date': '2026-11-13', 'fans': 71},"
            "{'id': 30, 'title': 'F.N', 'record_type': 'ep', 'release_date': '2019-08-09', 'fans': 16526},"
            "{'id': 40, 'title': 'Hits', 'record_type': 'compile', 'release_date': '2022-01-01', 'fans': 1}"
            "]"));
        QCOMPARE(releases.size(), 5);
        QCOMPARE(releases.at(0).title, QStringLiteral("Intro / Public Figure"));
        QCOMPARE(releases.at(0).type, ArtistRelease::Single);
        QCOMPARE(releases.at(0).year(), 2026);
        // The album edition with more fans wins; the same-titled single stays.
        QCOMPARE(releases.at(2).deezerId, QStringLiteral("10"));
        QCOMPARE(releases.at(3).deezerId, QStringLiteral("12"));
        QCOMPARE(releases.at(4).type, ArtistRelease::Ep);
    }

    void popularReleasesLeadWithTheNewest()
    {
        const auto release = [](const char *id, const char *date, qint64 fans,
                                ArtistRelease::Type type = ArtistRelease::Album) {
            ArtistRelease r;
            r.deezerId = QString::fromLatin1(id);
            r.title = r.deezerId;
            r.releaseDate = QString::fromLatin1(date);
            r.fans = fans;
            r.type = type;
            return r;
        };
        // Newest first, as parseReleases returns them.
        const QVector<ArtistRelease> all{
            release("comp", "2027-01-01", 99999, ArtistRelease::Compilation),
            release("new", "2026-11-13", 71, ArtistRelease::Single),
            release("mid", "2021-04-02", 24413),
            release("big", "2019-10-11", 34575),
            release("small", "2018-01-01", 10),
        };
        const QVector<ArtistRelease> popular = DeezerArtistClient::popularReleases(all, 3);
        QCOMPARE(popular.size(), 3);
        QCOMPARE(popular.at(0).deezerId, QStringLiteral("new"));
        QCOMPARE(popular.at(1).deezerId, QStringLiteral("big"));
        QCOMPARE(popular.at(2).deezerId, QStringLiteral("mid"));
        QVERIFY(DeezerArtistClient::popularReleases({}, 8).isEmpty());
    }

    void wikipediaPageMustBeTheMusician()
    {
        const QJsonArray pages = array("["
            "{'key': 'Drake', 'title': 'Drake', 'description': 'Topics referred to by the same term'},"
            "{'key': 'Drake_discography', 'title': 'Drake discography', 'description': 'discography of the rapper'},"
            "{'key': 'Drake_(musician)', 'title': 'Drake (musician)', 'description': 'Canadian rapper and singer (born 1986)'}"
            "]");
        QCOMPARE(DeezerArtistClient::pickWikipediaPage(pages, QStringLiteral("Drake")),
                 QStringLiteral("Drake_(musician)"));
        QVERIFY(DeezerArtistClient::pickWikipediaPage(pages, QStringLiteral("Lil Tjay")).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestDeezerArtist)
#include "tst_deezerartist.moc"
