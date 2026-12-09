#include "SpotifyTrackResolver.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QtTest>

using namespace moodify;

namespace {

const QString kTrack = QStringLiteral("4uLU6hMCjMI75M1A2tKUQC");
const QString kOther = QStringLiteral("0VjIjW4GlUZAMYd2vXMi3b");

YtSearchCandidate hit(const QString &id, double seconds)
{
    return {id, QStringLiteral("title"), seconds};
}

} // namespace

class TestSpotifyMatches : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Redirects AppDataLocation under a qttest directory so the real library
        // is never touched.
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(SpotifyTrackResolver::matchFilePath().contains(QStringLiteral("qttest"), Qt::CaseInsensitive));
    }

    void init() { QFile::remove(SpotifyTrackResolver::matchFilePath()); }
    void cleanupTestCase() { QFile::remove(SpotifyTrackResolver::matchFilePath()); }

    void forgetEntryRemovesIt()
    {
        QJsonObject store = SpotifyTrackResolver::withMatch({}, kTrack, {"vid1", "Song", 200});
        store = SpotifyTrackResolver::withMatch(store, kOther, {"vid2", "Other", 180});
        QCOMPARE(SpotifyTrackResolver::lookupMatch(store, kTrack, 200).videoId, QStringLiteral("vid1"));

        const QJsonObject after = SpotifyTrackResolver::withoutMatch(store, kTrack, false);
        QVERIFY(SpotifyTrackResolver::lookupMatch(after, kTrack, 200).videoId.isEmpty());
        QCOMPARE(SpotifyTrackResolver::lookupMatch(after, kOther, 180).videoId, QStringLiteral("vid2"));
        QVERIFY(SpotifyTrackResolver::rejectedIdsIn(after, kTrack).isEmpty());
    }

    void forgetOnDiskPersists()
    {
        SpotifyTrackResolver::rememberMatch(kTrack, {"vid1", "Song", 200});
        QCOMPARE(SpotifyTrackResolver::cachedMatch(kTrack, 200).videoId, QStringLiteral("vid1"));

        QCOMPARE(SpotifyTrackResolver::rejectMatch(kTrack), QStringLiteral("vid1"));
        QVERIFY(SpotifyTrackResolver::cachedMatch(kTrack, 200).videoId.isEmpty());
        QCOMPARE(SpotifyTrackResolver::rejectedIds(kTrack), QStringList{QStringLiteral("vid1")});
        QVERIFY(SpotifyTrackResolver::rejectMatch(kTrack).isEmpty());
    }

    void rejectedIdIsSkippedAndSurvivesRememberingAnother()
    {
        QJsonObject store = SpotifyTrackResolver::withMatch({}, kTrack, {"bad", "Cover", 200});
        store = SpotifyTrackResolver::withoutMatch(store, kTrack, true);
        QCOMPARE(SpotifyTrackResolver::rejectedIdsIn(store, kTrack), QStringList{QStringLiteral("bad")});

        const QVector<YtSearchCandidate> results{hit("bad", 200), hit("good", 201)};
        const QVector<YtSearchCandidate> kept = SpotifyTrackResolver::withoutRejected(
            results, SpotifyTrackResolver::rejectedIdsIn(store, kTrack));
        QCOMPARE(kept.size(), 1);
        QCOMPARE(kept.first().videoId, QStringLiteral("good"));
        QCOMPARE(YtDlp::pickSearchMatch(kept, 200), 0);

        store = SpotifyTrackResolver::withMatch(store, kTrack, {"good", "Song", 201});
        QCOMPARE(SpotifyTrackResolver::rejectedIdsIn(store, kTrack), QStringList{QStringLiteral("bad")});
        QCOMPARE(SpotifyTrackResolver::lookupMatch(store, kTrack, 200).videoId, QStringLiteral("good"));
    }

    void rejectedListIsDedupedAndCapped()
    {
        QJsonObject store;
        for (int i = 0; i < SpotifyTrackResolver::kMaxRejectedIds + 3; ++i) {
            store = SpotifyTrackResolver::withMatch(store, kTrack, {QStringLiteral("v%1").arg(i), "t", 100});
            store = SpotifyTrackResolver::withoutMatch(store, kTrack, true);
        }
        const QStringList rejected = SpotifyTrackResolver::rejectedIdsIn(store, kTrack);
        QCOMPARE(rejected.size(), SpotifyTrackResolver::kMaxRejectedIds);
        QCOMPARE(rejected.last(), QStringLiteral("v%1").arg(SpotifyTrackResolver::kMaxRejectedIds + 2));
        QVERIFY(!rejected.contains(QStringLiteral("v0")));

        store = SpotifyTrackResolver::withMatch(store, kTrack, {rejected.last(), "t", 100});
        store = SpotifyTrackResolver::withoutMatch(store, kTrack, true);
        QCOMPARE(SpotifyTrackResolver::rejectedIdsIn(store, kTrack), rejected);
    }

    void plainForgetKeepsEarlierRejections()
    {
        QJsonObject store = SpotifyTrackResolver::withMatch({}, kTrack, {"bad", "t", 100});
        store = SpotifyTrackResolver::withoutMatch(store, kTrack, true);
        store = SpotifyTrackResolver::withMatch(store, kTrack, {"flaky", "t", 100});
        store = SpotifyTrackResolver::withoutMatch(store, kTrack, false);
        QCOMPARE(SpotifyTrackResolver::rejectedIdsIn(store, kTrack), QStringList{QStringLiteral("bad")});
    }

    void durationMismatchIsDropped()
    {
        const QJsonObject store = SpotifyTrackResolver::withMatch({}, kTrack, {"live", "Song (Live)", 420});
        bool mismatched = false;
        QVERIFY(SpotifyTrackResolver::lookupMatch(store, kTrack, 200, &mismatched).videoId.isEmpty());
        QVERIFY(mismatched);

        // Same tolerance as the search: max(15 s, 10%) (20 s at 200 s).
        QVERIFY(SpotifyTrackResolver::durationFits(220, 200));
        QVERIFY(!SpotifyTrackResolver::durationFits(221, 200));
        QVERIFY(SpotifyTrackResolver::durationFits(1100, 1000));
        QVERIFY(!SpotifyTrackResolver::durationFits(1101, 1000));
        QVERIFY(SpotifyTrackResolver::durationFits(420, 0));
        QVERIFY(SpotifyTrackResolver::durationFits(0, 200));
    }

    void durationMismatchIsDroppedFromFileOnLoad()
    {
        SpotifyTrackResolver::rememberMatch(kTrack, {"live", "Song (Live)", 420});
        QVERIFY(SpotifyTrackResolver::cachedMatch(kTrack, 200).videoId.isEmpty());

        {
            QFile file(SpotifyTrackResolver::matchFilePath());
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QJsonObject onDisk = QJsonDocument::fromJson(file.readAll()).object();
            QVERIFY(!onDisk.value(kTrack).toObject().contains(QStringLiteral("v")));
        }
        QCOMPARE(SpotifyTrackResolver::rejectedIds(kTrack), QStringList{QStringLiteral("live")});
        // A fitting length is kept.
        SpotifyTrackResolver::rememberMatch(kOther, {"ok", "Song", 205});
        QCOMPARE(SpotifyTrackResolver::cachedMatch(kOther, 200).videoId, QStringLiteral("ok"));
    }

    void oldFormatFileStillLoads()
    {
        QFile file(SpotifyTrackResolver::matchFilePath());
        QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArrayLiteral(R"({"4uLU6hMCjMI75M1A2tKUQC":{"v":"oldvid","t":"Old Title"}})"));
        file.close();

        const SpotifyTrackResolver::Match match = SpotifyTrackResolver::cachedMatch(kTrack, 200);
        QCOMPARE(match.videoId, QStringLiteral("oldvid"));
        QCOMPARE(match.videoTitle, QStringLiteral("Old Title"));
        QCOMPARE(match.durationSec, 0);
        QVERIFY(SpotifyTrackResolver::rejectedIds(kTrack).isEmpty());

        // Rewriting through the new code upgrades the entry in place.
        SpotifyTrackResolver::rememberMatch(kOther, {"newvid", "New", 190});
        QCOMPARE(SpotifyTrackResolver::cachedMatch(kTrack, 200).videoId, QStringLiteral("oldvid"));
        QCOMPARE(SpotifyTrackResolver::cachedMatch(kOther, 190).durationSec, 190);
    }
};

QTEST_GUILESS_MAIN(TestSpotifyMatches)
#include "tst_spotifymatches.moc"
