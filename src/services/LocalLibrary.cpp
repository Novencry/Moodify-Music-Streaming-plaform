#include "LocalLibrary.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>

namespace moodify {

namespace {

enum class Health { Healthy, Damaged, Unknown };

bool isCorruptionError(const QSqlError &error)
{
    // SQLITE_CORRUPT (11) and SQLITE_NOTADB (26), including extended codes.
    const int code = error.nativeErrorCode().toInt();
    return (code & 0xff) == 11 || (code & 0xff) == 26;
}

// Read-only, so closing it can never checkpoint a damaged WAL into the
// main file. Unknown (cannot open, locked) never counts as damaged: only
// a proven corruption may move the user's files.
Health checkHealth(const QString &path)
{
    const QString name =
        QStringLiteral("moodify-check-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    Health health = Health::Unknown;
    {
        QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        database.setDatabaseName(path);
        database.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (database.open()) {
            QSqlQuery query(database);
            if (query.exec(QStringLiteral("PRAGMA quick_check"))) {
                QStringList problems;
                while (query.next())
                    problems << query.value(0).toString();
                if (isCorruptionError(query.lastError()))
                    health = Health::Damaged;
                else if (problems == QStringList{QStringLiteral("ok")})
                    health = Health::Healthy;
                else if (!problems.isEmpty())
                    health = Health::Damaged;
            } else if (isCorruptionError(query.lastError())) {
                health = Health::Damaged;
            }
        }
        database.close();
    }
    QSqlDatabase::removeDatabase(name);
    return health;
}

QStringList tableColumns(QSqlDatabase database, const QString &schema, const QString &table)
{
    QStringList columns;
    QSqlQuery query(database);
    if (query.exec(QStringLiteral("PRAGMA %1.table_info(%2)").arg(schema, table))) {
        while (query.next())
            columns << query.value(1).toString();
    }
    return columns;
}

} // namespace

LocalLibrary *LocalLibrary::instance()
{
    static LocalLibrary *library = new LocalLibrary(qApp);
    return library;
}

LocalLibrary::LocalLibrary(QObject *parent) : LocalLibrary(QString(), parent)
{
}

LocalLibrary::LocalLibrary(const QString &databasePath, QObject *parent)
    : QObject(parent)
{
    m_databasePath = databasePath;
    m_available = openDatabase();
    // Close while the application object still exists: the singleton is
    // parented to qApp, so its destructor otherwise runs during
    // ~QCoreApplication, after QCoreApplication::instance() has been
    // cleared, and QSqlDatabase warns "requires a QCoreApplication"
    // (and may refuse the removal) on every quit.
    if (QCoreApplication::instance())
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
                [this] { closeDatabase(); });
}

LocalLibrary::~LocalLibrary()
{
    closeDatabase();
}

void LocalLibrary::closeDatabase()
{
    if (!QCoreApplication::instance())
        return;
    if (QSqlDatabase::contains(m_connectionName)) {
        {
            QSqlDatabase database = QSqlDatabase::database(m_connectionName);
            database.close();
        }
        QSqlDatabase::removeDatabase(m_connectionName);
    }
}

QSqlDatabase LocalLibrary::db() const
{
    return QSqlDatabase::database(m_connectionName);
}

QString LocalLibrary::databasePath() const
{
    if (!m_databasePath.isEmpty())
        return m_databasePath;
    const QString dir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return dir + QStringLiteral("/moodify.db");
}

bool LocalLibrary::openDatabase()
{
    const QString path = databasePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (QFileInfo::exists(path))
        recoverIfDamaged(path);

    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                      m_connectionName);
    database.setDatabaseName(path);
    if (!database.open()) {
        qWarning() << "LocalLibrary: could not open" << databasePath()
                   << ":" << database.lastError().text();
        return false;
    }

    // WAL + NORMAL synchronous: concurrent-safe and much cheaper than
    // rollback-journal DELETE-mode commits for our frequent small writes.
    {
        QSqlQuery pragma(database);
        pragma.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
        pragma.exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    }

