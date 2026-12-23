#include "PlaybackQueue.h"
#include "TrackRegistry.h"

#include <QtTest>

using namespace moodify;

static Track makeTrack(const QString &title, const QString &artist)
{
    Track track;
    track.title = title;
    track.artist = artist;
    return track;
}

static PlaybackQueue queueOf(std::initializer_list<Track> tracks, int currentIndex)
{
    PlaybackQueue queue;
    queue.queue() = QVector<Track>(tracks);
    queue.setCurrentIndex(currentIndex);
    return queue;
}

class TestPlaybackQueue : public QObject
{
    Q_OBJECT

private slots:
    void cycleRepeatOrder()
    {
        // Persisted values — the on-disk QSettings format depends on them.
        QCOMPARE(int(RepeatOff), 0);
        QCOMPARE(int(RepeatAll), 1);
        QCOMPARE(int(RepeatOne), 2);

        QCOMPARE(int(cycleRepeatMode(RepeatOff)), int(RepeatOne));
        QCOMPARE(int(cycleRepeatMode(RepeatOne)), int(RepeatAll));
        QCOMPARE(int(cycleRepeatMode(RepeatAll)), int(RepeatOff));
    }

    void sequentialNext()
    {
        PlaybackQueue queue = queueOf({makeTrack("a", "A"), makeTrack("b", "B"),
                                       makeTrack("c", "C")},
                                      0);
        QCOMPARE(queue.pickNextIndex(false, false), 1);
        queue.setCurrentIndex(1);
        QCOMPARE(queue.pickNextIndex(false, false), 2);
        queue.setCurrentIndex(2);
        // End of queue: stop without Repeat-All, wrap with it.
        QCOMPARE(queue.pickNextIndex(false, false), -1);
        QCOMPARE(queue.pickNextIndex(false, true), 0);
    }

    void nextEdgeCases()
    {
        PlaybackQueue empty;
        QCOMPARE(empty.pickNextIndex(false, false), -1);
        QCOMPARE(empty.pickNextIndex(true, true), -1);

        PlaybackQueue single = queueOf({makeTrack("only", "Solo")}, 0);
        QCOMPARE(single.pickNextIndex(false, false), -1);
        QCOMPARE(single.pickNextIndex(false, true), 0);
        QCOMPARE(single.pickNextIndex(true, true), 0);
    }

    void shuffleBagIsPermutationOfOthers()
    {
        PlaybackQueue queue = queueOf({makeTrack("a", "A1"), makeTrack("b", "A2"),
                                       makeTrack("c", "A3"), makeTrack("d", "A4"),
                                       makeTrack("e", "A5")},
                                      0);
        queue.rebuildShuffleBag();
        QCOMPARE(queue.shuffleBag().size(), 4);
        QVERIFY(!queue.shuffleBag().contains(0));

        QVector<int> sorted = queue.shuffleBag();
        std::sort(sorted.begin(), sorted.end());
        QVERIFY(sorted == QVector<int>({1, 2, 3, 4}));
    }

    void shuffleExhaustsBagThenStops()
    {
        PlaybackQueue queue = queueOf({makeTrack("a", "A1"), makeTrack("b", "A2"),
                                       makeTrack("c", "A3"), makeTrack("d", "A4"),
                                       makeTrack("e", "A5")},
                                      0);
        queue.rebuildShuffleBag();

        QSet<int> visited;
        while (true) {
            const int next = queue.pickNextIndex(true, false);
            if (next < 0)
                break;
            QVERIFY(!visited.contains(next));
            visited.insert(next);
            queue.setCurrentIndex(next);
        }
        QCOMPARE(visited.size(), 4);
        QVERIFY(!visited.contains(0));
    }

    void shuffleRefillsUnderRepeatAll()
    {
        PlaybackQueue queue = queueOf({makeTrack("a", "A1"), makeTrack("b", "A2"),
                                       makeTrack("c", "A3")},
                                      0);
        queue.rebuildShuffleBag();
        queue.setCurrentIndex(queue.pickNextIndex(true, true));
        queue.setCurrentIndex(queue.pickNextIndex(true, true));
        // Bag exhausted here: the next pick must refill and stay valid.
        const int next = queue.pickNextIndex(true, true);
        QVERIFY(next >= 0 && next < queue.size());
        QVERIFY(next != queue.currentIndex());
    }

    void shuffleAvoidsSameArtistFirst()
    {
        // Current track and two candidates share artist "Same"; the only
        // other candidate is the odd one out and must be shuffled first.
        PlaybackQueue queue = queueOf({makeTrack("now", "Same"), makeTrack("x", "Same"),
                                       makeTrack("y", "Same"), makeTrack("z", "Different")},
                                      0);
        queue.rebuildShuffleBag();
        QVERIFY(!queue.shuffleBag().isEmpty());
        QCOMPARE(queue.shuffleBag().first(), 3);
    }

