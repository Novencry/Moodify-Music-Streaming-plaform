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
};

QTEST_GUILESS_MAIN(TestYtDlpQuality)
#include "tst_ytdlpquality.moc"
