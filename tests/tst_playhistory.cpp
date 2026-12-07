#include "PlayHistoryStore.h"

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
        QCOMPARE(parsed.at(0).coverKey, QStringLiteral("One"));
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