    void previousWalksHistoryThenFallsBack()
    {
        PlaybackQueue queue = queueOf({makeTrack("a", "A"), makeTrack("b", "B"),
                                       makeTrack("c", "C"), makeTrack("d", "D")},
                                      0);
        QVERIFY(queue.advanceTo(2));
        queue.setCurrentIndex(2);
        QVERIFY(queue.advanceTo(3));
        queue.setCurrentIndex(3);
        QVERIFY(queue.navigationHistory() == QVector<int>({0, 2}));

        // History first: 2, then 0.
        QCOMPARE(queue.takePreviousIndex(false), 2);
        QCOMPARE(queue.takePreviousIndex(false), 0);
        // History exhausted: sequential fallback from the still-current 3.
        QCOMPARE(queue.takePreviousIndex(false), 2);
    }

    void previousAtStart()
    {
        PlaybackQueue queue = queueOf({makeTrack("a", "A"), makeTrack("b", "B")}, 0);
        QCOMPARE(queue.takePreviousIndex(false), -1);
        QCOMPARE(queue.takePreviousIndex(true), 1);
    }

    void advanceToValidatesAndRecords()
    {
        PlaybackQueue queue = queueOf({makeTrack("a", "A"), makeTrack("b", "B")}, 0);
        QVERIFY(!queue.advanceTo(-1));
        QVERIFY(!queue.advanceTo(2));
        QCOMPARE(queue.currentIndex(), 0);

        // Advancing to the current index records nothing.
        QVERIFY(queue.advanceTo(0));
        QVERIFY(queue.navigationHistory().isEmpty());

        QVERIFY(queue.advanceTo(1));
        QVERIFY(queue.navigationHistory() == QVector<int>({0}));
    }

    void removeAtRemapsState()
    {
        const Track current = makeTrack("current", "Cur");
        PlaybackQueue queue = queueOf({makeTrack("first", "F"), makeTrack("second", "S"),
                                       makeTrack("third", "T"), current,
                                       makeTrack("fifth", "Fi")},
                                      3);
        queue.rebuildShuffleBag();
        QVERIFY(queue.advanceTo(1));
        queue.setCurrentIndex(1);
        QVERIFY(queue.advanceTo(3));
        queue.setCurrentIndex(3);
        QVERIFY(queue.navigationHistory() == QVector<int>({3, 1}));

        QVERIFY(!queue.removeAt(3)); // never remove the playing track
        QVERIFY(!queue.removeAt(-1));
        QVERIFY(!queue.removeAt(5));

        Track removed;
        QVERIFY(queue.removeAt(0, &removed));
        QCOMPARE(removed.title, QStringLiteral("first"));
        QCOMPARE(queue.size(), 4);
        QCOMPARE(queue.currentIndex(), 2);
        QVERIFY(queue.currentTrack() != nullptr);
        QCOMPARE(queue.currentTrack()->title, QStringLiteral("current"));
        // History [3,1]: index 0 was never in it, so only the shift applies:
        // [2,0]. The entry 1 ("second") must not be dropped as a neighbour.
        QVERIFY(queue.navigationHistory() == QVector<int>({2, 0}));
        // Bag was a permutation of {0,1,2,4}; removing 0 drops that entry and
        // shifts the rest down: {0,1,3}.
        QVector<int> sortedBag = queue.shuffleBag();
        std::sort(sortedBag.begin(), sortedBag.end());
        QVERIFY(sortedBag == QVector<int>({0, 1, 3}));
    }

    void locateTrackAdoptsContextAndAppends()
    {
        PlaybackQueue queue;
        const Track a = makeTrack("a", "A");
        const Track b = makeTrack("b", "B");
        const Track c = makeTrack("c", "C");

        QCOMPARE(queue.locateTrack(a, {}), 0);
        QCOMPARE(queue.locateTrack(a, {}), 0); // found, not duplicated
        QCOMPARE(queue.size(), 1);

        QCOMPARE(queue.locateTrack(b, {a, b, c}), 1); // context adopted
        QCOMPARE(queue.locateTrack(a, {a, b, a}, 2), 2); // the copy that was picked
        QCOMPARE(queue.locateTrack(b, {a, b, c}, 7), 1); // a stale row falls back to the song
        QCOMPARE(queue.size(), 3);
        QCOMPARE(queue.locateTrack(c, {}), 2);
    }

