#include "AudioFeatures.h"
#include "DjNarration.h"
#include "DjSession.h"

#include <QStandardPaths>
#include <QtTest>

#include <cmath>

using namespace moodify;

namespace {

Track makeTrack(const QString &title, const QString &artist, const QString &genre = {})
{
    Track track;
    track.source = TrackSource::YouTube;
    track.id = QStringLiteral("yt-") + title;
    track.title = title;
    track.artist = artist;
    track.genre = genre;
    track.durationSec = 200;
    return track;
}

PersonalizationInputs fixtureInputs()
{
    PersonalizationInputs inputs;
    inputs.nowSecs = 1736500000;
    inputs.catalogTracks = {
        makeTrack("Rainy Window", "Nova Lane", QStringLiteral("soul ballad")),
        makeTrack("Highway Run", "Echo Harbor", QStringLiteral("upbeat rock")),
        makeTrack("Beast Mode", "Iron Wake", QStringLiteral("metal electronic")),
        makeTrack("Quiet Focus", "Paper Planes", QStringLiteral("ambient lofi")),
    };
    inputs.libraryTracks = inputs.catalogTracks;
    return inputs;
}

QVector<float> sineSignal(double frequencyHz, double seconds, int sampleRate = 22050,
                          double amplitude = 0.5)
{
    QVector<float> samples(static_cast<int>(seconds * sampleRate));
    const double step = 2.0 * 3.14159265358979323846 * frequencyHz / sampleRate;
    for (int i = 0; i < samples.size(); ++i)
        samples[i] = static_cast<float>(amplitude * std::sin(step * i));
    return samples;
}

} // namespace

class TestAiFeatures : public QObject
{
    Q_OBJECT

private slots:
    // Keeps the DJ clock from looking up the IP time zone over the network.
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void djSetsAreThematicAndDeduped()
    {
        PersonalizationInputs inputs;
        inputs.nowSecs = 1736500000;
        const Track rainy = makeTrack("Rainy Window", "Nova Lane", QStringLiteral("soul ballad"));
        const Track highway = makeTrack("Highway Run", "Echo Harbor", QStringLiteral("upbeat rock"));
        const Track beast = makeTrack("Beast Mode", "Iron Wake", QStringLiteral("metal electronic"));
        const Track oldFavorite = makeTrack("Old Favorite", "Nova Lane");
        const Track ancient = makeTrack("Ancient One", "Echo Harbor");
        const Track golden = makeTrack("Golden Oldie", "Iron Wake");
        const Track deepCut = makeTrack("Nova Deep Cut", "Nova Lane");

        const auto top = [](const Track &track, int plays, qint64 lastPlayed) {
            TopTrack entry;
            entry.track = track;
            entry.plays = plays;
            entry.listenedSec = plays * 120;
            entry.lastPlayed = lastPlayed;
            return entry;
        };
        inputs.topTracks30d = {top(rainy, 30, inputs.nowSecs - 86400),
                               top(highway, 12, inputs.nowSecs - 2 * 86400),
                               top(beast, 8, inputs.nowSecs - 3 * 86400)};
        inputs.topTracksAllTime = {top(rainy, 30, inputs.nowSecs - 86400),
                                   top(oldFavorite, 9, inputs.nowSecs - 90 * 86400),
                                   top(ancient, 20, inputs.nowSecs - 120 * 86400),
                                   top(golden, 15, inputs.nowSecs - 80 * 86400)};
        inputs.topArtists30d = {{QStringLiteral("Nova Lane"), 30, 3600},
                                {QStringLiteral("Echo Harbor"), 12, 1440}};
        inputs.history = {rainy, highway};
        inputs.libraryTracks = {rainy, highway, beast, oldFavorite, ancient, golden, deepCut};
        inputs.catalogTracks = inputs.libraryTracks;

        DjSessionInputs sessionInputs;
        sessionInputs.personal = inputs;
        const QVector<DjSet> sets = buildDjSets(sessionInputs);
        QVERIFY(!sets.isEmpty());

        QSet<QString> seen;
        for (const DjSet &set : sets) {
            QVERIFY(set.tracks.size() >= 2);
            QVERIFY(set.tracks.size() <= 4);
            QVERIFY(!set.reasonTag.isEmpty());
            for (const Track &track : set.tracks) {
                QVERIFY(!seen.contains(trackKey(track)));
                seen.insert(trackKey(track));
            }
        }
        // The on-repeat set leads with the most-played recent track.
        QCOMPARE(sets.first().reasonTag, QStringLiteral("on_repeat"));
        QCOMPARE(sets.first().tracks.first().title, QStringLiteral("Rainy Window"));
    }