    const QStringList statements = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS folders ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " name TEXT NOT NULL,"
            " created_at INTEGER NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS playlists ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " name TEXT NOT NULL,"
            " created_at INTEGER NOT NULL,"
            " updated_at INTEGER NOT NULL,"
            " folder_id INTEGER NOT NULL DEFAULT 0,"
            " cover_url TEXT NOT NULL DEFAULT '')"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS playlist_tracks ("
            " playlist_id INTEGER NOT NULL,"
            " position INTEGER NOT NULL,"
            " external_id TEXT,"
            " title TEXT,"
            " artist TEXT,"
            " album TEXT,"
            " artwork_url TEXT,"
            " cover_key TEXT,"
            " color1 TEXT,"
            " color2 TEXT,"
            " duration_sec INTEGER,"
            " source INTEGER,"
            " local_file TEXT,"
            " added_at INTEGER NOT NULL DEFAULT 0,"
            " PRIMARY KEY (playlist_id, position))"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS liked_tracks ("
            " external_id TEXT,"
            " title TEXT,"
            " artist TEXT,"
            " album TEXT,"
            " artwork_url TEXT,"
            " cover_key TEXT,"
            " color1 TEXT,"
            " color2 TEXT,"
            " duration_sec INTEGER,"
            " source INTEGER,"
            " local_file TEXT,"
            " liked_at INTEGER NOT NULL)"),
        QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_liked_title_artist ON liked_tracks"
            "(title COLLATE NOCASE, artist COLLATE NOCASE)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS downloads ("
            " track_key TEXT PRIMARY KEY,"
            " external_id TEXT, title TEXT, artist TEXT, album TEXT,"
            " artwork_url TEXT, cover_key TEXT, color1 TEXT, color2 TEXT,"
            " duration_sec INTEGER, source INTEGER, local_file TEXT,"
            " playlist_id INTEGER NOT NULL DEFAULT 0,"
            " downloaded_at INTEGER NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS taste_feedback ("
            " kind TEXT NOT NULL, key TEXT NOT NULL,"
            " created_at INTEGER NOT NULL,"
            " PRIMARY KEY (kind, key))"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS audio_features ("
            " track_key TEXT PRIMARY KEY,"
            " energy REAL NOT NULL DEFAULT 0,"
            " tempo_bpm REAL NOT NULL DEFAULT 0,"
            " centroid_hz REAL NOT NULL DEFAULT 0,"
            " zero_crossing_rate REAL NOT NULL DEFAULT 0,"
            " analyzed_at INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS podcast_subscriptions ("
            " feed_url TEXT PRIMARY KEY, title TEXT, artwork_url TEXT,"
            " auto_download INTEGER NOT NULL DEFAULT 0,"
            " last_checked INTEGER NOT NULL DEFAULT 0,"
            " created_at INTEGER NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS podcast_episodes ("
            " feed_url TEXT NOT NULL, guid TEXT NOT NULL, title TEXT,"
            " audio_url TEXT, duration_sec INTEGER NOT NULL DEFAULT 0,"
            " published_at INTEGER NOT NULL DEFAULT 0, local_file TEXT,"
            " resume_ms INTEGER NOT NULL DEFAULT 0,"
            " finished INTEGER NOT NULL DEFAULT 0,"
            " PRIMARY KEY (feed_url, guid))"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS smart_playlists ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " name TEXT NOT NULL, kind TEXT NOT NULL, params TEXT,"
            " generated_at INTEGER NOT NULL,"
            " UNIQUE (name, kind))"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS smart_tracks ("
            " smart_id INTEGER NOT NULL, position INTEGER NOT NULL,"
            " external_id TEXT, title TEXT, artist TEXT, album TEXT,"
            " artwork_url TEXT, cover_key TEXT, color1 TEXT, color2 TEXT,"
            " duration_sec INTEGER, source INTEGER, local_file TEXT,"
            " PRIMARY KEY (smart_id, position))"),
    };
    for (const QString &statement : statements) {
        QSqlQuery query(db());
        if (!query.exec(statement)) {
            qWarning() << "LocalLibrary: schema setup failed:"
                       << query.lastError().text();
            return false;
        }
    }

    // Migrations for databases created before these playlist columns existed.
    {
        QSet<QString> columnNames;
        QSqlQuery columns(db());
        if (columns.exec(QStringLiteral("PRAGMA table_info(playlists)"))) {
            while (columns.next())
                columnNames.insert(columns.value(1).toString());
        }
        if (!columnNames.contains(QStringLiteral("folder_id"))) {
            QSqlQuery migrate(db());
            migrate.exec(QStringLiteral(
                "ALTER TABLE playlists ADD COLUMN folder_id INTEGER NOT NULL DEFAULT 0"));
        }
        if (!columnNames.contains(QStringLiteral("cover_url"))) {
            QSqlQuery migrate(db());
            migrate.exec(QStringLiteral(
                "ALTER TABLE playlists ADD COLUMN cover_url TEXT NOT NULL DEFAULT ''"));
        }

        QSet<QString> trackColumns;
        QSqlQuery trackInfo(db());
        if (trackInfo.exec(QStringLiteral("PRAGMA table_info(playlist_tracks)"))) {
            while (trackInfo.next())
                trackColumns.insert(trackInfo.value(1).toString());
        }
        if (!trackColumns.contains(QStringLiteral("added_at"))) {
            QSqlQuery migrate(db());
            migrate.exec(QStringLiteral(
                "ALTER TABLE playlist_tracks ADD COLUMN added_at INTEGER NOT NULL DEFAULT 0"));
        }
    }

    // After the migrations: an old playlists table has no folder_id until
    // the ALTER above, and indexing it earlier made the whole library
    // unavailable for databases created before folders existed.
    QSqlQuery index(db());
    if (!index.exec(QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_playlists_folder ON playlists(folder_id)"))) {
        qWarning() << "LocalLibrary: folder index setup failed:" << index.lastError().text();
        return false;
    }

    if (!m_salvageSource.isEmpty()) {
        const int recovered = salvageFrom(m_salvageSource);
        m_recoveryNotice = tr("Your library database was damaged, so Moodify rebuilt it and "
                              "recovered %n item(s) from it. Some playlists or songs may be "
                              "missing. The damaged file was kept as %1.",
                              nullptr, recovered)
                               .arg(QDir::toNativeSeparators(m_salvageSource));
        m_salvageSource.clear();
    }
    return true;
}

void LocalLibrary::recoverIfDamaged(const QString &path)
{
    if (checkHealth(path) != Health::Damaged)
        return;

    const QString aside = path + QStringLiteral(".damaged-")
        + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    qWarning() << "LocalLibrary: database is damaged, recovering" << path;

    // A WAL out of step with the main file is the usual cause, and the main
    // file is then intact up to its last checkpoint. The ".wal" names keep
    // SQLite from pairing the set-aside journal with anything again.
    const QString walPath = path + QStringLiteral("-wal");
    const bool hadWal = QFileInfo::exists(walPath);
    for (const QString &suffix : {QStringLiteral("-wal"), QStringLiteral("-shm")}) {
        const QString journal = path + suffix;
        if (QFileInfo::exists(journal)
            && !QFile::rename(journal, aside + QLatin1Char('.') + suffix.mid(1))) {
            qWarning() << "LocalLibrary: could not set aside" << journal
                       << "(is another Moodify running?)";
            return;
        }
    }

    if (hadWal && checkHealth(path) == Health::Healthy) {
        const QString savedAt = QFileInfo(path).lastModified().toString(
            QStringLiteral("d MMM yyyy, HH:mm"));
        m_recoveryNotice =
            tr("Your library database was damaged, so Moodify restored it from its last "
               "saved state (%1). Changes made after that may be missing. The damaged "
               "journal was kept as %2.")
                .arg(savedAt, QDir::toNativeSeparators(aside + QStringLiteral(".wal")));
        qWarning() << "LocalLibrary: restored from the main file saved at" << savedAt;
        return;
    }

    if (!QFile::rename(path, aside)) {
        qWarning() << "LocalLibrary: could not set aside the damaged database" << path;
        return;
    }
    m_salvageSource = aside;
}

// Copies every readable row of the damaged file into the fresh database:
// the whole table at once when possible, else row by row past bad pages.
int LocalLibrary::salvageFrom(const QString &damagedPath)
{
    QSqlQuery attach(db());
    attach.prepare(QStringLiteral("ATTACH DATABASE ? AS damaged"));
    attach.addBindValue(damagedPath);
    if (!attach.exec()) {
        qWarning() << "LocalLibrary: could not open the damaged copy:"
                   << attach.lastError().text();
        return 0;
    }

    constexpr int kMaxRowidGap = 1000;
    int recovered = 0;
    db().transaction();
    for (const QString &table : {QStringLiteral("folders"), QStringLiteral("playlists"),
                                 QStringLiteral("playlist_tracks"),
                                 QStringLiteral("liked_tracks")}) {
        const QStringList damagedColumns = tableColumns(db(), QStringLiteral("damaged"), table);
        QStringList columns;
        for (const QString &column : tableColumns(db(), QStringLiteral("main"), table)) {
            if (damagedColumns.contains(column))
                columns << column;
        }
        if (columns.isEmpty())
            continue;
        const QString list = columns.join(QStringLiteral(", "));
        const QString copy = QStringLiteral("INSERT OR IGNORE INTO main.%1 (%2) SELECT %2 FROM "
                                            "damaged.%1")
                                 .arg(table, list);

        QSqlQuery whole(db());
        if (whole.exec(copy)) {
            recovered += qMax(0, whole.numRowsAffected());
            continue;
        }
        QSqlQuery single(db());
        single.prepare(copy + QStringLiteral(" WHERE rowid = ?"));
        int gap = 0;
        for (qint64 rowid = 1; gap < kMaxRowidGap; ++rowid) {
            single.bindValue(0, rowid);
            if (single.exec() && single.numRowsAffected() > 0) {
                ++recovered;
                gap = 0;
            } else {
                ++gap;
            }
        }
    }
    db().commit();

    QSqlQuery detach(db());
    detach.exec(QStringLiteral("DETACH DATABASE damaged"));
    qWarning() << "LocalLibrary: salvaged" << recovered << "rows from" << damagedPath;
    return recovered;
}

bool LocalLibrary::touchPlaylist(int playlistId)
{
    QSqlQuery query(db());
    query.prepare(QStringLiteral("UPDATE playlists SET updated_at = ? WHERE id = ?"));
    query.addBindValue(QDateTime::currentMSecsSinceEpoch());
    query.addBindValue(playlistId);
    return query.exec();
}

QVector<LocalPlaylist> LocalLibrary::playlists() const
{
    QVector<LocalPlaylist> result;
    if (!m_available)
        return result;

    // Single query: track count via JOIN/GROUP BY and first-track
    // artwork via a MIN(position) join (was a correlated COUNT plus one
    // extra query per playlist).
    QSqlQuery query(db());
    if (!query.exec(QStringLiteral(
            "SELECT p.id, p.name, p.updated_at, p.folder_id, p.cover_url,"
            " COUNT(t.playlist_id), fa.artwork_url, fa.cover_key"
            " FROM playlists p"
            " LEFT JOIN playlist_tracks t ON t.playlist_id = p.id"
            " LEFT JOIN playlist_tracks fa ON fa.playlist_id = p.id"
            "   AND fa.position = (SELECT MIN(position) FROM playlist_tracks"
            "                      WHERE playlist_id = p.id)"
            " GROUP BY p.id"
            " ORDER BY p.created_at ASC, p.id ASC"))) {
        qWarning() << "LocalLibrary: playlists query failed:"
                   << query.lastError().text();
        return result;
    }

    while (query.next()) {
        LocalPlaylist playlist;
        playlist.id = query.value(0).toInt();
        playlist.name = query.value(1).toString();
        playlist.updatedAt = query.value(2).toLongLong();
        playlist.folderId = query.value(3).toInt();
        playlist.coverUrl = query.value(4).toString();
        playlist.trackCount = query.value(5).toInt();
        playlist.firstArtworkUrl = query.value(6).toString();
        playlist.firstCoverKey = query.value(7).toString();
        result.append(playlist);
    }
    return result;
}

QString LocalLibrary::playlistCoverUrl(int playlistId) const
{
    if (!m_available)
        return {};
    QSqlQuery query(db());
    query.prepare(QStringLiteral("SELECT cover_url FROM playlists WHERE id = ?"));
    query.addBindValue(playlistId);
    if (query.exec() && query.next())
        return query.value(0).toString();
    return {};
}

QVector<Track> LocalLibrary::tracks(int playlistId) const
{
    QVector<Track> result;
    if (!m_available)
        return result;

    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "SELECT external_id, title, artist, album, artwork_url, cover_key,"
        " color1, color2, duration_sec, source, local_file, added_at"
        " FROM playlist_tracks WHERE playlist_id = ? ORDER BY position ASC"));
    query.addBindValue(playlistId);
    if (!query.exec()) {
        qWarning() << "LocalLibrary: tracks query failed:"
                   << query.lastError().text();
        return result;
    }