    void setQueueKeepsCurrentTrack()
    {
        const Track b = makeTrack("b", "B");
        PlaybackQueue queue = queueOf({makeTrack("a", "A"), b, makeTrack("c", "C")}, 1);

        queue.setQueue({makeTrack("x", "X"), b, makeTrack("y", "Y")}, b, false);
        QCOMPARE(queue.currentIndex(), 1);
        QCOMPARE(queue.size(), 3);

        // Current track missing from the new queue: it is prepended.
        queue.setQueue({makeTrack("x", "X"), makeTrack("y", "Y")}, b, false);
        QCOMPARE(queue.currentIndex(), 0);
        QCOMPARE(queue.size(), 3);
        QCOMPARE(queue.queue().first().title, QStringLiteral("b"));

        // Nothing loaded: plain replacement, still nothing loaded.
        PlaybackQueue idle;
        idle.setQueue({makeTrack("x", "X")}, b, false);
        QCOMPARE(idle.currentIndex(), -1);
        QCOMPARE(idle.size(), 1);
    }

    void setQueueResetsHistoryAndShuffleBag()
    {
        const Track b = makeTrack("b", "B");
        PlaybackQueue queue = queueOf({makeTrack("a", "A"), b, makeTrack("c", "C"),
                                       makeTrack("d", "D")},
                                      1);
        queue.rebuildShuffleBag();
        QVERIFY(queue.advanceTo(2));
        QVERIFY(!queue.navigationHistory().isEmpty());
        QVERIFY(!queue.shuffleBag().isEmpty());

        // Shuffle off: both stale structures are emptied.
        queue.setQueue({makeTrack("x", "X"), b, makeTrack("y", "Y")}, b, false);
        QVERIFY(queue.navigationHistory().isEmpty());
        QVERIFY(queue.shuffleBag().isEmpty());
        QCOMPARE(queue.currentIndex(), 1);

        // Shuffle on: the bag is rebuilt for the new queue (every index but current).
        queue.advanceTo(0);
        queue.setQueue({makeTrack("p", "P"), makeTrack("q", "Q"), b, makeTrack("r", "R"),
                        makeTrack("s", "S")},
                       b, true);
        QVERIFY(queue.navigationHistory().isEmpty());
        QCOMPARE(queue.currentIndex(), 2);
        QCOMPARE(queue.shuffleBag().size(), 4);
        QVERIFY(!queue.shuffleBag().contains(2));
        for (const int index : queue.shuffleBag())
            QVERIFY(index >= 0 && index < queue.size());

        // Nothing loaded: still cleared (no stale bag from an earlier queue),
        // and a shuffle rebuild with no current index must not crash.
        PlaybackQueue idle;
        idle.setQueue({makeTrack("x", "X"), makeTrack("y", "Y")}, b, false);
        QVERIFY(idle.shuffleBag().isEmpty());
        QVERIFY(idle.navigationHistory().isEmpty());
        idle.setQueue({makeTrack("x", "X"), makeTrack("y", "X"), makeTrack("z", "Z")}, b, true);
        QCOMPARE(idle.shuffleBag().size(), 3);
    }

    void upcomingIndicesLookahead()
    {
        PlaybackQueue queue = queueOf({makeTrack("a", "A"), makeTrack("b", "B"),
                                       makeTrack("c", "C"), makeTrack("d", "D"),
                                       makeTrack("e", "E")},
                                      3);
        QVERIFY(queue.upcomingIndices(false, false, 3) == QVector<int>({4}));
        QVERIFY(queue.upcomingIndices(false, true, 3) == QVector<int>({4, 0, 1}));
        QVERIFY(queue.upcomingIndices(false, true, 0).isEmpty());

        queue.rebuildShuffleBag();
        const QVector<int> shuffled = queue.upcomingIndices(true, false, 2);
        QCOMPARE(shuffled.size(), 2);
        QVERIFY(shuffled.at(0) == queue.shuffleBag().at(0));
        QVERIFY(shuffled.at(1) == queue.shuffleBag().at(1));
    }

    void registryBackfillsDurationAndArtwork()
    {
        const QString artist = QStringLiteral("Registry Backfill Artist");
        Track first = makeTrack(QStringLiteral("Backfill Song"), artist);
        TrackRegistry::instance()->remember({first});
        QCOMPARE(TrackRegistry::instance()->tracksByArtist(artist).first().durationSec, 0);

        Track learned = first;
        learned.durationSec = 215;
        learned.artworkUrl = QStringLiteral("https://example.invalid/a.jpg");
        TrackRegistry::instance()->remember({learned});

        const QVector<Track> stored = TrackRegistry::instance()->tracksByArtist(artist);
        QCOMPARE(stored.size(), 1);
        QCOMPARE(stored.first().durationSec, 215);
        QCOMPARE(stored.first().artworkUrl, QStringLiteral("https://example.invalid/a.jpg"));

        Track other = first;
        other.durationSec = 99;
        TrackRegistry::instance()->remember({other});
        QCOMPARE(TrackRegistry::instance()->tracksByArtist(artist).first().durationSec, 215);
    }
};

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    TestPlaybackQueue test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_playbackqueue.moc"
