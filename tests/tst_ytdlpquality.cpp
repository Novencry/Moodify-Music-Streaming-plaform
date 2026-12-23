#include "YtDlp.h"
#include "LeadingSilence.h"

#include <QtTest>

using namespace moodify;

class TestYtDlpQuality : public QObject
{
    Q_OBJECT

private slots:
    void leadingSilenceIsSkippedOnlyWhenShortAndAtTheStart()
    {
        using moodify::LeadingSilence::skipFromSilenceDetect;
        // Typical YouTube gap: 0.612 s of dead air, land 50 ms before the sound.
        QCOMPARE(skipFromSilenceDetect(QStringLiteral(
                     "[silencedetect @ 0x1] silence_start: 0\n"
                     "[silencedetect @ 0x1] silence_end: 0.612 | silence_duration: 0.612\n")),
                 562);
        QCOMPARE(skipFromSilenceDetect(QStringLiteral("silence_start: -0.000023\nsilence_end: 0.4 | x\n")), 350);
        // A pause later in the song is music.
        QCOMPARE(skipFromSilenceDetect(QStringLiteral("silence_start: 1.2\nsilence_end: 1.5 | x\n")), 0);
        // Silent for the whole analyzed window: a deliberate long intro.
        QCOMPARE(skipFromSilenceDetect(QStringLiteral("silence_start: 0\n")), 0);
        // Longer than 3 s: part of the song.
        QCOMPARE(skipFromSilenceDetect(QStringLiteral("silence_start: 0\nsilence_end: 3.5 | x\n")), 0);
        // Too short to be worth a seek.
        QCOMPARE(skipFromSilenceDetect(QStringLiteral("silence_start: 0\nsilence_end: 0.1 | x\n")), 0);
        // No silence found (quiet but audible intro).
        QCOMPARE(skipFromSilenceDetect(QString()), 0);
    }

    void onlyDownloadedYouTubeSongsAreTrimmed()
    {
        using moodify::LeadingSilence::isDownloadedSong;
        QVERIFY(isDownloadedSong(YtDlp::cacheDir() + QStringLiteral("/dQw4w9WgXcQ.webm")));
        QVERIFY(isDownloadedSong(YtDlp::offlineDir() + QStringLiteral("/dQw4w9WgXcQ.m4a")));
        QVERIFY(!isDownloadedSong(YtDlp::cacheDir() + QStringLiteral("/My Song.mp3")));
        QVERIFY(!isDownloadedSong(QDir::homePath() + QStringLiteral("/Music/dQw4w9WgXcQ.mp3")));
        QVERIFY(!isDownloadedSong(QStringLiteral("https://example.com/dQw4w9WgXcQ.mp3")));
        QVERIFY(!isDownloadedSong(QString()));
    }

    void qualityMapsToAbrBands()
    {
        // Automatic: unconstrained best audio.
        QCOMPARE(YtDlp::audioFormatForQuality(0),
                 QStringLiteral("bestaudio[ext=m4a]/bestaudio/best"));
        // Low caps at ~64 kbps.
        QVERIFY(YtDlp::audioFormatForQuality(1).contains(QStringLiteral("abr<=64")));
        // Normal caps at ~128 kbps.
        QVERIFY(YtDlp::audioFormatForQuality(2).contains(QStringLiteral("abr<=128")));
        // High caps at ~192 kbps.
        QVERIFY(YtDlp::audioFormatForQuality(3).contains(QStringLiteral("abr<=192")));
        // Very High prefers a >=192 kbps m4a.
        QVERIFY(YtDlp::audioFormatForQuality(4).contains(QStringLiteral("abr>=192")));
        // Out-of-range indexes clamp instead of producing garbage.
        QCOMPARE(YtDlp::audioFormatForQuality(-3), YtDlp::audioFormatForQuality(0));
        QCOMPARE(YtDlp::audioFormatForQuality(99), YtDlp::audioFormatForQuality(4));
    }

    void cachedAudioMeetsTheCurrentQuality()
    {
        const QString id = QStringLiteral("abc123");
        const auto pick = [&](const QStringList &files, int quality) {
            return YtDlp::pickCachedAudio(files, id, YtDlp::qualityTier(quality));
        };

        // Automatic follows measured bandwidth (unmeasured starts at High).
        QCOMPARE(YtDlp::qualityTier(0), YtDlp::adaptiveTierForBandwidth(YtDlp::measuredBandwidthBps()));
        QCOMPARE(YtDlp::adaptiveTierForBandwidth(0), 3);
        QCOMPARE(YtDlp::adaptiveTierForBandwidth(500 * 1024), 1);
        QCOMPARE(YtDlp::adaptiveTierForBandwidth(1.5 * 1024 * 1024), 2);
        QCOMPARE(YtDlp::adaptiveTierForBandwidth(4 * 1024 * 1024), 3);
        QCOMPARE(YtDlp::adaptiveTierForBandwidth(20 * 1024 * 1024), 4);
        // New downloads carry their tier in the name.
        QCOMPARE(YtDlp::audioFileTag(2), QStringLiteral("q2"));

        // A Low download is not good enough once Very High is chosen.
        QCOMPARE(pick({QStringLiteral("abc123.q1.m4a")}, 4), QString());
        // A higher-tier file is reused for a lower setting (no data spent).
        QCOMPARE(pick({QStringLiteral("abc123.q4.m4a")}, 1), QStringLiteral("abc123.q4.m4a"));
        // The best of several cached tiers wins.
        QCOMPARE(pick({QStringLiteral("abc123.q2.m4a"), QStringLiteral("abc123.q3.webm")}, 2),
                 QStringLiteral("abc123.q3.webm"));
        // Untagged files from older builds are still served.
        QCOMPARE(pick({QStringLiteral("abc123.m4a")}, 4), QStringLiteral("abc123.m4a"));
        // Partial downloads, per-format leftovers, video files and other ids never count.
        QCOMPARE(pick({QStringLiteral("abc123.q4.m4a.part"), QStringLiteral("abc123.q4.f251.webm"),
                       QStringLiteral("abc123.video.avc.mp4"), QStringLiteral("abc123.f140.m4a"),
                       QStringLiteral("abc1234.q4.m4a"), QStringLiteral("abc123.q4.m4a.ytdl")},
                      1),
                 QString());
        // The cycle's id parsing still sees the bare id.
        QCOMPARE(YtDlp::cacheIdForFileName(QStringLiteral("abc123.q3.m4a")), id);
    }

