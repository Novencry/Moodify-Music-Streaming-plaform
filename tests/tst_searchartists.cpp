#include "SearchArtists.h"

#include <QtTest>

using namespace moodify;

// The Search page "Artists" row must show real artists, not YouTube
// channels. These cases use the channel shapes yt-dlp actually returns
// ("- Topic" auto channels, VEVO channels, lyric/label/aggregator
// channels) next to Spotify/Deezer style catalog artists.
class TestSearchArtists : public QObject
{
    Q_OBJECT

private:
    static Track makeTrack(const QString &artist, const QString &title,
                           TrackSource source = TrackSource::YouTube)
    {
        Track track;
        track.source = source;
        track.id = title;
        track.title = title;
        track.artist = artist;
        return track;
    }

    static QStringList names(const QVector<SearchArtist> &artists)
    {
        QStringList out;
        for (const SearchArtist &artist : artists)
            out << artist.name;
        return out;
    }

private slots:
    void cleanStripsChannelMarkers_data()
    {
        QTest::addColumn<QString>("raw");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<bool>("marked");

        QTest::newRow("topic") << "Taylor Swift - Topic" << "Taylor Swift" << true;
        QTest::newRow("topic-emdash") << QString(u"Rosalía – Topic")
                                      << QString(u"Rosalía") << true;
        QTest::newRow("vevo") << "EminemVEVO" << "Eminem" << true;
        QTest::newRow("vevo-spaced") << "Ed Sheeran VEVO" << "Ed Sheeran" << true;
        QTest::newRow("official") << "Dua Lipa Official" << "Dua Lipa" << true;
        QTest::newRow("official-channel") << "Adele - Official Channel" << "Adele" << true;
        QTest::newRow("official-artist-channel") << "The Weeknd Official Artist Channel"
                                                 << "The Weeknd" << true;
        QTest::newRow("plain") << "Billie Eilish" << "Billie Eilish" << false;
        QTest::newRow("primary-of-list") << "Drake, Rihanna" << "Drake" << false;
        QTest::newRow("feat") << "Calvin Harris feat. Rihanna" << "Calvin Harris" << false;
        QTest::newRow("the-creator") << "Tyler, The Creator" << "Tyler, The Creator" << false;
        QTest::newRow("tv-girl") << "TV Girl" << "TV Girl" << false;
        QTest::newRow("little-mix") << "Little Mix" << "Little Mix" << false;
    }

    void cleanStripsChannelMarkers()
    {
        QFETCH(QString, raw);
        QFETCH(QString, expected);
        QFETCH(bool, marked);
        bool wasMarked = !marked;
        QCOMPARE(cleanArtistName(raw, &wasMarked), expected);
        QCOMPARE(wasMarked, marked);
    }

    void cleanDropsNonArtistChannels_data()
    {
        QTest::addColumn<QString>("raw");

        QTest::newRow("empty") << "";
        QTest::newRow("sony") << "Sony Music Entertainment";
        QTest::newRow("sony-india") << "Sony Music India";
        QTest::newRow("universal") << "Universal Music Group";
        QTest::newRow("label-records") << "Atlantic Records";
        QTest::newRow("vevo-alone") << "Vevo";
        QTest::newRow("topic-alone") << "Topic";
        QTest::newRow("lyrics") << "Lyrics Lounge";
        QTest::newRow("lyrical") << "Lyrical Lemons Official";
        QTest::newRow("karaoke") << "Sing King Karaoke";
        QTest::newRow("nightcore") << "Nightcore Reality";
        QTest::newRow("aggregator") << "Trap Nation";
        QTest::newRow("monstercat") << "Monstercat";
        QTest::newRow("t-series") << "T-Series";
        QTest::newRow("youtube-music") << "YouTube Music";
        QTest::newRow("tv") << "Zee TV";
        QTest::newRow("title-like") << "Shape of You - Ed Sheeran";
        QTest::newRow("sentence") << "Best Songs Of All Time Collection Hits Daily";
        QTest::newRow("bracketed") << "Lofi Girl [24/7]";
    }

    void cleanDropsNonArtistChannels()
    {
        QFETCH(QString, raw);
        QVERIFY2(cleanArtistName(raw).isEmpty(), qPrintable(cleanArtistName(raw)));
    }

