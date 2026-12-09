#include "DownloadManager.h"
#include "LocalLibrary.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace moodify;

namespace {

Track makeTrack(const QString &title, const QString &artist, const QString &localFile = {})
{
    Track track;
    track.source = TrackSource::YouTube;
    track.id = QStringLiteral("yt-") + title;
    track.title = title;
    track.artist = artist;
    track.album = QStringLiteral("Album");
    track.durationSec = 180;
    track.localFile = localFile;
    return track;
}

QString writeTempAudio(const QTemporaryDir &dir, const QString &name)
{
    const QString path = dir.path() + QLatin1Char('/') + name;
    QFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write("fake-audio-bytes");
    return path;
}

} // namespace

class TestDownloads : public QObject
{
    Q_OBJECT

private slots:
    void localFilesRecordSynchronously()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));
        DownloadManager manager(&library);

        const Track one =
            makeTrack("One", "A", writeTempAudio(dir, QStringLiteral("one.mp3")));
        const Track two =
            makeTrack("Two", "B", writeTempAudio(dir, QStringLiteral("two.mp3")));

        QSignalSpy changed(&manager, &DownloadManager::downloadsChanged);
        manager.downloadTracks({one, two}, 7);

        QCOMPARE(manager.pendingCount(), 0);
        QVERIFY(library.isDownloaded(one));
        QVERIFY(library.isDownloaded(two));
        QCOMPARE(library.downloads().size(), 2);
        QCOMPARE(library.downloads().first().playlistId, 7);
        QVERIFY(changed.count() >= 1);
    }

    void removeDownloadsDeletesRecordsButNotForeignFiles()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));
        DownloadManager manager(&library);

        const QString path = writeTempAudio(dir, QStringLiteral("keep.mp3"));
        const Track track = makeTrack("Keep", "A", path);
        manager.downloadTrack(track, 3);
        QVERIFY(library.isDownloaded(track));

        QCOMPARE(manager.removeDownloads({track}), 1);
        QVERIFY(!library.isDownloaded(track));
        // The file lives outside YtDlp's cache dir: removal must not
        // delete the user's own local files.
        QVERIFY(QFile::exists(path));
    }

    void removeByPlaylistAndAll()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));
        DownloadManager manager(&library);

        manager.downloadTrack(makeTrack("P1", "A", writeTempAudio(dir, QStringLiteral("p1.mp3"))), 11);
        manager.downloadTrack(makeTrack("P2", "A", writeTempAudio(dir, QStringLiteral("p2.mp3"))), 11);
        manager.downloadTrack(makeTrack("Free", "B", writeTempAudio(dir, QStringLiteral("f.mp3"))), 0);
        QCOMPARE(library.downloads().size(), 3);

        QCOMPARE(library.removeDownloadsForPlaylist(11), 2);
        QCOMPARE(library.downloads().size(), 1);

        QVERIFY(manager.removeAllDownloads());
        QVERIFY(library.downloads().isEmpty());
    }

    void recordDownloadUpserts()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));

        const Track track = makeTrack("Song", "Artist");
        QVERIFY(library.recordDownload(track, QStringLiteral("/cache/song.opus"), 0));
        QVERIFY(library.recordDownload(track, QStringLiteral("/cache/song2.opus"), 0));
        QCOMPARE(library.downloads().size(), 1);
        QCOMPARE(library.downloads().first().track.localFile, QStringLiteral("/cache/song2.opus"));
        QVERIFY(library.downloadedKeys().contains(trackKey(track)));
    }
};

QTEST_GUILESS_MAIN(TestDownloads)
#include "tst_downloads.moc"
