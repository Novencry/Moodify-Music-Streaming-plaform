#include "SpotifyDownloader.h"

#include <QtTest>

using namespace moodify;

class TestSpotifyDownloader : public QObject
{
    Q_OBJECT

private slots:
    void officialSearchTargetsYouTubeMusicSongs()
    {
        const QString url = SpotifyDownloader::officialSearchUrl(
            {QStringLiteral("Blinding Lights"), QStringLiteral("The Weeknd"), 200});
        QVERIFY(url.startsWith(QStringLiteral("https://music.youtube.com/search?q=")));
        QVERIFY(url.endsWith(QStringLiteral("#songs")));
        QVERIFY(url.contains(QStringLiteral("The%20Weeknd%20-%20Blinding%20Lights")));
    }

    void titleMatchesOnlyTheSameRecording()
    {
        const QString spotify = QStringLiteral("Blinding Lights");
        QVERIFY(SpotifyDownloader::titleMatches(QStringLiteral("Blinding Lights"), spotify));
        // Real YouTube Music "songs" hits for this query that are not the song.
        QVERIFY(!SpotifyDownloader::titleMatches(QStringLiteral("Blinding Lights (Techno)"), spotify));
        QVERIFY(!SpotifyDownloader::titleMatches(
            QStringLiteral("Blinding Lights - Cover Español (feat. Ms. Icecream)"), spotify));
        QVERIFY(!SpotifyDownloader::titleMatches(
            QStringLiteral("Blinding Lights (Originally Performed by The Weeknd) (Instrumental Version)"),
            spotify));
        QVERIFY(!SpotifyDownloader::titleMatches(
            QStringLiteral("Blinding Lights (Official Music Video)"), spotify));
        QVERIFY(!SpotifyDownloader::titleMatches(QStringLiteral("Save Your Tears"), spotify));
        // Same recording, decorated differently by each service.
        QVERIFY(SpotifyDownloader::titleMatches(QStringLiteral("Let It Be (Remastered 2009)"),
                                                QStringLiteral("Let It Be - Remastered 2009")));
        QVERIFY(SpotifyDownloader::titleMatches(QStringLiteral("Levitating (Radio Edit)"),
                                                QStringLiteral("Levitating - Radio Edit")));
        QVERIFY(SpotifyDownloader::titleMatches(QStringLiteral("Beyoncé Song"),
                                                QStringLiteral("Beyonce Song")));
        QVERIFY(!SpotifyDownloader::titleMatches(QStringLiteral("Anything"), QString()));
    }

    void officialMatchNeedsArtistAndLength()
    {
        const SpotifyTrackMeta meta{QStringLiteral("Blinding Lights"), QStringLiteral("The Weeknd"), 200};
        using C = SpotifyDownloader::OfficialCandidate;
        // Official track upload: 202 s vs Spotify's 200 s.
        QVERIFY(SpotifyDownloader::isOfficialMatch(
            C{QStringLiteral("J7p4bzqLvCw"), QStringLiteral("Blinding Lights"), QStringLiteral("The Weeknd"), 202},
            meta, 200));
        // Music video of the same song: intro/outro make it longer.
        QVERIFY(!SpotifyDownloader::isOfficialMatch(
            C{QStringLiteral("4NRXx6U8ABQ"), QStringLiteral("Blinding Lights"), QStringLiteral("The Weeknd"), 262},
            meta, 200));
        // Another artist's upload with the same title.
        QVERIFY(!SpotifyDownloader::isOfficialMatch(
            C{QStringLiteral("sTugUINKsM4"), QStringLiteral("Blinding Lights"), QStringLiteral("Astech - Topic"), 200},
            meta, 200));
        // Topic channel name and featured artists still count.
        QVERIFY(SpotifyDownloader::isOfficialMatch(
            C{QStringLiteral("J7p4bzqLvCw"), QStringLiteral("Blinding Lights"), QStringLiteral("The Weeknd - Topic"), 200},
            {QStringLiteral("Blinding Lights"), QStringLiteral("The Weeknd, Rosalía"), 200}, 200));
        // Unknown length on either side: title and artist decide.
        QVERIFY(SpotifyDownloader::isOfficialMatch(
            C{QStringLiteral("J7p4bzqLvCw"), QStringLiteral("Blinding Lights"), QStringLiteral("The Weeknd"), 0},
            meta, 200));
        QVERIFY(SpotifyDownloader::isOfficialMatch(
            C{QStringLiteral("J7p4bzqLvCw"), QStringLiteral("Blinding Lights"), QStringLiteral("The Weeknd"), 202},
            meta, 0));
        // A channel whose name is only part of the Spotify artist is not it.
        QVERIFY(!SpotifyDownloader::isOfficialMatch(
            C{QStringLiteral("aaaaaaaaaaa"), QStringLiteral("Kings & Queens"), QStringLiteral("Ava"), 162},
            {QStringLiteral("Kings & Queens"), QStringLiteral("Ava Max"), 162}, 162));
        // Missing artist on the candidate is not proof.
        QVERIFY(!SpotifyDownloader::isOfficialMatch(
            C{QStringLiteral("J7p4bzqLvCw"), QStringLiteral("Blinding Lights"), QString(), 200}, meta, 200));
    }