    void djSkipPenaltyDropsTheme()
    {
        PersonalizationInputs inputs = fixtureInputs();
        inputs.topTracks30d = {TopTrack{makeTrack("Rainy Window", "Nova Lane"), 30, 3600,
                                        inputs.nowSecs - 86400},
                               TopTrack{makeTrack("Highway Run", "Echo Harbor"), 12, 1440,
                                        inputs.nowSecs - 2 * 86400},
                               TopTrack{makeTrack("Beast Mode", "Iron Wake"), 8, 960,
                                        inputs.nowSecs - 3 * 86400}};
        DjSessionInputs sessionInputs;
        sessionInputs.personal = inputs;
        sessionInputs.themeSkips.insert(QStringLiteral("on_repeat"), 3);
        const QVector<DjSet> sets = buildDjSets(sessionInputs);
        for (const DjSet &set : sets)
            QVERIFY(set.reasonTag != QStringLiteral("on_repeat"));
    }

    void djSetIntroIsGrounded()
    {
        PersonalizationInputs inputs = fixtureInputs();
        inputs.profileName = QStringLiteral("Ana Reyes");
        inputs.topTracks30d = {TopTrack{makeTrack("Rainy Window", "Nova Lane"), 42, 5040,
                                        inputs.nowSecs - 86400}};
        DjSet set;
        set.name = QStringLiteral("On repeat");
        set.reasonTag = QStringLiteral("on_repeat");
        set.tracks = {makeTrack("Rainy Window", "Nova Lane")};
        // Friday 2025-01-10, 20:00 local.
        const QString line = djSetIntro(
            set, inputs, QDateTime(QDate(2025, 1, 10), QTime(20, 0)));
        QVERIFY(line.contains(QStringLiteral("Good evening")));
        QVERIFY(line.contains(QStringLiteral("Ana")));
        QVERIFY(line.contains(QStringLiteral("Rainy Window")));
        QVERIFY(line.contains(QStringLiteral("42")));
    }

    void djGreetingVariesByDateAndName()
    {
        // Friday evening greets the day; only the first name is used.
        const QString friday = djGreeting(QDateTime(QDate(2025, 1, 10), QTime(19, 0)),
                                          QStringLiteral("Ana Reyes"));
        QVERIFY(friday.contains(QStringLiteral("happy Friday")));
        QVERIFY(friday.contains(QStringLiteral("Ana")));
        QVERIFY(!friday.contains(QStringLiteral("Reyes")));

        const QString saturday = djGreeting(QDateTime(QDate(2025, 1, 11), QTime(9, 0)), {});
        QVERIFY(saturday.contains(QStringLiteral("Good morning")));
        QVERIFY(saturday.contains(QStringLiteral("Saturday")));

        const QString sunday = djGreeting(QDateTime(QDate(2025, 1, 12), QTime(20, 0)), {});
        QVERIFY(sunday.contains(QStringLiteral("Good evening")));
        QVERIFY(sunday.contains(QStringLiteral("Sunday")));

        const QString lateNight = djGreeting(QDateTime(QDate(2025, 1, 13), QTime(23, 30)),
                                             QStringLiteral("Ana"));
        QVERIFY(lateNight.contains(QStringLiteral("Ana")));
        QVERIFY(!lateNight.contains(QStringLiteral("Good evening")));
    }

    void djChartSetsFormAndCatalogDeepDiveDoesNot()
    {
        PersonalizationInputs inputs;
        inputs.nowSecs = 1736500000;
        // Demo-catalog-only artist: plenty of catalog tracks, none in
        // the user's library/history — must not become a deep dive.
        for (int i = 0; i < 5; ++i)
            inputs.catalogTracks.append(
                makeTrack(QStringLiteral("Demo Song %1").arg(i), QStringLiteral("Nova Lane")));
        inputs.topArtists30d = {{QStringLiteral("Nova Lane"), 10, 2000}};

        // Old favorites: 2 plays each, untouched for 40 days.
        const auto oldTop = [&inputs](const Track &track) {
            TopTrack entry;
            entry.track = track;
            entry.plays = 2;
            entry.listenedSec = 400;
            entry.lastPlayed = inputs.nowSecs - 40 * 86400;
            return entry;
        };
        const Track old1 = makeTrack(QStringLiteral("Old One"), QStringLiteral("Echo Harbor"));
        const Track old2 = makeTrack(QStringLiteral("Old Two"), QStringLiteral("Iron Wake"));
        const Track old3 = makeTrack(QStringLiteral("Old Three"), QStringLiteral("Paper Planes"));
        inputs.topTracksAllTime = {oldTop(old1), oldTop(old2), oldTop(old3)};
        inputs.libraryTracks = {old1, old2, old3};

        DjSessionInputs sessionInputs;
        sessionInputs.personal = inputs;
        sessionInputs.chartCountry = QStringLiteral("philippines");
        for (int i = 1; i <= 20; ++i)
            sessionInputs.chartTracks.append(
                makeTrack(QStringLiteral("Chart Hit %1").arg(i),
                          QStringLiteral("Chart Artist %1").arg(i)));

        const QVector<DjSet> sets = buildDjSets(sessionInputs);
        const auto findTag = [&sets](const QString &tag) {
            for (const DjSet &set : sets) {
                if (set.reasonTag == tag)
                    return set;
            }
            return DjSet{};
        };
        QCOMPARE(findTag(QStringLiteral("country_hits")).name,
                 QStringLiteral("Philippines hits"));
        QVERIFY(!findTag(QStringLiteral("rising_hits")).tracks.isEmpty());
        QVERIFY(!findTag(QStringLiteral("throwbacks")).tracks.isEmpty());
        QVERIFY2(findTag(QStringLiteral("artist_deep_dive")).tracks.isEmpty(),
                 "catalog-only artist must not produce a deep dive set");
    }