    while (query.next()) {
        Track track;
        track.id = query.value(0).toString();
        track.title = query.value(1).toString();
        track.artist = query.value(2).toString();
        track.album = query.value(3).toString();
        track.artworkUrl = query.value(4).toString();
        track.coverKey = query.value(5).toString();
        track.color1 = QColor(query.value(6).toString());
        track.color2 = QColor(query.value(7).toString());
        track.durationSec = query.value(8).toInt();
        track.source = static_cast<TrackSource>(query.value(9).toInt());
        track.localFile = query.value(10).toString();
        const qint64 addedAt = query.value(11).toLongLong();
        if (addedAt > 0) {
            track.dateAdded = QLocale().toString(QDateTime::fromMSecsSinceEpoch(addedAt).date(),
                                                 QStringLiteral("d MMM yyyy"));
        }
        ensureDisplayData(track);
        result.append(track);
    }
    return result;
}

QVector<Track> LocalLibrary::likedTracks() const
{
    QVector<Track> result;
    if (!m_available)
        return result;

    QSqlQuery query(db());
    if (!query.exec(QStringLiteral(
            "SELECT external_id, title, artist, album, artwork_url, cover_key,"
            " color1, color2, duration_sec, source, local_file"
            " FROM liked_tracks ORDER BY liked_at DESC"))) {
        qWarning() << "LocalLibrary: likedTracks query failed:"
                   << query.lastError().text();
        return result;
    }

    while (query.next()) {
        Track track;
        track.id = query.value(0).toString();
        track.title = query.value(1).toString();
        track.artist = query.value(2).toString();
        track.album = query.value(3).toString();
        track.artworkUrl = query.value(4).toString();
        track.coverKey = query.value(5).toString();
        track.color1 = QColor(query.value(6).toString());
        track.color2 = QColor(query.value(7).toString());
        track.durationSec = query.value(8).toInt();
        track.source = static_cast<TrackSource>(query.value(9).toInt());
        track.localFile = query.value(10).toString();
        ensureDisplayData(track);
        result.append(track);
    }
    return result;
}

bool LocalLibrary::isLiked(const Track &track) const
{
    if (!m_available || track.title.trimmed().isEmpty())
        return false;

    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "SELECT COUNT(*) FROM liked_tracks"
        " WHERE title = ? COLLATE NOCASE AND artist = ? COLLATE NOCASE"));
    query.addBindValue(track.title);
    query.addBindValue(track.artist);
    return query.exec() && query.next() && query.value(0).toInt() > 0;
}