    void dedupKeyFoldsCaseAccentsAndSpacing()
    {
        QCOMPARE(artistDedupKey(QString(u"Beyoncé")), artistDedupKey("BEYONCE"));
        QCOMPARE(artistDedupKey("TaylorSwift"), artistDedupKey("Taylor Swift"));
        QVERIFY(artistDedupKey("Drake") != artistDedupKey("Drake Bell"));
    }

    void titleArtistParsing()
    {
        QCOMPARE(artistFromTitle("Ed Sheeran - Shape of You (Official Music Video)"),
                 QString("Ed Sheeran"));
        QCOMPARE(artistFromTitle("Shape of You"), QString());
        QCOMPARE(artistFromTitle("Sony Music - Greatest Hits"), QString());
    }

    void topicAndVevoChannelsBecomeArtists()
    {
        const QVector<Track> youtube = {
            makeTrack("Taylor Swift - Topic", "Love Story"),
            makeTrack("EminemVEVO", "Lose Yourself"),
        };
        const QVector<SearchArtist> artists = deriveSearchArtists({}, youtube);
        QCOMPARE(names(artists), QStringList({"Taylor Swift", "Eminem"}));
        QCOMPARE(artists.at(0).tracks.constFirst().artist, QString("Taylor Swift"));
    }

    void nonArtistChannelsAreDropped()
    {
        const QVector<Track> youtube = {
            makeTrack("Sony Music India", "Kesariya"),
            makeTrack("Lyrics Lounge", "Taylor Swift - Love Story (Lyrics)"),
            makeTrack("Sing King Karaoke", "Love Story (Karaoke Version)"),
            makeTrack("Trap Nation", "Some Mix"),
            makeTrack("Random Fan Uploads", "Blinding Lights cover"),
        };
        QVERIFY(deriveSearchArtists({}, youtube).isEmpty());
    }

    void plainChannelAcceptedOnlyWhenItIsTheArtist()
    {
        const QVector<Track> youtube = {
            makeTrack("Coldplay", "Coldplay - Yellow (Official Video)"),
            makeTrack("Random Fan Uploads", "Blinding Lights"),
        };
        QCOMPARE(names(deriveSearchArtists({}, youtube)), QStringList({"Coldplay"}));
    }

    void titleArtistRecoveredWhenCatalogKnowsIt()
    {
        const QVector<Track> catalog = {
            makeTrack("Taylor Swift", "Love Story", TrackSource::Spotify),
        };
        const QVector<Track> youtube = {
            makeTrack("Lyrics Lounge", "Taylor Swift - Shake It Off (Lyrics)"),
        };
        const QVector<SearchArtist> artists = deriveSearchArtists(catalog, youtube);
        QCOMPARE(names(artists), QStringList({"Taylor Swift"}));
        QCOMPARE(artists.constFirst().tracks.size(), 2);
        QCOMPARE(artists.constFirst().tracks.constFirst().source, TrackSource::Spotify);
    }

    void dedupesCaseInsensitivelyAcrossSources()
    {
        const QVector<Track> catalog = {
            makeTrack("Taylor Swift", "Love Story", TrackSource::Spotify),
            makeTrack("TAYLOR SWIFT", "Blank Space", TrackSource::Spotify),
            makeTrack("Taylor Swift, Ed Sheeran", "The Joker and the Queen", TrackSource::Spotify),
        };
        const QVector<Track> youtube = {
            makeTrack("Taylor Swift - Topic", "Style"),
            makeTrack("TaylorSwiftVEVO", "Bad Blood"),
        };
        const QVector<SearchArtist> artists = deriveSearchArtists(catalog, youtube);
        QCOMPARE(names(artists), QStringList({"Taylor Swift"}));
        QCOMPARE(artists.constFirst().tracks.size(), 5);
    }

    void catalogOrderComesFirstAndPrimaryArtistIsUsed()
    {
        const QVector<Track> catalog = {
            makeTrack("Drake, Rihanna", "Work", TrackSource::Spotify),
            makeTrack("Rihanna", "Diamonds", TrackSource::Spotify),
        };
        const QVector<Track> youtube = {
            makeTrack("Kendrick Lamar - Topic", "HUMBLE."),
        };
        QCOMPARE(names(deriveSearchArtists(catalog, youtube)),
                 QStringList({"Drake", "Rihanna", "Kendrick Lamar"}));
    }
};

QTEST_GUILESS_MAIN(TestSearchArtists)
#include "tst_searchartists.moc"