    void audioFeaturesFromSyntheticSignal()
    {
        const AudioFeatures tone = computeAudioFeatures(sineSignal(440.0, 4.0), 22050);
        QVERIFY(tone.isValid());
        QVERIFY(tone.energy > 0.3 && tone.energy < 0.41);
        QVERIFY(tone.centroidHz > 380 && tone.centroidHz < 500);
        QVERIFY(tone.zeroCrossingRate > 0.03 && tone.zeroCrossingRate < 0.05);

        const AudioFeatures silence =
            computeAudioFeatures(QVector<float>(22050, 0.0f), 22050);
        QVERIFY(!silence.isValid());
        QVERIFY(!computeAudioFeatures({}, 22050).isValid());
    }

    void audioFeatureProfileRanksMatchingDiscoveries()
    {
        PersonalizationInputs inputs;
        inputs.nowSecs = 1736500000;
        const Track anchor = makeTrack(QStringLiteral("Anchor"), QStringLiteral("Nova Lane"),
                                       QStringLiteral("electronic"));
        const Track match = makeTrack(QStringLiteral("Different"), QStringLiteral("Someone Else"),
                                      QStringLiteral("jazz"));
        const Track mismatch = makeTrack(QStringLiteral("Other"), QStringLiteral("Another Act"),
                                         QStringLiteral("folk"));

        TopTrack entry;
        entry.track = anchor;
        entry.plays = 20;
        entry.listenedSec = 4000;
        entry.lastPlayed = inputs.nowSecs - 86400;
        inputs.topTracksAllTime = {entry};
        inputs.topTracks30d = {entry};
        inputs.history = {anchor};
        inputs.libraryTracks = {anchor, match, mismatch};
        inputs.catalogTracks = {match, mismatch};

        AudioFeatures favorite;
        favorite.energy = 0.8;
        favorite.tempoBpm = 140;
        favorite.centroidHz = 4000;
        favorite.zeroCrossingRate = 0.12;
        inputs.audioFeatures.insert(trackKey(anchor), favorite);
        inputs.audioFeatures.insert(trackKey(match), favorite);
        AudioFeatures foreign;
        foreign.energy = 0.1;
        foreign.tempoBpm = 60;
        foreign.centroidHz = 500;
        foreign.zeroCrossingRate = 0.01;
        inputs.audioFeatures.insert(trackKey(mismatch), foreign);

        const GeneratedPlaylist weekly = buildDiscoverWeekly(inputs, 2);
        QCOMPARE(weekly.tracks.size(), 2);
        QCOMPARE(weekly.tracks.first().title, QStringLiteral("Different"));
    }

    void djLinesArePersonalized()
    {
        const Track favorite = makeTrack("Satellite Heart", "Nova Lane");
        QVector<TopTrack> top;
        TopTrack entry;
        entry.track = favorite;
        entry.plays = 42;
        top.append(entry);

        const QString line = djLineFor(favorite, top,
                                       QDateTime(QDate(2025, 1, 10), QTime(20, 0)), true,
                                       QStringLiteral("Ana Reyes"));
        QVERIFY(line.contains(QStringLiteral("Good evening")));
        QVERIFY(line.contains(QStringLiteral("Ana")));
        QVERIFY(line.contains(QStringLiteral("Satellite Heart")));
        QVERIFY(line.contains(QStringLiteral("42")));

        const Track other = makeTrack("Obscure Cut", "Paper Planes");
        const QString generic = djLineFor(other, top,
                                          QDateTime(QDate(2025, 1, 13), QTime(8, 0)), false);
        QVERIFY(generic.contains(QStringLiteral("Good morning")));
        QVERIFY(generic.contains(QStringLiteral("Obscure Cut")));
        QVERIFY(!generic.contains(QStringLiteral("42")));
    }
};

QTEST_GUILESS_MAIN(TestAiFeatures)
#include "tst_ai.moc"