bool LocalLibrary::setLiked(const Track &track, bool liked)
{
    if (!m_available || track.title.trimmed().isEmpty())
        return false;

    if (!liked) {
        QSqlQuery query(db());
        query.prepare(QStringLiteral(
            "DELETE FROM liked_tracks"
            " WHERE title = ? COLLATE NOCASE AND artist = ? COLLATE NOCASE"));
        query.addBindValue(track.title);
        query.addBindValue(track.artist);
        if (!query.exec()) {
            qWarning() << "LocalLibrary: unlike failed:" << query.lastError().text();
            return false;
        }
        if (query.numRowsAffected() > 0) {
            emit likedChanged(track, false);
            emit libraryChanged();
        }
        return true;
    }

    if (isLiked(track))
        return true;

    if (!db().transaction())
        return false;

    Track stored = track;
    ensureDisplayData(stored);
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "INSERT INTO liked_tracks (external_id, title, artist, album,"
        " artwork_url, cover_key, color1, color2, duration_sec, source,"
        " local_file, liked_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    query.addBindValue(stored.id);
    query.addBindValue(stored.title);
    query.addBindValue(stored.artist);
    query.addBindValue(stored.album);
    query.addBindValue(stored.artworkUrl);
    query.addBindValue(stored.coverKey);
    query.addBindValue(stored.color1.isValid() ? stored.color1.name() : QString());
    query.addBindValue(stored.color2.isValid() ? stored.color2.name() : QString());
    query.addBindValue(stored.durationSec);
    query.addBindValue(int(stored.source));
    query.addBindValue(stored.localFile);
    query.addBindValue(QDateTime::currentMSecsSinceEpoch());
    if (!query.exec()) {
        qWarning() << "LocalLibrary: like failed:" << query.lastError().text();
        db().rollback();
        return false;
    }
    if (!db().commit()) {
        qWarning() << "LocalLibrary: like commit failed:" << db().lastError().text();
        db().rollback();
        return false;
    }
    emit likedChanged(stored, true);
    emit libraryChanged();
    return true;
}

int LocalLibrary::createPlaylist(const QString &name, const QString &coverUrl)
{
    if (!m_available)
        return -1;
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return -1;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "INSERT INTO playlists (name, created_at, updated_at, cover_url)"
        " VALUES (?, ?, ?, ?)"));
    query.addBindValue(trimmed);
    query.addBindValue(now);
    query.addBindValue(now);
    query.addBindValue(coverUrl.isNull() ? QStringLiteral("") : coverUrl);
    if (!query.exec()) {
        qWarning() << "LocalLibrary: createPlaylist failed:"
                   << query.lastError().text();
        return -1;
    }
    const int id = query.lastInsertId().toInt();
    emit libraryChanged();
    return id;
}

bool LocalLibrary::renamePlaylist(int playlistId, const QString &name)
{
    if (!m_available || playlistId <= 0 || name.trimmed().isEmpty())
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("UPDATE playlists SET name = ?, updated_at = ? WHERE id = ?"));
    query.addBindValue(name.trimmed());
    query.addBindValue(QDateTime::currentMSecsSinceEpoch());
    query.addBindValue(playlistId);
    if (!query.exec() || query.numRowsAffected() == 0)
        return false;
    emit libraryChanged();
    return true;
}

bool LocalLibrary::deletePlaylist(int playlistId)
{
    if (!m_available || playlistId <= 0)
        return false;
    if (!db().transaction())
        return false;
    bool ok = true;
    {
        QSqlQuery tracksQuery(db());
        tracksQuery.prepare(QStringLiteral("DELETE FROM playlist_tracks WHERE playlist_id = ?"));
        tracksQuery.addBindValue(playlistId);
        ok = tracksQuery.exec();
    }
    if (ok) {
        QSqlQuery query(db());
        query.prepare(QStringLiteral("DELETE FROM playlists WHERE id = ?"));
        query.addBindValue(playlistId);
        ok = query.exec() && query.numRowsAffected() > 0;
    }
    if (ok && !db().commit()) {
        qWarning() << "LocalLibrary: commit failed:" << db().lastError().text();
        ok = false;
    }
    if (!ok)
        db().rollback();
    else
        emit libraryChanged();
    return ok;
}

bool LocalLibrary::setPlaylistFolder(int playlistId, int folderId)
{
    if (!m_available || playlistId <= 0)
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "UPDATE playlists SET folder_id = ?, updated_at = ? WHERE id = ?"));
    query.addBindValue(folderId);
    query.addBindValue(QDateTime::currentMSecsSinceEpoch());
    query.addBindValue(playlistId);
    if (!query.exec() || query.numRowsAffected() == 0)
        return false;
    emit libraryChanged();
    return true;
}

QVector<LocalFolder> LocalLibrary::folders() const
{
    QVector<LocalFolder> result;
    if (!m_available)
        return result;

    QSqlQuery query(db());
    if (!query.exec(QStringLiteral(
            "SELECT f.id, f.name,"
            " (SELECT COUNT(*) FROM playlists p WHERE p.folder_id = f.id)"
            " FROM folders f ORDER BY f.created_at ASC, f.id ASC"))) {
        qWarning() << "LocalLibrary: folders query failed:"
                   << query.lastError().text();
        return result;
    }
    while (query.next()) {
        LocalFolder folder;
        folder.id = query.value(0).toInt();
        folder.name = query.value(1).toString();
        folder.playlistCount = query.value(2).toInt();
        result.append(folder);
    }
    return result;
}

int LocalLibrary::createFolder(const QString &name)
{
    if (!m_available || name.trimmed().isEmpty())
        return -1;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "INSERT INTO folders (name, created_at) VALUES (?, ?)"));
    query.addBindValue(name.trimmed());
    query.addBindValue(QDateTime::currentMSecsSinceEpoch());
    if (!query.exec()) {
        qWarning() << "LocalLibrary: createFolder failed:"
                   << query.lastError().text();
        return -1;
    }
    const int id = query.lastInsertId().toInt();
    emit libraryChanged();
    return id;
}

bool LocalLibrary::renameFolder(int folderId, const QString &name)
{
    if (!m_available || folderId <= 0 || name.trimmed().isEmpty())
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("UPDATE folders SET name = ? WHERE id = ?"));
    query.addBindValue(name.trimmed());
    query.addBindValue(folderId);
    if (!query.exec() || query.numRowsAffected() == 0)
        return false;
    emit libraryChanged();
    return true;
}

bool LocalLibrary::deleteFolder(int folderId)
{
    if (!m_available || folderId <= 0)
        return false;
    if (!db().transaction())
        return false;
    bool ok = true;
    {
        QSqlQuery unfile(db());
        unfile.prepare(QStringLiteral(
            "UPDATE playlists SET folder_id = 0 WHERE folder_id = ?"));
        unfile.addBindValue(folderId);
        ok = unfile.exec();
    }
    if (ok) {
        QSqlQuery query(db());
        query.prepare(QStringLiteral("DELETE FROM folders WHERE id = ?"));
        query.addBindValue(folderId);
        ok = query.exec() && query.numRowsAffected() > 0;
    }
    if (ok && !db().commit()) {
        qWarning() << "LocalLibrary: commit failed:" << db().lastError().text();
        ok = false;
    }
    if (!ok)
        db().rollback();
    else
        emit libraryChanged();
    return ok;
}

