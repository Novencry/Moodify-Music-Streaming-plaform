#include "YtDlp.h"

#include <QtTest>

using namespace moodify;

// The download cache runs as a cycle: it fills up to the 800 MiB cap
// (YtDlp::kMaxCacheBytes), then the whole cache is cleared and
// refilling starts over; the same restart happens once every cached
// song has been played (YtDlp::notePlayed). The pure helpers behind
// that decision are covered here: extracting a video id from a cache
// file name (audio "<id>.<ext>", video "<id>.video.avc.mp4") and
// deciding whether every cached file has been played.
class TestCacheCycle : public QObject
{
    Q_OBJECT

private slots:
    void capIs800MiB()
    {
        QCOMPARE(YtDlp::kMaxCacheBytes, 800LL * 1024 * 1024);
    }

    void cacheIdFromFileName()
    {
        QCOMPARE(YtDlp::cacheIdForFileName(QStringLiteral("dQw4w9WgXcQ.m4a")),
                 QStringLiteral("dQw4w9WgXcQ"));
        QCOMPARE(YtDlp::cacheIdForFileName(QStringLiteral("dQw4w9WgXcQ.webm")),
                 QStringLiteral("dQw4w9WgXcQ"));
        QCOMPARE(YtDlp::cacheIdForFileName(QStringLiteral("dQw4w9WgXcQ.video.avc.mp4")),
                 QStringLiteral("dQw4w9WgXcQ"));
        QCOMPARE(YtDlp::cacheIdForFileName(QStringLiteral("dQw4w9WgXcQ")),
                 QStringLiteral("dQw4w9WgXcQ"));
    }

    void allPlayedDecision()
    {
        const QStringList files = {
            QStringLiteral("aaa111.m4a"),
            QStringLiteral("bbb222.video.avc.mp4"),
            QStringLiteral("ccc333.opus"),
        };

        // An empty cache never triggers a cycle restart.
        QVERIFY(!YtDlp::allCacheFilesPlayed({}, {QStringLiteral("aaa111")}));
        // Nothing played yet.
        QVERIFY(!YtDlp::allCacheFilesPlayed(files, {}));
        // Only some played (the video file still outstanding).
        QVERIFY(!YtDlp::allCacheFilesPlayed(
            files, {QStringLiteral("aaa111"), QStringLiteral("ccc333")}));
        // Unknown played ids do not count toward the cached files.
        QVERIFY(!YtDlp::allCacheFilesPlayed(
            files, {QStringLiteral("aaa111"), QStringLiteral("bbb222"),
                    QStringLiteral("zzz999")}));
        // Every cached file played: restart the cycle. Extras in the
        // played set (files already evicted/cleared) are harmless.
        QVERIFY(YtDlp::allCacheFilesPlayed(
            files, {QStringLiteral("aaa111"), QStringLiteral("bbb222"),
                    QStringLiteral("ccc333"), QStringLiteral("zzz999")}));
    }
};

QTEST_MAIN(TestCacheCycle)
#include "tst_cachecycle.moc"
