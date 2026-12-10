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

// Read-only, like the library's own check, so it never checkpoints.
static QString quickCheck(const QString &databasePath)
{
    const QString connection = QStringLiteral("tst_locallibrary_check");
    QString result;
    {
        QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        database.setDatabaseName(databasePath);
        database.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (database.open()) {
            QSqlQuery query(database);
            if (query.exec(QStringLiteral("PRAGMA quick_check")) && query.next())
                result = query.value(0).toString();
            else
                result = query.lastError().text();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return result;
}

static int rootPageOf(const QString &databasePath, const QString &name, int *pageSize)
{
    const QString connection = QStringLiteral("tst_locallibrary_pages");
    int root = -1;
    {
        QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        database.setDatabaseName(databasePath);
        if (database.open()) {
            QSqlQuery query(database);
            if (query.exec(QStringLiteral("PRAGMA page_size")) && query.next())
                *pageSize = query.value(0).toInt();
            query.prepare(QStringLiteral("SELECT rootpage FROM sqlite_master WHERE name = ?"));
            query.addBindValue(name);
            if (query.exec() && query.next())
                root = query.value(0).toInt();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return root;
}

static QStringList filesStartingWith(const QString &dir, const QString &prefix)
{
    return QDir(dir).entryList({prefix + QLatin1Char('*')}, QDir::Files);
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

    void sameAlbumNameDifferentArtistsGetDistinctCoverKeys()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));

        QVERIFY(library.setLiked(makeTrack(QStringLiteral("One"), QStringLiteral("Weezer")), true));
        QVERIFY(library.setLiked(makeTrack(QStringLiteral("Two"), QStringLiteral("Kanye")), true));
        const QVector<Track> liked = library.likedTracks();
        QCOMPARE(liked.size(), 2);
        QVERIFY(liked.at(0).coverKey != liked.at(1).coverKey);

        Track legacy = makeTrack(QStringLiteral("Three"), QStringLiteral("Weezer"));
        legacy.coverKey = legacy.album;
        ensureDisplayData(legacy);
        QCOMPARE(legacy.coverKey, defaultCoverKey(legacy));
        QVERIFY(legacy.coverKey != legacy.album);

        Track chart = makeTrack(QStringLiteral("Four"), QStringLiteral("Weezer"));
        chart.coverKey = QStringLiteral("chart:#1  Four");
        ensureDisplayData(chart);
        QCOMPARE(chart.coverKey, QStringLiteral("chart:#1  Four"));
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

    // A WAL written against a different main file (what split AppData
    // redirection produced) must not take the intact main file down with it.
    void damagedWalFallsBackToMainFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/moodify.db");
        const QString other = dir.path() + QStringLiteral("/other.db");
        const QString strayWal = dir.path() + QStringLiteral("/stray-wal");

        {
            LocalLibrary library(other);
            const int base = library.createPlaylist(QStringLiteral("Base"));
            for (int i = 0; i < 40; ++i)
                library.addTrack(base, makeTrack(QStringLiteral("Base %1").arg(i),
                                                 QStringLiteral("Artist")));
        }
        {
            LocalLibrary library(other);
            const int later = library.createPlaylist(QStringLiteral("Later"));
            QVector<Track> tracks;
            for (int i = 0; i < 60; ++i)
                tracks << makeTrack(QStringLiteral("Later %1").arg(i), QStringLiteral("Artist"));
            QCOMPARE(library.addTracks(later, tracks), 60);
            QVERIFY(QFile::copy(other + QStringLiteral("-wal"), strayWal));
        }
        {
            LocalLibrary library(path);
            for (int p = 0; p < 3; ++p) {
                const int id = library.createPlaylist(QStringLiteral("Mine %1").arg(p));
                QVector<Track> tracks;
                for (int i = 0; i < 25; ++i)
                    tracks << makeTrack(QStringLiteral("Mine %1-%2").arg(p).arg(i),
                                        QStringLiteral("Me"));
                QCOMPARE(library.addTracks(id, tracks), 25);
            }
            QVERIFY(library.setLiked(makeTrack(QStringLiteral("Loved"), QStringLiteral("Me")), true));
        }
        QVERIFY(!QFileInfo::exists(path + QStringLiteral("-wal")));
        QVERIFY(QFile::copy(strayWal, path + QStringLiteral("-wal")));
        QVERIFY2(quickCheck(path) != QStringLiteral("ok"), "fixture should be damaged");

        LocalLibrary library(path);
        QVERIFY(library.available());
        QVERIFY(!library.recoveryNotice().isEmpty());
        const QVector<LocalPlaylist> playlists = library.playlists();
        QCOMPARE(playlists.size(), 3);
        for (const LocalPlaylist &playlist : playlists)
            QCOMPARE(library.tracks(playlist.id).size(), 25);
        QCOMPARE(library.likedTracks().size(), 1);
        QVERIFY(!filesStartingWith(dir.path(), QStringLiteral("moodify.db.damaged-")).isEmpty());

        const int added = library.createPlaylist(QStringLiteral("After repair"));
        QVERIFY(added > 0);
        QVERIFY(library.addTrack(added, makeTrack(QStringLiteral("New"), QStringLiteral("Me"))));
    }

    void damagedMainFileIsRebuiltFromReadableRows()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/moodify.db");
        {
            LocalLibrary library(path);
            for (int p = 0; p < 2; ++p) {
                const int id = library.createPlaylist(QStringLiteral("List %1").arg(p));
                QVector<Track> tracks;
                for (int i = 0; i < 30; ++i)
                    tracks << makeTrack(QStringLiteral("Song %1-%2").arg(p).arg(i),
                                        QStringLiteral("Band"));
                QCOMPARE(library.addTracks(id, tracks), 30);
            }
            QVERIFY(library.setLiked(makeTrack(QStringLiteral("Fav"), QStringLiteral("Band")), true));
        }

        int pageSize = 0;
        const int indexRoot =
            rootPageOf(path, QStringLiteral("sqlite_autoindex_playlist_tracks_1"), &pageSize);
        QVERIFY(indexRoot > 1 && pageSize > 0);
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.seek(qint64(indexRoot - 1) * pageSize));
            file.write(QByteArray(64, char(0xFF)));
        }
        QVERIFY2(quickCheck(path) != QStringLiteral("ok"), "fixture should be damaged");

        LocalLibrary library(path);
        QVERIFY(library.available());
        QVERIFY(!library.recoveryNotice().isEmpty());
        const QVector<LocalPlaylist> playlists = library.playlists();
        QCOMPARE(playlists.size(), 2);
        for (const LocalPlaylist &playlist : playlists)
            QCOMPARE(library.tracks(playlist.id).size(), 30);
        QCOMPARE(library.likedTracks().size(), 1);
        QCOMPARE(quickCheck(path), QStringLiteral("ok"));
        QVERIFY(!filesStartingWith(dir.path(), QStringLiteral("moodify.db.damaged-")).isEmpty());
    }

    void tracksCarryDateAdded()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));
        const int id = library.createPlaylist(QStringLiteral("Dated"));
        QVERIFY(library.addTrack(id, makeTrack(QStringLiteral("Now"), QStringLiteral("Me"))));
        const QVector<Track> tracks = library.tracks(id);
        QCOMPARE(tracks.size(), 1);
        QCOMPARE(tracks.first().dateAdded,
                 QLocale().toString(QDate::currentDate(), QStringLiteral("d MMM yyyy")));
    }

    void migratesLegacyTracksWithoutDateAdded()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/moodify.db");
        const QString connection = QStringLiteral("tst_locallibrary_legacy_tracks");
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
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE playlist_tracks (playlist_id INTEGER NOT NULL,"
                " position INTEGER NOT NULL, external_id TEXT, title TEXT, artist TEXT,"
                " album TEXT, artwork_url TEXT, cover_key TEXT, color1 TEXT, color2 TEXT,"
                " duration_sec INTEGER, source INTEGER, local_file TEXT,"
                " PRIMARY KEY (playlist_id, position))")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO playlist_tracks (playlist_id, position, title, artist)"
                " VALUES (1, 0, 'Before', 'Them')")));
        }
        QSqlDatabase::removeDatabase(connection);

        LocalLibrary library(path);
        QVERIFY(library.available());
        QVector<Track> tracks = library.tracks(1);
        QCOMPARE(tracks.size(), 1);
        QVERIFY(tracks.first().dateAdded.isEmpty());

        QVERIFY(library.addTrack(1, makeTrack(QStringLiteral("After"), QStringLiteral("Them"))));
        tracks = library.tracks(1);
        QCOMPARE(tracks.size(), 2);
        QVERIFY(!tracks.last().dateAdded.isEmpty());
    }

    void tasteFeedbackKeySetRoundTrip()
    {
        // Regression: QSet construction from two separate
        // tasteFeedbackKeys() temporaries iterated past the first
        // list's end (mismatched iterators) and crashed the app on
        // startup whenever any taste row existed.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));
        QVERIFY(library.available());
        QVERIFY(library.tasteFeedbackKeySet(TasteFeedbackKind::Hide).isEmpty());

        QVERIFY(library.setTasteFeedback(TasteFeedbackKind::Hide,
                                         QStringLiteral("Nova Lane|Electric Blue"), true));
        QVERIFY(library.setTasteFeedback(TasteFeedbackKind::BanArtist,
                                         QStringLiteral("nova lane"), true));
        QCOMPARE(library.tasteFeedbackKeySet(TasteFeedbackKind::Hide),
                 QSet<QString>{QStringLiteral("Nova Lane|Electric Blue")});
        QCOMPARE(library.tasteFeedbackKeySet(TasteFeedbackKind::BanArtist),
                 QSet<QString>{QStringLiteral("nova lane")});
        QVERIFY(library.tasteFeedbackKeySet(TasteFeedbackKind::Dislike).isEmpty());
    }

    void audioFeaturesRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LocalLibrary library(dir.path() + QStringLiteral("/moodify.db"));
        QVERIFY(library.available());

        const QString key = QStringLiteral("Nova Lane|Rainy Window");
        QVERIFY(!library.audioFeatures(key).isValid());

        AudioFeatures features;
        features.energy = 0.62;
        features.tempoBpm = 118.5;
        features.centroidHz = 2340.0;
        features.zeroCrossingRate = 0.084;
        QVERIFY(library.setAudioFeatures(key, features));

        const AudioFeatures stored = library.audioFeatures(key);
        QVERIFY(stored.isValid());
        QVERIFY(qAbs(stored.energy - 0.62) < 1e-9);
        QVERIFY(qAbs(stored.tempoBpm - 118.5) < 1e-9);
        QVERIFY(qAbs(stored.centroidHz - 2340.0) < 1e-9);
        QVERIFY(qAbs(stored.zeroCrossingRate - 0.084) < 1e-9);

        // Re-analysis replaces in place rather than duplicating the row.
        features.tempoBpm = 121.0;
        QVERIFY(library.setAudioFeatures(key, features));
        QCOMPARE(library.allAudioFeatures().size(), 1);
        QVERIFY(qAbs(library.audioFeatures(key).tempoBpm - 121.0) < 1e-9);

        // Invalid features are never stored.
        QVERIFY(!library.setAudioFeatures(QStringLiteral("Nobody|Nothing"), AudioFeatures()));
        QCOMPARE(library.allAudioFeatures().size(), 1);
    }

    void healthyDatabaseIsLeftAlone()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + QStringLiteral("/moodify.db");
        {
            LocalLibrary library(path);
            QVERIFY(library.createPlaylist(QStringLiteral("Fine")) > 0);
        }
        LocalLibrary library(path);
        QVERIFY(library.recoveryNotice().isEmpty());
        QCOMPARE(library.playlists().size(), 1);
        QVERIFY(filesStartingWith(dir.path(), QStringLiteral("moodify.db.damaged-")).isEmpty());
    }
};

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    TestLocalLibrary test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_locallibrary.moc"