namespace {

QString dedupeKey(const QString &title, const QString &artist)
{
    return title.toLower() + QLatin1Char('\x1f') + artist.toLower();
}

bool bindAndInsertTrack(QSqlQuery &insert, int playlistId, int position, const Track &track)
{
    Track stored = track;
    ensureDisplayData(stored);
    insert.addBindValue(playlistId);
    insert.addBindValue(position);
    insert.addBindValue(stored.id);
    insert.addBindValue(stored.title);
    insert.addBindValue(stored.artist);
    insert.addBindValue(stored.album);
    insert.addBindValue(stored.artworkUrl);
    insert.addBindValue(stored.coverKey);
    insert.addBindValue(stored.color1.isValid() ? stored.color1.name() : QString());
    insert.addBindValue(stored.color2.isValid() ? stored.color2.name() : QString());
    insert.addBindValue(stored.durationSec);
    insert.addBindValue(int(stored.source));
    insert.addBindValue(stored.localFile);
    insert.addBindValue(QDateTime::currentMSecsSinceEpoch());
    return insert.exec();
}

const QString kInsertTrackSql = QStringLiteral(
    "INSERT INTO playlist_tracks (playlist_id, position, external_id, title,"
    " artist, album, artwork_url, cover_key, color1, color2, duration_sec,"
    " source, local_file, added_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");

} // namespace

bool LocalLibrary::addTrack(int playlistId, const Track &track)
{
    return addTracks(playlistId, {track}) > 0;
}

int LocalLibrary::addTracks(int playlistId, const QVector<Track> &tracks)
{
    if (!m_available || playlistId <= 0 || tracks.isEmpty())
        return 0;

    QSet<QString> seen;
    int position = 0;
    {
        QSqlQuery existing(db());
        existing.prepare(QStringLiteral(
            "SELECT title, artist, position FROM playlist_tracks WHERE playlist_id = ?"));
        existing.addBindValue(playlistId);
        if (!existing.exec()) {
            qWarning() << "LocalLibrary: addTracks lookup failed:"
                       << existing.lastError().text();
            return 0;
        }
        while (existing.next()) {
            seen.insert(dedupeKey(existing.value(0).toString(), existing.value(1).toString()));
            position = qMax(position, existing.value(2).toInt() + 1);
        }
    }

    if (!db().transaction()) {
        qWarning() << "LocalLibrary: addTracks could not start a transaction:"
                   << db().lastError().text();
        return 0;
    }

    int added = 0;
    bool ok = true;
    {
        QSqlQuery insert(db());
        insert.prepare(kInsertTrackSql);
        for (const Track &track : tracks) {
            if (track.title.trimmed().isEmpty())
                continue;
            const QString key = dedupeKey(track.title, track.artist);
            if (seen.contains(key))
                continue;
            seen.insert(key);
            if (!bindAndInsertTrack(insert, playlistId, position, track)) {
                qWarning() << "LocalLibrary: addTracks failed:" << insert.lastError().text();
                ok = false;
                break;
            }
            ++position;
            ++added;
        }
    }
    if (ok && added > 0)
        ok = touchPlaylist(playlistId);
    if (!ok) {
        db().rollback();
        return 0;
    }
    if (!db().commit()) {
        qWarning() << "LocalLibrary: addTracks commit failed:" << db().lastError().text();
        db().rollback();
        return 0;
    }
    if (added > 0)
        emit libraryChanged();
    return added;
}

int LocalLibrary::setTrackArtwork(int playlistId, const QHash<QString, QString> &urlByExternalId)
{
    if (!m_available || playlistId <= 0 || urlByExternalId.isEmpty())
        return 0;
    if (!db().transaction())
        return 0;

    int updated = 0;
    bool ok = true;
    {
        QSqlQuery update(db());
        update.prepare(QStringLiteral(
            "UPDATE playlist_tracks SET artwork_url = ?"
            " WHERE playlist_id = ? AND external_id = ? AND COALESCE(artwork_url, '') = ''"));
        for (auto it = urlByExternalId.constBegin(); it != urlByExternalId.constEnd(); ++it) {
            update.addBindValue(it.value());
            update.addBindValue(playlistId);
            update.addBindValue(it.key());
            if (!update.exec()) {
                qWarning() << "LocalLibrary: setTrackArtwork failed:"
                           << update.lastError().text();
                ok = false;
                break;
            }
            updated += update.numRowsAffected();
        }
    }
    if (!ok || !db().commit()) {
        db().rollback();
        return 0;
    }
    if (updated > 0)
        emit libraryChanged();
    return updated;
}

bool LocalLibrary::removeTrack(int playlistId, const Track &track)
{
    if (!m_available || playlistId <= 0)
        return false;

    int position = -1;
    {
        QSqlQuery find(db());
        find.prepare(QStringLiteral(
            "SELECT position FROM playlist_tracks WHERE playlist_id = ?"
            " AND title = ? COLLATE NOCASE AND artist = ? COLLATE NOCASE"
            " ORDER BY position ASC LIMIT 1"));
        find.addBindValue(playlistId);
        find.addBindValue(track.title);
        find.addBindValue(track.artist);
        if (!find.exec() || !find.next())
            return false;
        position = find.value(0).toInt();
    }

    if (!db().transaction()) {
        qWarning() << "LocalLibrary: removeTrack could not start a transaction:"
                   << db().lastError().text();
        return false;
    }
    bool ok = true;
    {
        QSqlQuery del(db());
        del.prepare(QStringLiteral(
            "DELETE FROM playlist_tracks WHERE playlist_id = ? AND position = ?"));
        del.addBindValue(playlistId);
        del.addBindValue(position);
        ok = del.exec();
    }
    if (ok) {
        QSqlQuery shift(db());
        shift.prepare(QStringLiteral(
            "UPDATE playlist_tracks SET position = position - 1"
            " WHERE playlist_id = ? AND position > ?"));
        shift.addBindValue(playlistId);
        shift.addBindValue(position);
        ok = shift.exec();
    }
    if (ok)
        ok = touchPlaylist(playlistId);
    if (ok && !db().commit()) {
        qWarning() << "LocalLibrary: removeTrack commit failed:" << db().lastError().text();
        ok = false;
    }
    if (!ok) {
        db().rollback();
        return false;
    }
    emit libraryChanged();
    return true;
}


namespace {

// Stored-track column order used by the downloads/smart_tracks tables:
// external_id, title, artist, album, artwork_url, cover_key, color1,
// color2, duration_sec, source, local_file.
void bindStoredTrack(QSqlQuery &query, const Track &track)
{
    query.addBindValue(track.id);
    query.addBindValue(track.title);
    query.addBindValue(track.artist);
    query.addBindValue(track.album);
    query.addBindValue(track.artworkUrl);
    query.addBindValue(track.coverKey);
    query.addBindValue(track.color1.name());
    query.addBindValue(track.color2.name());
    query.addBindValue(track.durationSec);
    query.addBindValue(int(track.source));
    query.addBindValue(track.localFile);
}

Track trackFromStoredRow(const QSqlQuery &query)
{
    Track track;
    track.id = query.value(0).toString();
    track.title = query.value(1).toString();
    track.artist = query.value(2).toString();
    track.album = query.value(3).toString();
    track.artworkUrl = query.value(4).toString();
    track.coverKey = query.value(5).toString();
    track.color1 = QColor(query.value(6).toString());
    track.color2 = QColor(query.value(7).toString());
    track.durationSec = query.value(8).toInt();
    track.source = static_cast<TrackSource>(query.value(9).toInt());
    track.localFile = query.value(10).toString();
    return track;
}

const char *tasteKindName(TasteFeedbackKind kind)
{
    switch (kind) {
    case TasteFeedbackKind::Hide:
        return "hide";
    case TasteFeedbackKind::Dislike:
        return "dislike";
    case TasteFeedbackKind::BanArtist:
        return "ban-artist";
    }
    return "hide";
}

} // namespace

