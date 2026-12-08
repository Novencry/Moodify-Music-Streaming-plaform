#include "LocalLibrary.h"

#include <QtSql>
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

static QVector<int> positionsOf(const QString &databasePath, int playlistId)
{
    const QString connection = QStringLiteral("tst_locallibrary_reader");
    QVector<int> positions;
    {
        QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        database.setDatabaseName(databasePath);
        if (database.open()) {
            QSqlQuery query(database);
            query.prepare(QStringLiteral(
                "SELECT position FROM playlist_tracks WHERE playlist_id = ? ORDER BY position"));
            query.addBindValue(playlistId);
            if (query.exec()) {
                while (query.next())
                    positions.append(query.value(0).toInt());
            }
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return positions;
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

    void addTracksDedupesAndAssignsPositions()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/moodify.db");
        LocalLibrary library(path);
        const int id = library.createPlaylist(QStringLiteral("Bulk"));
        QSignalSpy changed(&library, &LocalLibrary::libraryChanged);

        QCOMPARE(library.addTracks(id, {}), 0);
        QCOMPARE(library.addTracks(0, {makeTrack(QStringLiteral("A"), QStringLiteral("X"))}), 0);
        QCOMPARE(changed.size(), 0);

        // Duplicate (case-insensitive title+artist) and empty-title entries are skipped.
        const int added = library.addTracks(
            id, {makeTrack(QStringLiteral("A"), QStringLiteral("X")),
                 makeTrack(QStringLiteral("B"), QStringLiteral("Y")),
                 makeTrack(QStringLiteral("a"), QStringLiteral("x")),
                 makeTrack(QString(), QStringLiteral("Z")),
                 makeTrack(QStringLiteral("C"), QStringLiteral("Y"))});
        QCOMPARE(added, 3);
        QCOMPARE(changed.size(), 1); // one signal for the whole batch
        QCOMPARE(library.tracks(id).size(), 3);
        QCOMPARE(library.tracks(id).at(0).title, QStringLiteral("A"));
        QCOMPARE(library.tracks(id).at(2).title, QStringLiteral("C"));
        QVERIFY(positionsOf(path, id) == QVector<int>({0, 1, 2}));

        // A later batch continues after the last position and skips what exists.
        QCOMPARE(library.addTracks(id, {makeTrack(QStringLiteral("B"), QStringLiteral("Y")),
                                        makeTrack(QStringLiteral("D"), QStringLiteral("Y"))}),
                 1);
        QVERIFY(positionsOf(path, id) == QVector<int>({0, 1, 2, 3}));
        QCOMPARE(library.tracks(id).last().title, QStringLiteral("D"));

        // Nothing new: no rows, no signal.
        changed.clear();
        QCOMPARE(library.addTracks(id, {makeTrack(QStringLiteral("D"), QStringLiteral("Y"))}), 0);
        QCOMPARE(changed.size(), 0);

        // Removing from the middle keeps positions contiguous.
        QVERIFY(library.removeTrack(id, makeTrack(QStringLiteral("B"), QStringLiteral("Y"))));
        QVERIFY(positionsOf(path, id) == QVector<int>({0, 1, 2}));
    }

    void setTrackArtworkOnlyFillsEmpty()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));
        const int id = library.createPlaylist(QStringLiteral("Art"));

        Track bare = makeTrack(QStringLiteral("Bare"), QStringLiteral("A"));
        bare.artworkUrl.clear();
        const Track covered = makeTrack(QStringLiteral("Covered"), QStringLiteral("A"));
        QCOMPARE(library.addTracks(id, {bare, covered}), 2);

        QCOMPARE(library.setTrackArtwork(id, {}), 0);
        QCOMPARE(library.setTrackArtwork(0, {{bare.id, QStringLiteral("https://x/bare.jpg")}}), 0);

        QSignalSpy changed(&library, &LocalLibrary::libraryChanged);
        const int updated = library.setTrackArtwork(
            id, {{bare.id, QStringLiteral("https://x/bare.jpg")},
                 {covered.id, QStringLiteral("https://x/other.jpg")},
                 {QStringLiteral("unknown"), QStringLiteral("https://x/none.jpg")}});
        QCOMPARE(updated, 1);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(library.tracks(id).at(0).artworkUrl, QStringLiteral("https://x/bare.jpg"));
        QCOMPARE(library.tracks(id).at(1).artworkUrl, covered.artworkUrl);

        // Already filled: a second pass changes nothing and stays quiet.
        changed.clear();
        QCOMPARE(library.setTrackArtwork(id, {{bare.id, QStringLiteral("https://x/new.jpg")}}), 0);
        QCOMPARE(changed.size(), 0);
        QCOMPARE(library.tracks(id).at(0).artworkUrl, QStringLiteral("https://x/bare.jpg"));
    }

    void playlistCoverUrlRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));

        const int withCover = library.createPlaylist(QStringLiteral("Covered"),
                                                     QStringLiteral("https://x/cover.jpg"));
        const int without = library.createPlaylist(QStringLiteral("Plain"));
        QCOMPARE(library.playlistCoverUrl(withCover), QStringLiteral("https://x/cover.jpg"));
        QVERIFY(library.playlistCoverUrl(without).isEmpty());
        QVERIFY(library.playlistCoverUrl(withCover + 1000).isEmpty());
        QVERIFY(library.playlistCoverUrl(0).isEmpty());

        const QVector<LocalPlaylist> all = library.playlists();
        QCOMPARE(all.size(), 2);
        QCOMPARE(all.at(0).coverUrl, QStringLiteral("https://x/cover.jpg"));
        QVERIFY(all.at(1).coverUrl.isEmpty());
    }

    void migratesLegacyPlaylistsWithoutCoverUrl()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/moodify.db");

        // A database from before playlists had folder_id and cover_url.
        const QString connection = QStringLiteral("tst_locallibrary_legacy");
        {
            QSqlDatabase legacy = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
            legacy.setDatabaseName(path);
            QVERIFY(legacy.open());
            QSqlQuery query(legacy);
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE playlists (id INTEGER PRIMARY KEY AUTOINCREMENT,"
                " name TEXT NOT NULL, created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL)")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO playlists (name, created_at, updated_at) VALUES ('Old', 1, 1)")));
        }
        QSqlDatabase::removeDatabase(connection);

        LocalLibrary library(path);
        QVERIFY(library.available());
        const QVector<LocalPlaylist> all = library.playlists();
        QCOMPARE(all.size(), 1);
        QCOMPARE(all.first().name, QStringLiteral("Old"));
        QCOMPARE(all.first().folderId, 0);
        QVERIFY(all.first().coverUrl.isEmpty());
        QVERIFY(library.playlistCoverUrl(all.first().id).isEmpty());

        // The migrated column is writable through the normal API.
        const int fresh = library.createPlaylist(QStringLiteral("New"),
                                                 QStringLiteral("https://x/c.jpg"));
        QCOMPARE(library.playlistCoverUrl(fresh), QStringLiteral("https://x/c.jpg"));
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
