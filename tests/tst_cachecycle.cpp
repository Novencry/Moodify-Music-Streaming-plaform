#include "YtDlp.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QtTest>

using namespace moodify;

namespace {

QString writeFile(const QString &dir, const QString &name)
{
    QDir().mkpath(dir);
    const QString path = dir + QLatin1Char('/') + name;
    QFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write("fake-audio-bytes");
    return path;
}

void emptyDir(const QString &dir)
{
    QDir d(dir);
    for (const QString &name : d.entryList(QDir::Files))
        d.remove(name);
}

} // namespace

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
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void init()
    {
        emptyDir(YtDlp::cacheDir());
        emptyDir(YtDlp::offlineDir());
    }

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

    void offlineDirIsOutsideTheCache()
    {
        QVERIFY(YtDlp::isCacheFile(YtDlp::cacheDir() + QStringLiteral("/a.q3.m4a")));
        QVERIFY(!YtDlp::isCacheFile(YtDlp::offlineDir() + QStringLiteral("/a.q3.m4a")));
        QVERIFY(!YtDlp::isCacheFile(QString()));
    }

    void clearCacheLeavesOfflineFiles()
    {
        const QString cached = writeFile(YtDlp::cacheDir(), QStringLiteral("aaa111.q3.m4a"));
        const QString offline = writeFile(YtDlp::offlineDir(), QStringLiteral("bbb222.q3.m4a"));

        QCOMPARE(YtDlp::clearCache(), 1);
        QVERIFY(!QFile::exists(cached));
        QVERIFY(QFile::exists(offline));
    }

    void playedCycleLeavesOfflineFiles()
    {
        emptyDir(YtDlp::cacheDir());
        const QString one = writeFile(YtDlp::cacheDir(), QStringLiteral("aaa111.q3.m4a"));
        const QString two = writeFile(YtDlp::cacheDir(), QStringLiteral("ccc333.q3.m4a"));
        const QString offline = writeFile(YtDlp::offlineDir(), QStringLiteral("bbb222.q3.m4a"));

        YtDlp ytdlp;
        ytdlp.notePlayed(QStringLiteral("aaa111"));
        QCoreApplication::processEvents();
        ytdlp.notePlayed(QStringLiteral("ccc333"));

        QTRY_VERIFY(!QFile::exists(one));
        QVERIFY(QFile::exists(two));
        QVERIFY(QFile::exists(offline));
    }

    void lookupFindsOfflineFileAndPrefersIt()
    {
        const QString offline = writeFile(YtDlp::offlineDir(), QStringLiteral("ddd444.q3.m4a"));
        QCOMPARE(QFileInfo(YtDlp::findCachedFile(QStringLiteral("ddd444"), 1)).absoluteFilePath(),
                 QFileInfo(offline).absoluteFilePath());

        writeFile(YtDlp::cacheDir(), QStringLiteral("ddd444.q4.m4a"));
        QCOMPARE(QFileInfo(YtDlp::findCachedFile(QStringLiteral("ddd444"), 1)).absoluteFilePath(),
                 QFileInfo(offline).absoluteFilePath());

        const QString cached = writeFile(YtDlp::cacheDir(), QStringLiteral("eee555.q2.m4a"));
        QCOMPARE(QFileInfo(YtDlp::findCachedFile(QStringLiteral("eee555"), 1)).absoluteFilePath(),
                 QFileInfo(cached).absoluteFilePath());
        QVERIFY(YtDlp::findCachedFile(QStringLiteral("missing"), 1).isEmpty());
    }

    void moveToOfflineDirRelocatesCacheFiles()
    {
        const QString cached = writeFile(YtDlp::cacheDir(), QStringLiteral("fff666.q3.m4a"));
        const QString moved = YtDlp::moveToOfflineDir(cached);

        QVERIFY(!QFile::exists(cached));
        QVERIFY(QFile::exists(moved));
        QVERIFY(!YtDlp::isCacheFile(moved));
        QCOMPARE(QFileInfo(moved).fileName(), QStringLiteral("fff666.q3.m4a"));
        QCOMPARE(YtDlp::moveToOfflineDir(moved), moved);

        const QString foreign = writeFile(QDir::tempPath(), QStringLiteral("moodify-foreign.mp3"));
        QCOMPARE(YtDlp::moveToOfflineDir(foreign), foreign);
        QVERIFY(QFile::exists(foreign));
        QFile::remove(foreign);
    }
};

QTEST_MAIN(TestCacheCycle)
#include "tst_cachecycle.moc"
