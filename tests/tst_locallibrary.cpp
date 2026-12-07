#include "LocalLibrary.h"

#include <QtTest>

using namespace moodify;

static Track makeTrack(const QString &title, const QString &artist)
{
    Track track;
    track.source = TrackSource::YouTube;
    track.id = QStringLiteral("yt-") + title;
    track.title = title;
    track.artist = artist;
    track.album = QStringLiteral("Album");
    track.durationSec = 180;
    track.artworkUrl = QStringLiteral("https://example.invalid/a.jpg");
    return track;
}

class TestLocalLibrary : public QObject
{
    Q_OBJECT

private slots:
    void createListRenamePlaylists()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));
        QVERIFY(library.available());

        QCOMPARE(library.createPlaylist(QString()), -1);
        QCOMPARE(library.createPlaylist(QStringLiteral("   ")), -1);

        const int id = library.createPlaylist(QStringLiteral("Favourites"));
        QVERIFY(id > 0);
        QCOMPARE(library.playlists().size(), 1);
        QCOMPARE(library.playlists().first().name, QStringLiteral("Favourites"));
        QCOMPARE(library.playlists().first().trackCount, 0);

        QVERIFY(library.renamePlaylist(id, QStringLiteral("Chill")));
        QCOMPARE(library.playlists().first().name, QStringLiteral("Chill"));

        QVERIFY(!library.renamePlaylist(id, QStringLiteral("  ")));
        QVERIFY(!library.renamePlaylist(id + 1000, QStringLiteral("Nope")));
        QVERIFY(!library.deletePlaylist(id + 1000));
    }

    void addRemoveTracksWithDedup()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));
        const int id = library.createPlaylist(QStringLiteral("Mix"));

        const Track first = makeTrack(QStringLiteral("First"), QStringLiteral("A"));
        const Track second = makeTrack(QStringLiteral("Second"), QStringLiteral("B"));

        QVERIFY(library.addTrack(id, first));
        QVERIFY(library.addTrack(id, second));
        QVERIFY(!library.addTrack(id, first)); // duplicate title+artist
        QVERIFY(!library.addTrack(id, makeTrack(QString(), QStringLiteral("X"))));

        QCOMPARE(library.tracks(id).size(), 2);
        QCOMPARE(library.tracks(id).at(0).title, QStringLiteral("First"));
        QCOMPARE(library.tracks(id).at(1).title, QStringLiteral("Second"));
        QCOMPARE(library.playlists().first().trackCount, 2);

        QVERIFY(library.removeTrack(id, first));
        QCOMPARE(library.tracks(id).size(), 1);
        QCOMPARE(library.tracks(id).first().title, QStringLiteral("Second"));
        QVERIFY(!library.removeTrack(id, first)); // already gone
    }

    void foldersHoldPlaylists()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));

        QCOMPARE(library.createFolder(QString()), -1);
        const int folderId = library.createFolder(QStringLiteral("Chill"));
        QVERIFY(folderId > 0);
        const int playlistId = library.createPlaylist(QStringLiteral("Rainy"));
        QVERIFY(playlistId > 0);

        QVERIFY(library.setPlaylistFolder(playlistId, folderId));
        QCOMPARE(library.folders().size(), 1);
        QCOMPARE(library.folders().first().playlistCount, 1);
        QCOMPARE(library.playlists().first().folderId, folderId);

        QVERIFY(library.deleteFolder(folderId));
        QVERIFY(library.folders().isEmpty());
        QCOMPARE(library.playlists().first().folderId, 0); // unfiled, not deleted
        QCOMPARE(library.playlists().size(), 1);
    }

    void likedTracksLifecycle()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));

        const Track track = makeTrack(QStringLiteral("Liked"), QStringLiteral("Artist"));
        QVERIFY(!library.isLiked(track));
        QVERIFY(!library.setLiked(makeTrack(QString(), QStringLiteral("X")), true));

        QVERIFY(library.setLiked(track, true));
        QVERIFY(library.isLiked(track));
        // Liking again is idempotent — still exactly one row.
        QVERIFY(library.setLiked(track, true));
        QCOMPARE(library.likedTracks().size(), 1);
        QCOMPARE(library.likedTracks().first().title, QStringLiteral("Liked"));

        QVERIFY(library.setLiked(track, false));
        QVERIFY(!library.isLiked(track));
        QVERIFY(library.likedTracks().isEmpty());
    }

    void deletePlaylistRemovesTracks()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));

        const int id = library.createPlaylist(QStringLiteral("Temp"));
        QVERIFY(library.addTrack(id, makeTrack(QStringLiteral("t"), QStringLiteral("a"))));
        QVERIFY(library.deletePlaylist(id));

        QVERIFY(library.playlists().isEmpty());
        QVERIFY(library.tracks(id).isEmpty());
        QVERIFY(!library.deletePlaylist(id));
    }

    void persistsAcrossInstances()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/moodify.db");

        {
            LocalLibrary library(path);
            QVERIFY(library.available());
            const int id = library.createPlaylist(QStringLiteral("Kept"));
            QVERIFY(id > 0);
            QVERIFY(library.addTrack(id, makeTrack(QStringLiteral("Stay"), QStringLiteral("Song"))));
            QVERIFY(library.setLiked(makeTrack(QStringLiteral("Stay"), QStringLiteral("Song")), true));
        } // connection closed + deregistered here

        {
            LocalLibrary reopened(path);
            QVERIFY(reopened.available());
            QCOMPARE(reopened.playlists().size(), 1);
            QCOMPARE(reopened.playlists().first().name, QStringLiteral("Kept"));
            QCOMPARE(reopened.tracks(reopened.playlists().first().id).size(), 1);
            QVERIFY(reopened.isLiked(makeTrack(QStringLiteral("Stay"), QStringLiteral("Song"))));
        }
    }
};

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    TestLocalLibrary test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_locallibrary.moc"
