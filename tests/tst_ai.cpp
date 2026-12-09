#include "DjNarration.h"
#include "PromptPlaylist.h"

#include <QtTest>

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

} // namespace

class TestAiFeatures : public QObject
{
    Q_OBJECT

private slots:
    void promptMoodMatching()
    {
        const PersonalizationInputs inputs = fixtureInputs();

        const QVector<Track> rainy = buildPromptPlaylist(
            QStringLiteral("something for a rainy drive"), inputs, 10);
        QVERIFY(!rainy.isEmpty());
        QCOMPARE(rainy.first().title, QStringLiteral("Rainy Window"));

        const QVector<Track> gym = buildPromptPlaylist(QStringLiteral("gym energy"), inputs, 10);
        QCOMPARE(gym.first().title, QStringLiteral("Beast Mode"));

        const QVector<Track> focus = buildPromptPlaylist(QStringLiteral("focus study"), inputs, 10);
        QCOMPARE(focus.first().title, QStringLiteral("Quiet Focus"));
    }

    void promptPrefersLibraryOverCatalogGenreMatches()
    {
        // Regression: demo-catalog genre matches used to outrank the
        // user's own (playable) library tracks and then fail to resolve.
        PersonalizationInputs inputs;
        inputs.nowSecs = 1736500000;
        const Track catalogHit = makeTrack("Catalog Pop", "Nova Lane", QStringLiteral("pop"));
        const Track libraryTrack = makeTrack("My Song", "Rick Astley", QStringLiteral("rock"));
        inputs.catalogTracks = {catalogHit};
        inputs.libraryTracks = {libraryTrack};

        const QVector<Track> happy = buildPromptPlaylist(QStringLiteral("happy"), inputs, 10);
        QCOMPARE(happy.size(), 2);
        QCOMPARE(happy.first().title, QStringLiteral("My Song"));
    }

    void promptArtistMentionAndGenre()
    {
        const PersonalizationInputs inputs = fixtureInputs();

        const QVector<Track> byArtist =
            buildPromptPlaylist(QStringLiteral("play me some Echo Harbor"), inputs, 10);
        QCOMPARE(byArtist.first().artist, QStringLiteral("Echo Harbor"));

        const QVector<Track> byGenre =
            buildPromptPlaylist(QStringLiteral("put on some metal"), inputs, 10);
        QCOMPARE(byGenre.first().genre, QStringLiteral("metal electronic"));
    }

    void promptRespectsBannedArtists()
    {
        PersonalizationInputs inputs = fixtureInputs();
        inputs.prefs.bannedArtistKeys.insert(QStringLiteral("nova lane"));
        const QVector<Track> rainy = buildPromptPlaylist(
            QStringLiteral("something for a rainy drive"), inputs, 10);
        for (const Track &track : rainy)
            QVERIFY(track.artist != QStringLiteral("Nova Lane"));
    }

    void djLinesArePersonalized()
    {
        const Track favorite = makeTrack("Satellite Heart", "Nova Lane");
        QVector<TopTrack> top;
        TopTrack entry;
        entry.track = favorite;
        entry.plays = 42;
        top.append(entry);

        const QString line = djLineFor(favorite, top, 20, true);
        QVERIFY(line.contains(QStringLiteral("Good evening")));
        QVERIFY(line.contains(QStringLiteral("Satellite Heart")));
        QVERIFY(line.contains(QStringLiteral("42")));

        const Track other = makeTrack("Obscure Cut", "Paper Planes");
        const QString generic = djLineFor(other, top, 8, false);
        QVERIFY(generic.contains(QStringLiteral("Good morning")));
        QVERIFY(generic.contains(QStringLiteral("Obscure Cut")));
        QVERIFY(!generic.contains(QStringLiteral("42")));
    }
};

QTEST_GUILESS_MAIN(TestAiFeatures)
#include "tst_ai.moc"
