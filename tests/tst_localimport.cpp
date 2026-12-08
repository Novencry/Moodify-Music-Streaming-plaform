// LocalFileImporter: filename parsing, folder import, .m3u round-trip.
#include "LocalFileImporter.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace moodify;

class TstLocalImport : public QObject
{
    Q_OBJECT

private slots:
    void parsesArtistTitle()
    {
        const Track track =
            LocalFileImporter::trackFromFile(QStringLiteral("C:/music/Adele - Hello.mp3"));
        QCOMPARE(track.artist, QStringLiteral("Adele"));
        QCOMPARE(track.title, QStringLiteral("Hello"));
        QCOMPARE(track.localFile, QStringLiteral("C:/music/Adele - Hello.mp3"));
    }

    void stripsTrackNumber()
    {
        const Track track = LocalFileImporter::trackFromFile(
            QStringLiteral("C:/music/01. Adele - Hello.flac"));
        QCOMPARE(track.artist, QStringLiteral("Adele"));
        QCOMPARE(track.title, QStringLiteral("Hello"));
    }

    void bareTitleGetsUnknownArtist()
    {
        const Track track =
            LocalFileImporter::trackFromFile(QStringLiteral("C:/music/Hello.mp3"));
        QCOMPARE(track.artist, QStringLiteral("Unknown Artist"));
        QCOMPARE(track.title, QStringLiteral("Hello"));
    }

    void audioExtensionCheck()
    {
        QVERIFY(LocalFileImporter::isAudioFile(QStringLiteral("a.MP3")));
        QVERIFY(LocalFileImporter::isAudioFile(QStringLiteral("a.flac")));
        QVERIFY(!LocalFileImporter::isAudioFile(QStringLiteral("a.txt")));
        QVERIFY(!LocalFileImporter::isAudioFile(QStringLiteral("noext")));
    }

    void importFolderScansRecursively()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QFile(dir.filePath(QStringLiteral("b.mp3"))).open(QIODevice::WriteOnly));
        QVERIFY(QDir(dir.path()).mkdir(QStringLiteral("sub")));
        QVERIFY(QFile(dir.filePath(QStringLiteral("sub/a.flac"))).open(QIODevice::WriteOnly));
        QVERIFY(QFile(dir.filePath(QStringLiteral("notes.txt"))).open(QIODevice::WriteOnly));

        const QVector<Track> tracks = LocalFileImporter::importFolder(dir.path());
        QCOMPARE(tracks.size(), 2);
        // Sorted by full path, case-insensitive.
        QVERIFY(tracks.at(0).localFile.endsWith(QStringLiteral("b.mp3")));
        QVERIFY(tracks.at(1).localFile.endsWith(QStringLiteral("a.flac")));
    }

    void m3uRoundTrip()
    {
        Track local;
        local.artist = QStringLiteral("Adele");
        local.title = QStringLiteral("Hello");
        local.durationSec = 295;
        local.localFile = QStringLiteral("C:/music/Adele - Hello.mp3");

        Track remote;
        remote.artist = QStringLiteral("Queen");
        remote.title = QStringLiteral("Bohemian Rhapsody");
        remote.durationSec = 354;

        const QString exported = LocalFileImporter::exportPlaylist(
            {local, remote}, QStringLiteral("Favs"));
        QVERIFY(exported.startsWith(QStringLiteral("#EXTM3U")));

        const QVector<Track> parsed =
            LocalFileImporter::parsePlaylist(exported, QStringLiteral("C:/music"));
        QCOMPARE(parsed.size(), 2);
        QCOMPARE(parsed.at(0).artist, QStringLiteral("Adele"));
        QCOMPARE(parsed.at(0).title, QStringLiteral("Hello"));
        QCOMPARE(parsed.at(0).durationSec, 295);
        QCOMPARE(parsed.at(0).localFile, QStringLiteral("C:/music/Adele - Hello.mp3"));
        QCOMPARE(parsed.at(1).artist, QStringLiteral("Queen"));
        QCOMPARE(parsed.at(1).title, QStringLiteral("Bohemian Rhapsody"));
        QCOMPARE(parsed.at(1).durationSec, 354);
    }

    void m3uRelativePathResolves()
    {
        const QString contents = QStringLiteral(
            "#EXTM3U\n#EXTINF:100,Some Artist - Some Title\nsub/song.mp3\n");
        const QVector<Track> parsed =
            LocalFileImporter::parsePlaylist(contents, QStringLiteral("C:/playlists"));
        QCOMPARE(parsed.size(), 1);
        QCOMPARE(parsed.at(0).artist, QStringLiteral("Some Artist"));
        QCOMPARE(parsed.at(0).title, QStringLiteral("Some Title"));
        QVERIFY(parsed.at(0).localFile.endsWith(QStringLiteral("sub/song.mp3")));
        QVERIFY(parsed.at(0).localFile.startsWith(QStringLiteral("C:/playlists")));
    }
};

QTEST_MAIN(TstLocalImport)
#include "tst_localimport.moc"