    void existingDownloadFindsAnyAudioContainer()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString mp3 = dir.filePath(QStringLiteral("Artist - Song [Live].mp3"));
        QCOMPARE(SpotifyDownloader::existingDownload(mp3), QString());
        // Leftovers and thumbnails are not a finished download.
        for (const char *name : {"Artist - Song [Live].webm.part", "Artist - Song [Live].webp",
                                 "Artist - Song [Live] (2).m4a"}) {
            QFile f(dir.filePath(QString::fromLatin1(name)));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        QCOMPARE(SpotifyDownloader::existingDownload(mp3), QString());
        // No ffmpeg: yt-dlp kept the source container.
        QFile webm(dir.filePath(QStringLiteral("Artist - Song [Live].webm")));
        QVERIFY(webm.open(QIODevice::WriteOnly));
        webm.close();
        QCOMPARE(SpotifyDownloader::existingDownload(mp3), webm.fileName());
        QFile mp3File(mp3);
        QVERIFY(mp3File.open(QIODevice::WriteOnly));
        mp3File.close();
        QCOMPARE(SpotifyDownloader::existingDownload(mp3), mp3);
    }

    void fileNamesAreSafeForWindowsAndYtDlp()
    {
        QCOMPARE(SpotifyDownloader::sanitizeFilename(QStringLiteral("AC/DC: Back?")),
                 QStringLiteral("AC_DC_ Back_"));
        QCOMPARE(SpotifyDownloader::sanitizeFilename(QStringLiteral("Con")), QStringLiteral("Con_"));
        QCOMPARE(SpotifyDownloader::sanitizeFilename(QStringLiteral("nul")), QStringLiteral("nul_"));
        QCOMPARE(SpotifyDownloader::sanitizeFilename(QStringLiteral("Console")),
                 QStringLiteral("Console"));
        // yt-dlp would expand %(title)s; doubled % stays literal.
        QCOMPARE(SpotifyDownloader::outputTemplateFor(QStringLiteral("C:/Music/50% Off/A - 100%(title)s")),
                 QStringLiteral("C:/Music/50%% Off/A - 100%%(title)s.%(ext)s"));
    }

    void parsesPrintedInfoLines()
    {
        const QByteArray out =
            "J7p4bzqLvCw\t202\tThe Weeknd\tThe Weeknd\tBlinding Lights\n"
            "sTugUINKsM4\t105.0\tNA\tAstech - Topic\tBlinding Lights (Techno)\r\n"
            "ERROR: [youtube] xxxxxxxxxxx: Video unavailable\n"
            "short\t1\t2\n";
        const auto infos = SpotifyDownloader::parseOfficialInfo(out);
        QCOMPARE(infos.size(), 2);
        QCOMPARE(infos.at(0).videoId, QStringLiteral("J7p4bzqLvCw"));
        QCOMPARE(infos.at(0).durationSec, 202);
        QCOMPARE(infos.at(0).artist, QStringLiteral("The Weeknd"));
        QCOMPARE(infos.at(0).title, QStringLiteral("Blinding Lights"));
        QCOMPARE(infos.at(1).durationSec, 105);
        QCOMPARE(infos.at(1).artist, QStringLiteral("Astech - Topic"));
        QCOMPARE(infos.at(1).title, QStringLiteral("Blinding Lights (Techno)"));
    }
};

QTEST_GUILESS_MAIN(TestSpotifyDownloader)
#include "tst_spotifydownloader.moc"
