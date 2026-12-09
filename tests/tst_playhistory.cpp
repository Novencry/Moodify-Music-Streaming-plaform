#include "PlayHistoryStore.h"
#include "PlaybackSessionStore.h"

#include <QtTest>

using namespace moodify;

static Track makeTrack()
{
    Track track;
    track.source = TrackSource::Spotify;
    track.id = QStringLiteral("sp-123");
    track.title = QStringLiteral("Song Title");
    track.artist = QStringLiteral("The Artist");
    track.album = QStringLiteral("The Album");
    track.albumId = QStringLiteral("alb-9");
    track.year = 2021;
    track.genre = QStringLiteral("Indie");
    track.durationSec = 213;
    track.artworkUrl = QStringLiteral("https://example.invalid/cover.jpg");
    track.coverKey = QStringLiteral("cover-key");
    track.explicitFlag = true;
    track.localFile = QStringLiteral("/cache/should-not-persist.mp3");
    return track;
}

class TestPlayHistory : public QObject
{
    Q_OBJECT

private slots:
    void jsonRoundTrip()
    {
        const QVector<Track> history = {makeTrack()};
        const QVector<Track> parsed = parsePlayHistoryJson(serializePlayHistoryJson(history));

        QCOMPARE(parsed.size(), 1);
        const Track &track = parsed.first();
        QCOMPARE(int(track.source), int(TrackSource::Spotify));
        QCOMPARE(track.id, QStringLiteral("sp-123"));
        QCOMPARE(track.title, QStringLiteral("Song Title"));
        QCOMPARE(track.artist, QStringLiteral("The Artist"));
        QCOMPARE(track.album, QStringLiteral("The Album"));
        QCOMPARE(track.albumId, QStringLiteral("alb-9"));
        QCOMPARE(track.year, 2021);
        QCOMPARE(track.genre, QStringLiteral("Indie"));
        QCOMPARE(track.durationSec, 213);
        QCOMPARE(track.artworkUrl, QStringLiteral("https://example.invalid/cover.jpg"));
        QCOMPARE(track.coverKey, QStringLiteral("cover-key"));
        QCOMPARE(track.explicitFlag, true);
        // Resolved cache paths are deliberately not persisted as history.
        QVERIFY(track.localFile.isEmpty());
    }

    void parseSkipsEmptyTitles()
    {
        const QByteArray json =
            "[{\"title\":\"One\",\"artist\":\"A\"},"
            " {\"title\":\"  \",\"artist\":\"B\"},"
            " {\"artist\":\"no title field\"},"
            " {\"title\":\"Two\",\"artist\":\"C\"}]";
        const QVector<Track> parsed = parsePlayHistoryJson(json);
        QCOMPARE(parsed.size(), 2);
        QCOMPARE(parsed.at(0).title, QStringLiteral("One"));
        QCOMPARE(parsed.at(1).title, QStringLiteral("Two"));
        // Display data is filled in at parse time (cover key fallback).
        QCOMPARE(parsed.at(0).coverKey, defaultCoverKey(parsed.at(0)));
        QVERIFY(parsed.at(0).coverKey.startsWith(QStringLiteral("One")));
    }

    void parseCapsAtMaxItems()
    {
        QVector<Track> many;
        for (int i = 0; i < 70; ++i) {
            Track track = makeTrack();
            track.title = QStringLiteral("Track %1").arg(i);
            many.append(track);
        }
        const QVector<Track> parsed = parsePlayHistoryJson(serializePlayHistoryJson(many));
        QCOMPARE(parsed.size(), 60);
        QCOMPARE(parsed.first().title, QStringLiteral("Track 0"));
    }

    void parseMalformedInput()
    {
        QVERIFY(parsePlayHistoryJson(QByteArray()).isEmpty());
        QVERIFY(parsePlayHistoryJson(QByteArrayLiteral("not json")).isEmpty());
        QVERIFY(parsePlayHistoryJson(QByteArrayLiteral("{\"title\":\"x\"}")).isEmpty());
        QVERIFY(parsePlayHistoryJson(QByteArrayLiteral("[]")).isEmpty());
        QVERIFY(parsePlayHistoryJson(QByteArrayLiteral("[42, null]")).isEmpty());
    }

