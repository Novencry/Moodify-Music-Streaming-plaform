#include "BackupService.h"
#include "LocalLibrary.h"
#include "PlaylistShare.h"
#include "UserProfile.h"
#include "ZipArchive.h"

#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace moodify;

namespace {

Track makeTrack(const QString &title, const QString &artist)
{
    Track track;
    track.source = TrackSource::YouTube;
    track.id = QStringLiteral("yt-") + title;
    track.title = title;
    track.artist = artist;
    track.album = QStringLiteral("Album");
    track.durationSec = 180;
    return track;
}

} // namespace

class TestBackup : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("MoodifyBackupTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_backup"));
        QStandardPaths::setTestModeEnabled(true);
    }

    void zipRoundTripAndCorruption()
    {
        const QVector<ZipEntry> entries = {
            {QStringLiteral("a.txt"), QByteArrayLiteral("hello")},
            {QStringLiteral("nested/b.bin"), QByteArray("\x00\x01\x02\xff", 4)},
            {QStringLiteral("empty"), {}},
        };
        QByteArray zip;
        QString error;
        QVERIFY2(writeStoredZip(entries, &zip, &error), qPrintable(error));

        QVector<ZipEntry> readBack;
        QVERIFY2(readStoredZip(zip, &readBack, &error), qPrintable(error));
        QCOMPARE(readBack.size(), 3);
        QCOMPARE(readBack.at(0).data, QByteArrayLiteral("hello"));
        QCOMPARE(readBack.at(1).name, QStringLiteral("nested/b.bin"));
        QCOMPARE(readBack.at(1).data, QByteArray("\x00\x01\x02\xff", 4));

        // Corrupt one data byte: CRC verification must reject the archive.
        QByteArray corrupted = zip;
        const int at = corrupted.indexOf("hello");
        QVERIFY(at > 0);
        corrupted[at] = 'H';
        QVector<ZipEntry> rejected;
        QVERIFY(!readStoredZip(corrupted, &rejected, &error));
        QVERIFY(error.contains(QStringLiteral("CRC")));

        // Traversal names are rejected at write time.
        QByteArray ignored;
        QVERIFY(!writeStoredZip({{QStringLiteral("../evil.txt"), QByteArrayLiteral("x")}},
                                &ignored, &error));
    }

    void shareCodecRoundTrip()
    {
        SharedPlaylist playlist;
        playlist.title = QStringLiteral("Rainy Drive");
        playlist.tracks = {
            sharedTrackFromTrack(makeTrack("One", "Nova Lane")),
            sharedTrackFromTrack(makeTrack("Two", "Echo Harbor")),
        };

        const QString link = encodeShareLink(playlist);
        QVERIFY(link.startsWith(QStringLiteral("moodify://playlist/")));

        SharedPlaylist decoded;
        QString error;
        QVERIFY2(decodeShareLink(link, &decoded, &error), qPrintable(error));
        QCOMPARE(decoded.title, playlist.title);
        QCOMPARE(decoded.tracks.size(), 2);
        QCOMPARE(decoded.tracks.at(1).artist, QStringLiteral("Echo Harbor"));
        QCOMPARE(trackFromShared(decoded.tracks.first()).title, QStringLiteral("One"));

        SharedPlaylist fromJson;
        QVERIFY(sharedPlaylistFromJson(sharedPlaylistToJson(playlist), &fromJson, &error));
        QCOMPARE(fromJson.tracks.size(), 2);

        SharedPlaylist failed;
        QVERIFY(!decodeShareLink(QStringLiteral("https://example.com/list"), &failed, &error));
        QVERIFY(!decodeShareLink(QStringLiteral("moodify://playlist/!!!notbase64!!!"), &failed, &error));
        QVERIFY(!sharedPlaylistFromJson(QByteArrayLiteral("{}"), &failed, &error));
    }

    void exportStageAndApplyRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString dbPath = dir.path() + QStringLiteral("/moodify.db");
        const QString profilePath = dir.path() + QStringLiteral("/profile.json");

        {
            LocalLibrary library(dbPath);
            const int playlistId = library.createPlaylist(QStringLiteral("Backup Mix"));
            QVERIFY(playlistId > 0);
            QVERIFY(library.addTrack(playlistId, makeTrack("Kept", "Nova Lane")));
            QVERIFY(library.setLiked(makeTrack("Loved", "Echo Harbor"), true));

            UserProfile profile(profilePath);
            profile.setDisplayName(QStringLiteral("Backup Tester"));
        }
        QSettings().setValue(QStringLiteral("moodify/testBackupKey"), QStringLiteral("present"));

        const QString zipPath = dir.path() + QStringLiteral("/backup.zip");
        {
            LocalLibrary library(dbPath);
            UserProfile profile(profilePath);
            const BackupResult exported = BackupService::exportTo(zipPath, library, profile);
            QVERIFY2(exported.ok, qPrintable(exported.error));
        }
        QVERIFY(QFile::exists(zipPath));

        // Tampered archive must fail staging (manifest SHA-256 check).
        {
            QVector<ZipEntry> entries;
            QString error;
            QFile zipFile(zipPath);
            QVERIFY(zipFile.open(QIODevice::ReadOnly));
            QVERIFY(readStoredZip(zipFile.readAll(), &entries, &error));
            for (ZipEntry &entry : entries) {
                if (entry.name == QLatin1String("moodify.db"))
                    entry.data.append("tamper");
            }
            QByteArray tampered;
            QVERIFY(writeStoredZip(entries, &tampered, &error));
            QFile bad(dir.path() + QStringLiteral("/bad.zip"));
            QVERIFY(bad.open(QIODevice::WriteOnly));
            bad.write(tampered);
            bad.close();
            QVERIFY(!BackupService::stageRestore(bad.fileName()).ok);
        }

        const BackupResult staged = BackupService::stageRestore(zipPath);
        QVERIFY2(staged.ok, qPrintable(staged.error));
        QVERIFY(QFile::exists(BackupService::pendingRestoreDirectory()
                              + QStringLiteral("/pending.json")));

        // Simulate a fresh install: drop the restored settings key, then
        // apply. The restored DB lands in the (test-mode) app-data dir.
        QSettings().remove(QStringLiteral("moodify/testBackupKey"));
        QSettings().sync();
        QVERIFY(BackupService::applyPendingRestoreIfAny());
        QVERIFY(!QFile::exists(BackupService::pendingRestoreDirectory()
                               + QStringLiteral("/pending.json")));

        const QString restoredDb = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + QStringLiteral("/moodify.db");
        QVERIFY2(QFile::exists(restoredDb), qPrintable(restoredDb));
        LocalLibrary restored(restoredDb);
        QCOMPARE(restored.playlists().size(), 1);
        QCOMPARE(restored.playlists().first().trackCount, 1);
        QCOMPARE(restored.likedTracks().size(), 1);
        QCOMPARE(QSettings().value(QStringLiteral("moodify/testBackupKey")).toString(),
                 QStringLiteral("present"));
    }
};

QTEST_GUILESS_MAIN(TestBackup)
#include "tst_backup.moc"
