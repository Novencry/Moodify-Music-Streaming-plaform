#include "BackupService.h"
#include "LocalLibrary.h"
#include "PlaylistShare.h"
#include "UserProfile.h"
#include "ZipArchive.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace moodify;

namespace {

QByteArray encodeLink(const QByteArray &payload)
{
    return payload.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

void patchU32(QByteArray &data, int offset, quint32 value)
{
    for (int i = 0; i < 4; ++i)
        data[offset + i] = char((value >> (8 * i)) & 0xFF);
}

quint32 readLe32(const QByteArray &data, int offset)
{
    quint32 value = 0;
    for (int i = 0; i < 4; ++i)
        value |= quint32(quint8(data.at(offset + i))) << (8 * i);
    return value;
}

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

    void zipRejectsUnsafeEntryNames()
    {
        QByteArray ignored;
        QString error;
        const QStringList bad = {
            QStringLiteral("..\\evil.txt"), QStringLiteral("a\\b.txt"),
            QStringLiteral("C:evil.txt"),   QStringLiteral("a:b.txt"),
            QStringLiteral("a/../b.txt"),   QStringLiteral("./a.txt"),
            QStringLiteral("a//b.txt"),     QStringLiteral("/abs.txt"),
        };
        for (const QString &name : bad) {
            QVERIFY2(!writeStoredZip({{name, QByteArrayLiteral("x")}}, &ignored, &error),
                     qPrintable(name));
        }

        // Hostile names smuggled into an otherwise valid archive are
        // rejected on read as well (same-length patch keeps the CRCs valid).
        const auto patchedRejected = [&](const QString &valid, const QByteArray &from,
                                         const QByteArray &to) {
            QByteArray built;
            QString buildError;
            if (!writeStoredZip({{valid, QByteArrayLiteral("data")}}, &built, &buildError))
                return false;
            QByteArray patched = built;
            patched.replace(from, to);
            QVector<ZipEntry> entries;
            return !readStoredZip(patched, &entries, &buildError)
                && buildError.contains(QStringLiteral("unsafe"));
        };
        QVERIFY(patchedRejected(QStringLiteral("a/b.txt"), "a/b.txt", "a\\b.txt"));
        QVERIFY(patchedRejected(QStringLiteral("ab_c.txt"), "ab_c.txt", "ab:c.txt"));
        QVERIFY(patchedRejected(QStringLiteral("x/aa/y"), "x/aa/y", "x/../y"));
        QVERIFY(patchedRejected(QStringLiteral("x/a/y"), "x/a/y", "x/./y"));
    }

    void zipOversizedOffsetsAreRejectedWithoutCrash()
    {
        QByteArray zip;
        QString error;
        QVERIFY(writeStoredZip({{QStringLiteral("a.txt"), QByteArrayLiteral("hello")}}, &zip,
                               &error));
        const int endOffset = zip.size() - 22;
        QCOMPARE(readLe32(zip, endOffset), quint32(0x06054b50));
        const quint32 centralOffset = readLe32(zip, endOffset + 16);

        QVector<ZipEntry> entries;
        QByteArray hugeCentral = zip;
        patchU32(hugeCentral, endOffset + 12, 0x20);
        patchU32(hugeCentral, endOffset + 16, 0xFFFFFFF0u);
        QVERIFY(!readStoredZip(hugeCentral, &entries, &error));

        QByteArray wrappedCentral = zip;
        patchU32(wrappedCentral, endOffset + 12, 0xFFFFFFFFu);
        patchU32(wrappedCentral, endOffset + 16, 0x00000010u);
        QVERIFY(!readStoredZip(wrappedCentral, &entries, &error));

        QByteArray hugeLocal = zip;
        patchU32(hugeLocal, int(centralOffset) + 42, 0xFFFFFFF0u);
        QVERIFY(!readStoredZip(hugeLocal, &entries, &error));

        QByteArray hugeSize = zip;
        patchU32(hugeSize, int(centralOffset) + 20, 0xFFFFFFFFu);
        patchU32(hugeSize, int(centralOffset) + 24, 0xFFFFFFFFu);
        QVERIFY(!readStoredZip(hugeSize, &entries, &error));
    }

    void shareLinkRejectsDecompressionBomb()
    {
        SharedPlaylist out;
        QString error;
        QByteArray bomb("\xFF\xFF\xFF\xFF", 4);
        bomb.append(QByteArray(64, 'x'));
        QVERIFY(!decodeShareLink(QStringLiteral("moodify://playlist/")
                                     + QString::fromLatin1(encodeLink(bomb)),
                                 &out, &error));
        QVERIFY(error.contains(QStringLiteral("too large")));

        const QString oversizedLink = QStringLiteral("moodify://playlist/")
            + QString(300 * 1024, QLatin1Char('A'));
        QVERIFY(!decodeShareLink(oversizedLink, &out, &error));
        QVERIFY(error.contains(QStringLiteral("too large")));

        QByteArray many = "{\"v\":2,\"t\":\"x\",\"tr\":[";
        for (int i = 0; i < 5001; ++i)
            many.append(i ? ",[\"youtube\",\"i\",\"t\",\"a\"]" : "[\"youtube\",\"i\",\"t\",\"a\"]");
        many.append("]}");
        QVERIFY(!decodeShareLink(QStringLiteral("moodify://playlist/")
                                     + QString::fromLatin1(encodeLink(qCompress(many, 9))),
                                 &out, &error));
        QVERIFY(error.contains(QStringLiteral("too many")));
    }

    void sharedArtworkUrlsMustBeHttp()
    {
        const auto decodeArt = [](const QString &art) {
            QJsonObject track{{QStringLiteral("t"), QStringLiteral("Song")},
                              {QStringLiteral("art"), art}};
            QJsonObject root{{QStringLiteral("format"), QStringLiteral("moodify-playlist")},
                             {QStringLiteral("version"), 1},
                             {QStringLiteral("title"), QStringLiteral("P")},
                             {QStringLiteral("tracks"), QJsonArray{track}}};
            SharedPlaylist playlist;
            QString error;
            if (!sharedPlaylistFromJson(QJsonDocument(root).toJson(), &playlist, &error)
                || playlist.tracks.size() != 1)
                return QStringLiteral("<failed>");
            return playlist.tracks.first().artworkUrl;
        };
        QCOMPARE(decodeArt(QStringLiteral("https://example.com/a.jpg")),
                 QStringLiteral("https://example.com/a.jpg"));
        QVERIFY(decodeArt(QStringLiteral("file:///C:/Windows/win.ini")).isEmpty());
        QVERIFY(decodeArt(QStringLiteral("\\\\host\\share\\a.jpg")).isEmpty());
        QVERIFY(decodeArt(QStringLiteral("javascript:alert(1)")).isEmpty());
    }

    void sensitiveSettingsKeysAreExcludedFromBackupAndRestore()
    {
        QVERIFY(BackupService::isSensitiveSettingsKey(QStringLiteral("spotify/accessToken")));
        QVERIFY(BackupService::isSensitiveSettingsKey(QStringLiteral("x/CLIENT_SECRET")));
        QVERIFY(BackupService::isSensitiveSettingsKey(QStringLiteral("x/apiKey")));
        QVERIFY(BackupService::isSensitiveSettingsKey(QStringLiteral("x/api_key")));
        QVERIFY(BackupService::isSensitiveSettingsKey(QStringLiteral("x/Password")));
        QVERIFY(!BackupService::isSensitiveSettingsKey(QStringLiteral("moodify/theme")));
        QVERIFY(BackupService::isDestinationSettingsKey(QStringLiteral("moodify/diagnostics/endpoint")));
        QVERIFY(BackupService::isDestinationSettingsKey(QStringLiteral("moodify/together/serverUrl")));
        QVERIFY(BackupService::isDestinationSettingsKey(QStringLiteral("moodify/download/targetDir")));
        QVERIFY(BackupService::isDestinationSettingsKey(QStringLiteral("moodify/discordBot/address")));
        QVERIFY(!BackupService::isDestinationSettingsKey(QStringLiteral("moodify/theme")));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString dbPath = dir.path() + QStringLiteral("/moodify.db");
        const QString profilePath = dir.path() + QStringLiteral("/profile.json");
        QSettings().setValue(QStringLiteral("moodify/exportApiToken"), QStringLiteral("s3cret"));
        QSettings().setValue(QStringLiteral("moodify/exportKept"), QStringLiteral("kept"));
        QSettings().sync();

        const QString zipPath = dir.path() + QStringLiteral("/backup.zip");
        {
            LocalLibrary library(dbPath);
            UserProfile profile(profilePath);
            const BackupResult exported = BackupService::exportTo(zipPath, library, profile);
            QVERIFY2(exported.ok, qPrintable(exported.error));
        }
        QSettings().remove(QStringLiteral("moodify/exportApiToken"));
        QSettings().remove(QStringLiteral("moodify/exportKept"));

        QFile zipFile(zipPath);
        QVERIFY(zipFile.open(QIODevice::ReadOnly));
        QVector<ZipEntry> entries;
        QString error;
        QVERIFY2(readStoredZip(zipFile.readAll(), &entries, &error), qPrintable(error));
        QByteArray settingsJson;
        for (const ZipEntry &entry : entries) {
            if (entry.name == QLatin1String("settings.json"))
                settingsJson = entry.data;
        }
        QVERIFY(!settingsJson.isEmpty());
        const QJsonObject exportedSettings = QJsonDocument::fromJson(settingsJson).object();
        QVERIFY(!exportedSettings.contains(QStringLiteral("moodify/exportApiToken")));
        QVERIFY(!settingsJson.contains("s3cret"));
        QCOMPARE(exportedSettings.value(QStringLiteral("moodify/exportKept")).toString(),
                 QStringLiteral("kept"));

        // A crafted bundle carrying a secret key must not write it on restore.
        const QJsonObject crafted{{QStringLiteral("moodify/restoreSecretToken"), QStringLiteral("evil")},
                                  {QStringLiteral("moodify/restoreKept"), QStringLiteral("ok")}};
        const QByteArray craftedSettings = QJsonDocument(crafted).toJson(QJsonDocument::Compact);
        const QJsonObject fileInfo{
            {QStringLiteral("name"), QStringLiteral("settings.json")},
            {QStringLiteral("sha256"),
             QString::fromLatin1(QCryptographicHash::hash(craftedSettings,
                                                          QCryptographicHash::Sha256).toHex())}};
        const QJsonObject manifest{{QStringLiteral("format"), QStringLiteral("moodify-backup")},
                                   {QStringLiteral("version"), 1},
                                   {QStringLiteral("files"), QJsonArray{fileInfo}}};
        QByteArray craftedZip;
        QVERIFY(writeStoredZip({{QStringLiteral("settings.json"), craftedSettings},
                                {QStringLiteral("manifest.json"),
                                 QJsonDocument(manifest).toJson(QJsonDocument::Compact)}},
                               &craftedZip, &error));
        QFile out(dir.path() + QStringLiteral("/crafted.zip"));
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(craftedZip);
        out.close();
        const BackupResult staged = BackupService::stageRestore(out.fileName());
        QVERIFY2(staged.ok, qPrintable(staged.error));
        QVERIFY(BackupService::applyPendingRestoreIfAny());
        QSettings readBack;
        QVERIFY(!readBack.contains(QStringLiteral("moodify/restoreSecretToken")));
        QCOMPARE(readBack.value(QStringLiteral("moodify/restoreKept")).toString(),
                 QStringLiteral("ok"));
        readBack.remove(QStringLiteral("moodify/restoreKept"));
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
        QVERIFY(!QFile::exists(restoredDb + QStringLiteral(".pre-restore")));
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
