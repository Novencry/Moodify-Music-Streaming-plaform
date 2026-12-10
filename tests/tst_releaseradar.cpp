#include "ReleaseRadar.h"

#include <QtTest>

using namespace moodify;

class TestReleaseRadar : public QObject
{
    Q_OBJECT

private slots:
    void filtersToFollowedArtistsNewestFirst()
    {
        const QStringList followed = {QStringLiteral("Nova Lane"), QStringLiteral("echo harbor")};
        const QVector<SavedAlbum> saved = {
            {QStringLiteral("Old Glow"), QStringLiteral("Nova Lane")},
        };
        const QVector<ReleaseCandidate> candidates = {
            {QStringLiteral("Stranger Album"), QStringLiteral("Someone Else"), {}, 2026},
            {QStringLiteral("Old Glow"), QStringLiteral("Nova Lane"), {}, 2020}, // saved
            {QStringLiteral("Neon Tide"), QStringLiteral("nova lane"), {}, 2024},
            {QStringLiteral("Midnight Sun"), QStringLiteral("Echo Harbor"), {}, 2026},
            {QStringLiteral("Neon Tide"), QStringLiteral("Nova Lane"), {}, 2024}, // dup
            {QStringLiteral(" "), QStringLiteral("Nova Lane"), {}, 2026}, // empty title
        };

        const QVector<ReleaseRadarItem> radar = buildReleaseRadar(followed, saved, candidates);
        QCOMPARE(radar.size(), 2);
        QCOMPARE(radar.at(0).title, QStringLiteral("Midnight Sun"));
        QCOMPARE(radar.at(0).year, 2026);
        QCOMPARE(radar.at(1).title, QStringLiteral("Neon Tide"));
    }

    void limitAndEmptyInputs()
    {
        const QVector<ReleaseRadarItem> none = buildReleaseRadar({}, {}, {});
        QVERIFY(none.isEmpty());

        const QStringList followed = {QStringLiteral("A")};
        const QVector<ReleaseCandidate> candidates = {
            {QStringLiteral("One"), QStringLiteral("A"), {}, 2024},
            {QStringLiteral("Two"), QStringLiteral("A"), {}, 2025},
            {QStringLiteral("Three"), QStringLiteral("A"), {}, 2023},
        };
        const QVector<ReleaseRadarItem> limited = buildReleaseRadar(followed, {}, candidates, 2);
        QCOMPARE(limited.size(), 2);
        QCOMPARE(limited.at(0).title, QStringLiteral("Two"));
        QVERIFY(buildReleaseRadar({}, {}, candidates).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestReleaseRadar)
#include "tst_releaseradar.moc"
