#include "PlaybackQueue.h"
#include "RadioBuilder.h"

#include <QtTest>

using namespace moodify;

namespace {

Track makeTrack(const QString &title, const QString &artist, const QString &album = {},
                int durationSec = 200)
{
    Track track;
    track.source = TrackSource::YouTube;
    track.id = QStringLiteral("yt-") + title;
    track.title = title;
    track.artist = artist;
    track.album = album;
    track.durationSec = durationSec;
    return track;
}

bool containsKey(const QVector<Track> &tracks, const QString &key)
{
    for (const Track &track : tracks) {
        if (trackKey(track) == key)
            return true;
    }
    return false;
}

} // namespace

class TestRadio : public QObject
{
    Q_OBJECT

private slots:
    void playNextInsertsAfterCurrent()
    {
        PlaybackQueue queue;
        const Track a = makeTrack("A", "Artist1");
        const Track b = makeTrack("B", "Artist2");
        const Track c = makeTrack("C", "Artist3");
        queue.appendTracks({a, b, c});
        queue.setCurrentIndex(0);

        const Track x = makeTrack("X", "ArtistX");
        QCOMPARE(queue.insertNext(x), 1);
        QCOMPARE(queue.size(), 4);
        QCOMPARE(queue.queue().at(0).title, QStringLiteral("A"));
        QCOMPARE(queue.queue().at(1).title, QStringLiteral("X"));
        QCOMPARE(queue.queue().at(2).title, QStringLiteral("B"));
        QCOMPARE(queue.currentIndex(), 0);

        // No current track: appends at the end.
        PlaybackQueue idle;
        idle.appendTracks({a});
        QCOMPARE(idle.insertNext(b), 1);
        QCOMPARE(idle.queue().at(1).title, QStringLiteral("B"));
    }

    void trackRadioRanksSameArtistFirstAndExcludesSeed()
    {
        const Track seed = makeTrack("Seed Song", "Nova Lane", "Neon Tide");
        const QVector<Track> candidates = {
            makeTrack("Other Hit", "Someone Else", "Elsewhere"),
            makeTrack("Deep Cut", "Nova Lane", "Neon Tide"),
            makeTrack("Seed Song", "Nova Lane", "Neon Tide"), // the seed itself
            makeTrack("Another Nova", "Nova Lane", "Glow"),
        };
        const QVector<Track> radio = buildTrackRadio(seed, candidates, {});
        QVERIFY(!radio.isEmpty());
        QCOMPARE(radio.first().title, QStringLiteral("Deep Cut"));
        QVERIFY(!containsKey(radio, trackKey(seed)));
    }

    void radioRespectsTastePreferences()
    {
        const Track seed = makeTrack("Seed", "Nova Lane");
        const Track hidden = makeTrack("Hidden Gem", "Nova Lane");
        const Track disliked = makeTrack("Disliked", "Nova Lane");
        const Track banned = makeTrack("Banned Song", "Banned Band");
        const Track local = makeTrack("Local One", "Nova Lane");
        Track localWithFile = local;
        localWithFile.localFile = QStringLiteral("C:/music/local.mp3");

        const QVector<Track> candidates = {hidden, disliked, banned, localWithFile,
                                           makeTrack("Streamed", "Nova Lane")};

        RadioPreferences prefs;
        prefs.hiddenTrackKeys.insert(trackKey(hidden));
        prefs.dislikedTrackKeys.insert(trackKey(disliked));
        prefs.bannedArtistKeys.insert(QStringLiteral("banned band"));

        const QVector<Track> radio = buildTrackRadio(seed, candidates, prefs);
        QVERIFY(!containsKey(radio, trackKey(hidden)));
        QVERIFY(!containsKey(radio, trackKey(disliked)));
        QVERIFY(!containsKey(radio, trackKey(banned)));
        QVERIFY(containsKey(radio, trackKey(localWithFile)));

        prefs.offlineOnly = true;
        const QVector<Track> offline = buildTrackRadio(seed, candidates, prefs);
        QCOMPARE(offline.size(), 1);
        QCOMPARE(offline.first().title, QStringLiteral("Local One"));
    }

    void artistRadioAndAlbumRadio()
    {
        const QVector<Track> candidates = {
            makeTrack("Other", "Someone Else"),
            makeTrack("Nova One", "Nova Lane", "Glow"),
            makeTrack("Nova Two", "Nova Lane", "Glow"),
            makeTrack("Nova Three", "Nova Lane", "Glow"),
        };

        const QVector<Track> artistRadio = buildArtistRadio("Nova Lane", candidates, {});
        QCOMPARE(artistRadio.size(), 4);
        QCOMPARE(artistRadio.first().artist, QStringLiteral("Nova Lane"));

        RadioPreferences prefs;
        prefs.bannedArtistKeys.insert(QStringLiteral("nova lane"));
        // Banning the seed artist removes all of their tracks; other
        // artists' similar tracks may still fill the radio.
        const QVector<Track> bannedRadio = buildArtistRadio("Nova Lane", candidates, prefs);
        for (const Track &track : bannedRadio)
            QVERIFY(track.artist != QStringLiteral("Nova Lane"));

        const Track albumSeed = makeTrack("Nova Two", "Nova Lane", "Glow");
        const QVector<Track> albumRadio = buildAlbumRadio(albumSeed, candidates, {});
        QCOMPARE(albumRadio.size(), 4);
        // Album tracks lead, in candidate order, before any fill.
        QCOMPARE(albumRadio.at(0).title, QStringLiteral("Nova One"));
        QCOMPARE(albumRadio.at(1).title, QStringLiteral("Nova Two"));
        QCOMPARE(albumRadio.at(2).title, QStringLiteral("Nova Three"));
        QCOMPARE(albumRadio.at(3).title, QStringLiteral("Other"));
    }

    void likedAndStatsBonusesLiftCandidates()
    {
        const Track seed = makeTrack("Seed", "Seed Artist");
        const Track plain = makeTrack("Plain", "Other Artist");
        const Track liked = makeTrack("Liked", "Other Artist");
        const Track boosted = makeTrack("Boosted", "Other Artist");

        RadioPreferences prefs;
        prefs.likedTrackKeys.insert(trackKey(liked));
        prefs.bonusByKey.insert(trackKey(boosted), 50);

        const QVector<Track> radio = buildTrackRadio(seed, {plain, liked, boosted}, prefs);
        QCOMPARE(radio.size(), 3);
        QCOMPARE(radio.first().title, QStringLiteral("Boosted"));
        QCOMPARE(radio.at(1).title, QStringLiteral("Liked"));
    }
};

QTEST_GUILESS_MAIN(TestRadio)
#include "tst_radio.moc"