bool LocalLibrary::recordDownload(const Track &track, const QString &localFile, int playlistId)
{
    if (!m_available || track.title.isEmpty())
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO downloads (track_key, external_id, title, artist,"
        " album, artwork_url, cover_key, color1, color2, duration_sec, source,"
        " local_file, playlist_id, downloaded_at)"
        " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    query.addBindValue(trackKey(track));
    // The record's local_file is the resolved cache file, which may
    // differ from any localFile the caller's Track carried.
    Track stored = track;
    stored.localFile = localFile;
    bindStoredTrack(query, stored);
    query.addBindValue(playlistId);
    query.addBindValue(QDateTime::currentDateTime().toSecsSinceEpoch());
    if (!query.exec()) {
        qWarning() << "LocalLibrary: recordDownload failed:" << query.lastError().text();
        return false;
    }
    emit libraryChanged();
    return true;
}

bool LocalLibrary::removeDownload(const Track &track)
{
    if (!m_available)
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("DELETE FROM downloads WHERE track_key = ?"));
    query.addBindValue(trackKey(track));
    const bool ok = query.exec() && query.numRowsAffected() > 0;
    if (ok)
        emit libraryChanged();
    return ok;
}

int LocalLibrary::removeDownloadsForPlaylist(int playlistId)
{
    if (!m_available || playlistId <= 0)
        return 0;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("DELETE FROM downloads WHERE playlist_id = ?"));
    query.addBindValue(playlistId);
    if (!query.exec())
        return 0;
    const int removed = query.numRowsAffected();
    if (removed > 0)
        emit libraryChanged();
    return removed;
}

void LocalLibrary::removeAllDownloads()
{
    if (!m_available)
        return;
    QSqlQuery query(db());
    if (query.exec(QStringLiteral("DELETE FROM downloads")))
        emit libraryChanged();
}

bool LocalLibrary::isDownloaded(const Track &track) const
{
    if (!m_available)
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("SELECT 1 FROM downloads WHERE track_key = ?"));
    query.addBindValue(trackKey(track));
    return query.exec() && query.next();
}

QVector<DownloadRecord> LocalLibrary::downloads() const
{
    QVector<DownloadRecord> result;
    if (!m_available)
        return result;
    QSqlQuery query(db());
    if (!query.exec(QStringLiteral(
            "SELECT external_id, title, artist, album, artwork_url, cover_key,"
            " color1, color2, duration_sec, source, local_file, playlist_id,"
            " downloaded_at FROM downloads ORDER BY downloaded_at DESC"))) {
        qWarning() << "LocalLibrary: downloads query failed:" << query.lastError().text();
        return result;
    }
    while (query.next()) {
        DownloadRecord record;
        record.track = trackFromStoredRow(query);
        record.playlistId = query.value(11).toInt();
        record.downloadedAt = query.value(12).toLongLong();
        result.append(record);
    }
    return result;
}

QSet<QString> LocalLibrary::downloadedKeys() const
{
    QSet<QString> result;
    if (!m_available)
        return result;
    QSqlQuery query(db());
    if (query.exec(QStringLiteral("SELECT track_key FROM downloads"))) {
        while (query.next())
            result.insert(query.value(0).toString());
    }
    return result;
}

bool LocalLibrary::setTasteFeedback(TasteFeedbackKind kind, const QString &key, bool on)
{
    if (!m_available || key.isEmpty())
        return false;
    QSqlQuery query(db());
    if (on) {
        query.prepare(QStringLiteral(
            "INSERT OR IGNORE INTO taste_feedback (kind, key, created_at)"
            " VALUES (?, ?, ?)"));
        query.addBindValue(QString::fromLatin1(tasteKindName(kind)));
        query.addBindValue(key);
        query.addBindValue(QDateTime::currentDateTime().toSecsSinceEpoch());
    } else {
        query.prepare(QStringLiteral("DELETE FROM taste_feedback WHERE kind = ? AND key = ?"));
        query.addBindValue(QString::fromLatin1(tasteKindName(kind)));
        query.addBindValue(key);
    }
    if (!query.exec()) {
        qWarning() << "LocalLibrary: setTasteFeedback failed:" << query.lastError().text();
        return false;
    }
    emit libraryChanged();
    return true;
}

bool LocalLibrary::hasTasteFeedback(TasteFeedbackKind kind, const QString &key) const
{
    if (!m_available)
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("SELECT 1 FROM taste_feedback WHERE kind = ? AND key = ?"));
    query.addBindValue(QString::fromLatin1(tasteKindName(kind)));
    query.addBindValue(key);
    return query.exec() && query.next();
}

QSet<QString> LocalLibrary::tasteFeedbackKeySet(TasteFeedbackKind kind) const
{
    const QStringList keys = tasteFeedbackKeys(kind);
    return QSet<QString>(keys.begin(), keys.end());
}

QStringList LocalLibrary::tasteFeedbackKeys(TasteFeedbackKind kind) const
{
    QStringList result;
    if (!m_available)
        return result;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "SELECT key FROM taste_feedback WHERE kind = ? ORDER BY created_at"));
    query.addBindValue(QString::fromLatin1(tasteKindName(kind)));
    if (query.exec()) {
        while (query.next())
            result.append(query.value(0).toString());
    }
    return result;
}

bool LocalLibrary::setAudioFeatures(const QString &key, const AudioFeatures &features)
{
    if (!m_available || key.isEmpty() || !features.isValid())
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "INSERT INTO audio_features (track_key, energy, tempo_bpm, centroid_hz,"
        " zero_crossing_rate, analyzed_at) VALUES (?, ?, ?, ?, ?, ?)"
        " ON CONFLICT(track_key) DO UPDATE SET energy = excluded.energy,"
        " tempo_bpm = excluded.tempo_bpm, centroid_hz = excluded.centroid_hz,"
        " zero_crossing_rate = excluded.zero_crossing_rate,"
        " analyzed_at = excluded.analyzed_at"));
    query.addBindValue(key);
    query.addBindValue(features.energy);
    query.addBindValue(features.tempoBpm);
    query.addBindValue(features.centroidHz);
    query.addBindValue(features.zeroCrossingRate);
    query.addBindValue(QDateTime::currentDateTime().toSecsSinceEpoch());
    if (!query.exec()) {
        qWarning() << "LocalLibrary: setAudioFeatures failed:" << query.lastError().text();
        return false;
    }
    return true;
}