    void sessionRoundTrip()
    {
        // Unlike history, a session keeps localFile so downloaded /
        // imported tracks resume instantly after relaunch.
        Track local = makeTrack();
        local.title = QStringLiteral("Local Song");
        local.localFile = QStringLiteral("C:/music/local.mp3");
        Track remote = makeTrack();
        remote.title = QStringLiteral("Remote Song");
        remote.localFile.clear();

        PlaybackSession session;
        session.queue = {local, remote};
        session.currentIndex = 1;
        session.positionMs = 123456;

        PlaybackSession parsed;
        QVERIFY(parsePlaybackSession(serializePlaybackSession(session), parsed));
        QCOMPARE(parsed.queue.size(), 2);
        QCOMPARE(parsed.currentIndex, 1);
        QCOMPARE(parsed.positionMs, 123456);
        QCOMPARE(parsed.queue.at(0).localFile, QStringLiteral("C:/music/local.mp3"));
        QCOMPARE(parsed.queue.at(1).title, QStringLiteral("Remote Song"));
        QCOMPARE(parsed.queue.at(1).artworkUrl, QStringLiteral("https://example.invalid/cover.jpg"));
    }

    void sessionParseRemapsIndexPastSkippedEntries()
    {
        const QByteArray json =
            "{\"currentIndex\":2,\"positionMs\":500,\"queue\":["
            "{\"title\":\"One\",\"artist\":\"A\"},"
            "{\"title\":\"\",\"artist\":\"B\"},"
            "{\"title\":\"Two\",\"artist\":\"C\"}]}";
        PlaybackSession parsed;
        QVERIFY(parsePlaybackSession(json, parsed));
        QCOMPARE(parsed.queue.size(), 2);
        QCOMPARE(parsed.currentIndex, 1); // "Two" shifted up past the skipped entry
        QCOMPARE(parsed.queue.at(parsed.currentIndex).title, QStringLiteral("Two"));
        QCOMPARE(parsed.positionMs, 500);
    }

    void sessionParseClampsBadState()
    {
        PlaybackSession parsed;
        const QByteArray badIndex =
            "{\"currentIndex\":99,\"positionMs\":-5,\"queue\":[{\"title\":\"One\"}]}";
        QVERIFY(parsePlaybackSession(badIndex, parsed));
        QCOMPARE(parsed.currentIndex, -1);
        QCOMPARE(parsed.positionMs, 0);

        QVERIFY(!parsePlaybackSession(QByteArray(), parsed));
        QVERIFY(!parsePlaybackSession(QByteArrayLiteral("not json"), parsed));
        QVERIFY(!parsePlaybackSession(QByteArrayLiteral("{}"), parsed));
    }

    void sessionFileRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/playback-session.json");

        PlaybackSession session;
        session.queue = {makeTrack()};
        session.currentIndex = 0;
        session.positionMs = 42000;

        PlaybackSession loaded;
        QVERIFY(!loadPlaybackSessionFile(path, loaded));
        QVERIFY(savePlaybackSessionFile(path, session));
        QVERIFY(loadPlaybackSessionFile(path, loaded));
        QCOMPARE(loaded.queue.size(), 1);
        QCOMPARE(loaded.currentIndex, 0);
        QCOMPARE(loaded.positionMs, 42000);
    }

    void fileRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/nested/play-history.json");

        QVector<Track> loaded;
        QVERIFY(!loadPlayHistoryFile(path, loaded));
        QVERIFY(loaded.isEmpty());

        QVERIFY(savePlayHistoryFile(path, {makeTrack()}));
        QVERIFY(loadPlayHistoryFile(path, loaded));
        QCOMPARE(loaded.size(), 1);
        QCOMPARE(loaded.first().title, QStringLiteral("Song Title"));
    }
};

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    TestPlayHistory test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_playhistory.moc"
