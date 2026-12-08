#include "YtDlp.h"

#include <QtTest>

using namespace moodify;

class TestYtDlpQuality : public QObject
{
    Q_OBJECT

private slots:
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
};

QTEST_GUILESS_MAIN(TestYtDlpQuality)
#include "tst_ytdlpquality.moc"
