#include "ListeningStats.h"

#include <QtTest>

using namespace moodify;

static Track makeTrack(const QString &title, const QString &artist, int durationSec = 180)
{
    Track track;
    track.title = title;
    track.artist = artist;
    track.album = QStringLiteral("Album");
    track.durationSec = durationSec;
    track.artworkUrl = QStringLiteral("https://example.invalid/a.jpg");
    track.coverKey = title + artist;
    return track;
}

class TestListeningStats : public QObject
{
    Q_OBJECT

private slots:
    void topTracksCountsQualifiedPlays()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ListeningStats stats(dir.path() + QStringLiteral("/stats.db"));

        const Track songA = makeTrack(QStringLiteral("Song A"), QStringLiteral("Artist 1"));
        const Track songB = makeTrack(QStringLiteral("Song B"), QStringLiteral("Artist 2"));

        // Two full listens of A, one of B.
        stats.recordStart(songA);
        stats.finalizeCurrent(true, 1.0);
        stats.recordStart(songA);
        stats.finalizeCurrent(false, 0.95);
        stats.recordStart(songB);
        stats.finalizeCurrent(true, 1.0);
        // An instant skip of B must not count as a play.
        stats.recordStart(songB);
        stats.finalizeCurrent(false, 0.05);

        const QVector<TopTrack> tops = stats.topTracks(5);
        QCOMPARE(tops.size(), 2);
        QCOMPARE(tops.first().track.title, QStringLiteral("Song A"));
        QCOMPARE(tops.first().plays, 2);
        QCOMPARE(tops.first().track.playCount, 2);
        QCOMPARE(tops.last().track.title, QStringLiteral("Song B"));
        QCOMPARE(tops.last().plays, 1);

        QCOMPARE(stats.topTracks(5, QDateTime::currentSecsSinceEpoch() + 3600).size(), 0);
        // Skips still count toward the raw totals.
        QCOMPARE(stats.totalPlays(), 4);
        QVERIFY(stats.totalListenedSec() >= 180 * 3);

        const QVector<TopArtist> artists = stats.topArtists(5);
        QCOMPARE(artists.size(), 2);
        QCOMPARE(artists.first().name, QStringLiteral("Artist 1"));
        QCOMPARE(artists.first().plays, 2);
    }

    void thirtySecondRuleApplies()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ListeningStats stats(dir.path() + QStringLiteral("/stats.db"));

        // 40 s of a 180 s song played, then stopped: qualifies.
        // 10 s: does not.
        const Track song = makeTrack(QStringLiteral("Song"), QStringLiteral("Artist"));
        stats.recordStart(song);
        stats.finalizeCurrent(false, 40.0 / 180.0);
        stats.recordStart(song);
        stats.finalizeCurrent(false, 10.0 / 180.0);

        const QVector<TopTrack> tops = stats.topTracks(5);
        QCOMPARE(tops.size(), 1);
        QCOMPARE(tops.first().plays, 1);
    }
};

QTEST_GUILESS_MAIN(TestListeningStats)
#include "tst_listeningstats.moc"