AudioFeatures LocalLibrary::audioFeatures(const QString &key) const
{
    AudioFeatures features;
    if (!m_available || key.isEmpty())
        return features;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "SELECT energy, tempo_bpm, centroid_hz, zero_crossing_rate"
        " FROM audio_features WHERE track_key = ?"));
    query.addBindValue(key);
    if (query.exec() && query.next()) {
        features.energy = query.value(0).toDouble();
        features.tempoBpm = query.value(1).toDouble();
        features.centroidHz = query.value(2).toDouble();
        features.zeroCrossingRate = query.value(3).toDouble();
    }
    return features;
}

QHash<QString, AudioFeatures> LocalLibrary::allAudioFeatures() const
{
    QHash<QString, AudioFeatures> result;
    if (!m_available)
        return result;
    QSqlQuery query(db());
    if (query.exec(QStringLiteral(
            "SELECT track_key, energy, tempo_bpm, centroid_hz, zero_crossing_rate"
            " FROM audio_features WHERE centroid_hz > 0"))) {
        while (query.next()) {
            AudioFeatures features;
            features.energy = query.value(1).toDouble();
            features.tempoBpm = query.value(2).toDouble();
            features.centroidHz = query.value(3).toDouble();
            features.zeroCrossingRate = query.value(4).toDouble();
            result.insert(query.value(0).toString(), features);
        }
    }
    return result;
}

QVector<PodcastSubscription> LocalLibrary::podcastSubscriptions() const
{
    QVector<PodcastSubscription> result;
    if (!m_available)
        return result;
    QSqlQuery query(db());
    if (!query.exec(QStringLiteral(
            "SELECT feed_url, title, artwork_url, auto_download, last_checked"
            " FROM podcast_subscriptions ORDER BY created_at, title"))) {
        qWarning() << "LocalLibrary: podcastSubscriptions failed:" << query.lastError().text();
        return result;
    }
    while (query.next()) {
        PodcastSubscription sub;
        sub.feedUrl = query.value(0).toString();
        sub.title = query.value(1).toString();
        sub.artworkUrl = query.value(2).toString();
        sub.autoDownload = query.value(3).toInt() != 0;
        sub.lastChecked = query.value(4).toLongLong();
        result.append(sub);
    }
    return result;
}

bool LocalLibrary::addPodcastSubscription(const QString &feedUrl, const QString &title,
                                          const QString &artworkUrl)
{
    if (!m_available || feedUrl.isEmpty())
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "INSERT INTO podcast_subscriptions"
        " (feed_url, title, artwork_url, auto_download, last_checked, created_at)"
        " VALUES (?, ?, ?, 0, 0, ?)"
        " ON CONFLICT(feed_url) DO UPDATE SET title = excluded.title,"
        " artwork_url = excluded.artwork_url"));
    query.addBindValue(feedUrl);
    query.addBindValue(title);
    query.addBindValue(artworkUrl);
    query.addBindValue(QDateTime::currentDateTime().toSecsSinceEpoch());
    if (!query.exec()) {
        qWarning() << "LocalLibrary: addPodcastSubscription failed:" << query.lastError().text();
        return false;
    }
    emit libraryChanged();
    return true;
}

bool LocalLibrary::removePodcastSubscription(const QString &feedUrl)
{
    if (!m_available)
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("DELETE FROM podcast_subscriptions WHERE feed_url = ?"));
    query.addBindValue(feedUrl);
    bool ok = query.exec();
    if (ok) {
        QSqlQuery del(db());
        del.prepare(QStringLiteral("DELETE FROM podcast_episodes WHERE feed_url = ?"));
        del.addBindValue(feedUrl);
        ok = del.exec();
    }
    if (ok)
        emit libraryChanged();
    return ok;
}

bool LocalLibrary::setPodcastAutoDownload(const QString &feedUrl, bool on)
{
    if (!m_available)
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "UPDATE podcast_subscriptions SET auto_download = ? WHERE feed_url = ?"));
    query.addBindValue(on ? 1 : 0);
    query.addBindValue(feedUrl);
    return query.exec() && query.numRowsAffected() > 0;
}

bool LocalLibrary::touchPodcastChecked(const QString &feedUrl, qint64 checkedSecs)
{
    if (!m_available)
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "UPDATE podcast_subscriptions SET last_checked = ? WHERE feed_url = ?"));
    query.addBindValue(checkedSecs);
    query.addBindValue(feedUrl);
    return query.exec();
}

int LocalLibrary::upsertPodcastEpisodes(const QString &feedUrl,
                                        const QVector<PodcastEpisode> &episodes)
{
    if (!m_available || episodes.isEmpty())
        return 0;
    int stored = 0;
    if (!db().transaction())
        return 0;
    for (const PodcastEpisode &episode : episodes) {
        if (episode.guid.isEmpty() || episode.audioUrl.isEmpty())
            continue;
        QSqlQuery query(db());
        query.prepare(QStringLiteral(
            "INSERT INTO podcast_episodes (feed_url, guid, title, audio_url,"
            " duration_sec, published_at, local_file, resume_ms, finished)"
            " VALUES (?, ?, ?, ?, ?, ?, '', 0, 0)"
            " ON CONFLICT(feed_url, guid) DO UPDATE SET title = excluded.title,"
            " audio_url = excluded.audio_url,"
            " duration_sec = excluded.duration_sec,"
            " published_at = excluded.published_at"));
        query.addBindValue(feedUrl);
        query.addBindValue(episode.guid);
        query.addBindValue(episode.title);
        query.addBindValue(episode.audioUrl);
        query.addBindValue(episode.durationSec);
        query.addBindValue(episode.publishedAt);
        if (query.exec())
            ++stored;
        else
            qWarning() << "LocalLibrary: episode upsert failed:" << query.lastError().text();
    }
    if (!db().commit()) {
        qWarning() << "LocalLibrary: episode upsert commit failed:" << db().lastError().text();
        db().rollback();
        return 0;
    }
    if (stored > 0)
        emit libraryChanged();
    return stored;
}

QVector<PodcastEpisode> LocalLibrary::podcastEpisodes(const QString &feedUrl) const
{
    QVector<PodcastEpisode> result;
    if (!m_available)
        return result;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "SELECT guid, title, audio_url, duration_sec, published_at, local_file,"
        " resume_ms, finished FROM podcast_episodes WHERE feed_url = ?"
        " ORDER BY published_at DESC, guid"));
    query.addBindValue(feedUrl);
    if (!query.exec()) {
        qWarning() << "LocalLibrary: podcastEpisodes failed:" << query.lastError().text();
        return result;
    }
    while (query.next()) {
        PodcastEpisode episode;
        episode.feedUrl = feedUrl;
        episode.guid = query.value(0).toString();
        episode.title = query.value(1).toString();
        episode.audioUrl = query.value(2).toString();
        episode.durationSec = query.value(3).toInt();
        episode.publishedAt = query.value(4).toLongLong();
        episode.localFile = query.value(5).toString();
        episode.resumeMs = query.value(6).toInt();
        episode.finished = query.value(7).toInt() != 0;
        result.append(episode);
    }
    return result;
}