    void searchMatchRejectsDifferentVersions()
    {
        const auto hit = [](const char *id, double seconds) {
            return YtSearchCandidate{QString::fromLatin1(id), QString(), seconds};
        };

        // 210 s song: tolerance is max(15 s, 10%) = 21 s.
        const int expected = 210;
        // Extended mix first, the real one second: fall back to the second.
        QCOMPARE(YtDlp::pickSearchMatch({hit("ext", 420), hit("good", 214), hit("live", 300)},
                                        expected),
                 1);
        // The first hit is fine: keep search order, do not chase a closer one.
        QCOMPARE(YtDlp::pickSearchMatch({hit("a", 225), hit("b", 210)}, expected), 0);
        // Edges of the window: exactly 21 s off passes, 22 s does not.
        QCOMPARE(YtDlp::pickSearchMatch({hit("edge", 231)}, expected), 0);
        QCOMPARE(YtDlp::pickSearchMatch({hit("out", 232)}, expected), -1);
        QCOMPARE(YtDlp::pickSearchMatch({hit("edge", 189)}, expected), 0);
        QCOMPARE(YtDlp::pickSearchMatch({hit("out", 188)}, expected), -1);
        // Short songs use the 15 s floor, long ones 10%.
        QCOMPARE(YtDlp::pickSearchMatch({hit("s", 75)}, 60), 0);
        QCOMPARE(YtDlp::pickSearchMatch({hit("s", 76)}, 60), -1);
        QCOMPARE(YtDlp::pickSearchMatch({hit("l", 1100)}, 1000), 0);
        QCOMPARE(YtDlp::pickSearchMatch({hit("l", 1101)}, 1000), -1);
        // Nothing fits: no pick, so the caller reports a failure.
        QCOMPARE(YtDlp::pickSearchMatch({hit("x", 420), hit("y", 90)}, expected), -1);
        // An unmeasured hit is a last resort behind any measured fit.
        QCOMPARE(YtDlp::pickSearchMatch({hit("none", 0), hit("good", 205)}, expected), 1);
        QCOMPARE(YtDlp::pickSearchMatch({hit("none", 0), hit("ext", 420)}, expected), 0);
        // Unknown expected length: no filtering, first hit wins.
        QCOMPARE(YtDlp::pickSearchMatch({hit("a", 999), hit("b", 10)}, 0), 0);
        QCOMPARE(YtDlp::pickSearchMatch({}, 0), -1);
        QCOMPARE(YtDlp::pickSearchMatch({}, expected), -1);
    }

    void emptySearchFallsBackWithoutOneTitleWord()
    {
        // YouTube returns nothing for "Lil Tjay - Sex Sounds" logged out,
        // but "Lil Tjay Sounds" finds the official upload.
        Track track;
        track.artist = QStringLiteral("Lil Tjay");
        track.title = QStringLiteral("Sex Sounds");
        QCOMPARE(YtDlp::fallbackSearchQueries(track),
                 QStringList({QStringLiteral("Lil Tjay sounds"), QStringLiteral("Lil Tjay sex")}));

        // Bracketed parts are not title words; the year is the last resort.
        track.title = QStringLiteral("Naked (Remastered)");
        track.year = 2018;
        QCOMPARE(YtDlp::fallbackSearchQueries(track),
                 QStringList({QStringLiteral("Lil Tjay naked 2018")}));

        // At most three single-word drops.
        track.title = QStringLiteral("One Two Three Four Five");
        track.year = 0;
        QCOMPARE(YtDlp::fallbackSearchQueries(track).size(), 3);

        track.title = QStringLiteral("(Intro)");
        QVERIFY(YtDlp::fallbackSearchQueries(track).isEmpty());
    }

    void fallbackHitsMustNameTheWholeTitle()
    {
        const QVector<YtSearchCandidate> hits{
            {QStringLiteral("a"), QStringLiteral("Lil Tjay - Sex Sounds (Official Video)"), 174},
            {QStringLiteral("b"), QStringLiteral("Pop Smoke - Mood Swings ft. Lil Tjay"), 255},
            {QStringLiteral("c"), QStringLiteral("LIL TJAY – SEX SOUNDS [Lyrics]"), 163},
            {QStringLiteral("d"), QStringLiteral("Lil Tjay - Sounds of the Bronx"), 160},
        };
        const QVector<YtSearchCandidate> kept =
            YtDlp::withTitleWords(hits, QStringLiteral("Sex Sounds"));
        QCOMPARE(kept.size(), 2);
        QCOMPARE(kept.at(0).videoId, QStringLiteral("a"));
        QCOMPARE(kept.at(1).videoId, QStringLiteral("c"));
        // "(feat. X)" in the song title is not required in the hit.
        QCOMPARE(YtDlp::withTitleWords(hits, QStringLiteral("Sex Sounds (feat. Nobody)")).size(), 2);
    }
};

QTEST_GUILESS_MAIN(TestYtDlpQuality)
#include "tst_ytdlpquality.moc"
