#include "LocalLibrary.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>

namespace moodify {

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
}

LocalLibrary::~LocalLibrary()
{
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
            " folder_id INTEGER NOT NULL DEFAULT 0)"),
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
            " PRIMARY KEY (playlist_id, position))"),
        QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_playlists_folder ON playlists(folder_id)"),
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
    };
    for (const QString &statement : statements) {
        QSqlQuery query(db());
        if (!query.exec(statement)) {
            qWarning() << "LocalLibrary: schema setup failed:"
                       << query.lastError().text();
            return false;
        }
    }

    // Migration for databases created before folders existed.
    {
        bool hasFolderId = false;
        QSqlQuery columns(db());
        if (columns.exec(QStringLiteral("PRAGMA table_info(playlists)"))) {
            while (columns.next()) {
                if (columns.value(1).toString() == QStringLiteral("folder_id"))
                    hasFolderId = true;
            }
        }
        if (!hasFolderId) {
            QSqlQuery migrate(db());
            migrate.exec(QStringLiteral(
                "ALTER TABLE playlists ADD COLUMN folder_id INTEGER NOT NULL DEFAULT 0"));
        }
    }
    return true;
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
            "SELECT p.id, p.name, p.updated_at, p.folder_id,"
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
        playlist.trackCount = query.value(4).toInt();
        playlist.firstArtworkUrl = query.value(5).toString();
        playlist.firstCoverKey = query.value(6).toString();
        result.append(playlist);
    }
    return result;
}

QVector<Track> LocalLibrary::tracks(int playlistId) const
{
    QVector<Track> result;
    if (!m_available)
        return result;

    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "SELECT external_id, title, artist, album, artwork_url, cover_key,"
        " color1, color2, duration_sec, source, local_file"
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
    db().commit();
    emit likedChanged(stored, true);
    emit libraryChanged();
    return true;
}

int LocalLibrary::createPlaylist(const QString &name)
{
    if (!m_available)
        return -1;
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return -1;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "INSERT INTO playlists (name, created_at, updated_at) VALUES (?, ?, ?)"));
    query.addBindValue(trimmed);
    query.addBindValue(now);
    query.addBindValue(now);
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
    db().transaction();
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
    if (ok)
        db().commit();
    else
        db().rollback();
    if (ok)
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
    db().transaction();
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
    if (ok)
        db().commit();
    else
        db().rollback();
    if (ok)
        emit libraryChanged();
    return ok;
}

bool LocalLibrary::addTrack(int playlistId, const Track &track)
{
    if (!m_available || playlistId <= 0 || track.title.trimmed().isEmpty())
        return false;

    {
        QSqlQuery existing(db());
        existing.prepare(QStringLiteral(
            "SELECT COUNT(*) FROM playlist_tracks WHERE playlist_id = ?"
            " AND title = ? COLLATE NOCASE AND artist = ? COLLATE NOCASE"));
        existing.addBindValue(playlistId);
        existing.addBindValue(track.title);
        existing.addBindValue(track.artist);
        if (existing.exec() && existing.next() && existing.value(0).toInt() > 0)
            return false; // already in the playlist
    }

    int position = 0;
    {
        QSqlQuery count(db());
        count.prepare(QStringLiteral(
            "SELECT COALESCE(MAX(position), -1) + 1 FROM playlist_tracks"
            " WHERE playlist_id = ?"));
        count.addBindValue(playlistId);
        if (count.exec() && count.next())
            position = count.value(0).toInt();
    }

    QSqlQuery query(db());
    query.prepare(QStringLiteral(
        "INSERT INTO playlist_tracks (playlist_id, position, external_id, title,"
        " artist, album, artwork_url, cover_key, color1, color2, duration_sec,"
        " source, local_file) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    Track stored = track;
    ensureDisplayData(stored);
    query.addBindValue(playlistId);
    query.addBindValue(position);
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
    if (!query.exec()) {
        qWarning() << "LocalLibrary: addTrack failed:" << query.lastError().text();
        return false;
    }
    touchPlaylist(playlistId);
    emit libraryChanged();
    return true;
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

    db().transaction();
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
    if (ok) {
        db().commit();
        touchPlaylist(playlistId);
        emit libraryChanged();
    } else {
        db().rollback();
    }
    return ok;
}

} // namespace moodify