bool LocalLibrary::setEpisodeResume(const QString &feedUrl, const QString &guid, int resumeMs,
                                    bool finished)
{
    if (!m_available)
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "UPDATE podcast_episodes SET resume_ms = ?, finished = ?"
        " WHERE feed_url = ? AND guid = ?"));
    query.addBindValue(resumeMs);
    query.addBindValue(finished ? 1 : 0);
    query.addBindValue(feedUrl);
    query.addBindValue(guid);
    return query.exec() && query.numRowsAffected() > 0;
}

bool LocalLibrary::setEpisodeLocalFile(const QString &feedUrl, const QString &guid,
                                       const QString &localFile)
{
    if (!m_available)
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "UPDATE podcast_episodes SET local_file = ? WHERE feed_url = ? AND guid = ?"));
    query.addBindValue(localFile);
    query.addBindValue(feedUrl);
    query.addBindValue(guid);
    return query.exec() && query.numRowsAffected() > 0;
}

int LocalLibrary::saveSmartPlaylist(const QString &name, const QString &kind,
                                    const QString &params, const QVector<Track> &tracks,
                                    qint64 generatedAt)
{
    if (!m_available || name.isEmpty() || kind.isEmpty())
        return -1;
    if (!db().transaction())
        return -1;
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "INSERT INTO smart_playlists (name, kind, params, generated_at)"
        " VALUES (?, ?, ?, ?)"
        " ON CONFLICT(name, kind) DO UPDATE SET params = excluded.params,"
        " generated_at = excluded.generated_at"));
    query.addBindValue(name);
    query.addBindValue(kind);
    query.addBindValue(params);
    query.addBindValue(generatedAt);
    if (!query.exec()) {
        qWarning() << "LocalLibrary: saveSmartPlaylist failed:" << query.lastError().text();
        db().rollback();
        return -1;
    }
    QSqlQuery idQuery(db());
    idQuery.prepare(QStringLiteral(
        "SELECT id FROM smart_playlists WHERE name = ? AND kind = ?"));
    idQuery.addBindValue(name);
    idQuery.addBindValue(kind);
    if (!idQuery.exec() || !idQuery.next()) {
        db().rollback();
        return -1;
    }
    const int id = idQuery.value(0).toInt();
    QSqlQuery clear(db());
    clear.prepare(QStringLiteral("DELETE FROM smart_tracks WHERE smart_id = ?"));
    clear.addBindValue(id);
    if (!clear.exec()) {
        qWarning() << "LocalLibrary: smart track clear failed:" << clear.lastError().text();
        db().rollback();
        return -1;
    }
    int position = 0;
    for (const Track &track : tracks) {
        QSqlQuery insert(db());
        insert.prepare(QStringLiteral(
            "INSERT INTO smart_tracks (smart_id, position, external_id, title,"
            " artist, album, artwork_url, cover_key, color1, color2,"
            " duration_sec, source, local_file)"
            " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
        insert.addBindValue(id);
        insert.addBindValue(position++);
        bindStoredTrack(insert, track);
        if (!insert.exec()) {
            qWarning() << "LocalLibrary: smart track insert failed:" << insert.lastError().text();
            db().rollback();
            return -1;
        }
    }
    if (!db().commit()) {
        qWarning() << "LocalLibrary: saveSmartPlaylist commit failed:" << db().lastError().text();
        db().rollback();
        return -1;
    }
    emit libraryChanged();
    return id;
}

QVector<SmartPlaylist> LocalLibrary::smartPlaylists() const
{
    QVector<SmartPlaylist> result;
    if (!m_available)
        return result;
    QSqlQuery query(db());
    if (!query.exec(QStringLiteral(
            "SELECT id, name, kind, params, generated_at FROM smart_playlists"
            " ORDER BY name, kind"))) {
        qWarning() << "LocalLibrary: smartPlaylists failed:" << query.lastError().text();
        return result;
    }
    QVector<SmartPlaylist> playlists;
    while (query.next()) {
        SmartPlaylist playlist;
        playlist.id = query.value(0).toInt();
        playlist.name = query.value(1).toString();
        playlist.kind = query.value(2).toString();
        playlist.params = query.value(3).toString();
        playlist.generatedAt = query.value(4).toLongLong();
        playlists.append(playlist);
    }
    for (SmartPlaylist &playlist : playlists) {
        QSqlQuery tracks(db());
        tracks.prepare(QStringLiteral(
            "SELECT external_id, title, artist, album, artwork_url, cover_key,"
            " color1, color2, duration_sec, source, local_file"
            " FROM smart_tracks WHERE smart_id = ? ORDER BY position"));
        tracks.addBindValue(playlist.id);
        if (tracks.exec()) {
            while (tracks.next())
                playlist.tracks.append(trackFromStoredRow(tracks));
        }
    }
    return playlists;
}

bool LocalLibrary::deleteSmartPlaylist(int id)
{
    if (!m_available || id <= 0)
        return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("DELETE FROM smart_tracks WHERE smart_id = ?"));
    query.addBindValue(id);
    bool ok = query.exec();
    if (ok) {
        QSqlQuery del(db());
        del.prepare(QStringLiteral("DELETE FROM smart_playlists WHERE id = ?"));
        del.addBindValue(id);
        ok = del.exec() && del.numRowsAffected() > 0;
    }
    if (ok)
        emit libraryChanged();
    return ok;
}

int LocalLibrary::updateLocalTrackMetadata(const QString &localFile, const QString &title,
                                           const QString &artist, const QString &album)
{
    if (!m_available || localFile.isEmpty())
        return 0;
    if (!db().transaction())
        return 0;
    int updated = 0;
    bool ok = true;
    const QStringList tables = {QStringLiteral("playlist_tracks"), QStringLiteral("liked_tracks"),
                                QStringLiteral("downloads"), QStringLiteral("smart_tracks")};
    for (const QString &table : tables) {
        QSqlQuery query(db());
        query.prepare(QStringLiteral(
            "UPDATE %1 SET title = ?, artist = ?, album = ? WHERE local_file = ?").arg(table));
        query.addBindValue(title);
        query.addBindValue(artist);
        query.addBindValue(album);
        query.addBindValue(localFile);
        if (!query.exec()) {
            qWarning() << "LocalLibrary: metadata update failed on" << table << ":"
                       << query.lastError().text();
            ok = false;
            break;
        }
        updated += query.numRowsAffected();
    }
    if (ok && !db().commit()) {
        qWarning() << "LocalLibrary: metadata update commit failed:" << db().lastError().text();
        ok = false;
    }
    if (!ok) {
        db().rollback();
        return 0;
    }
    if (updated > 0)
        emit libraryChanged();
    return updated;
}

} // namespace moodify
