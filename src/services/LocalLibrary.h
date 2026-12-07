#pragma once

#include "Track.h"

#include <QObject>
#include <QString>
#include <QVector>

class QSqlDatabase;

namespace moodify {

struct LocalPlaylist
{
    int id = -1;
    QString name;
    int trackCount = 0;
    qint64 updatedAt = 0;
    int folderId = 0; // 0 = unfiled
    QString firstArtworkUrl;
    QString firstCoverKey;
};

struct LocalFolder
{
    int id = -1;
    QString name;
    int playlistCount = 0;
};

// Local, database-backed user library (SQLite via Qt SQL, stored as
// moodify.db in the app-data directory). Owns user-created playlists and
// their tracks so they persist across restarts without any account.
// All operations are synchronous on the GUI thread (small local DB) and
// failures degrade to qWarning() with available() == false.
class LocalLibrary : public QObject
{
    Q_OBJECT
public:
    static LocalLibrary *instance();

    bool available() const { return m_available; }
    QString databasePath() const;

    QVector<LocalPlaylist> playlists() const;
    QVector<Track> tracks(int playlistId) const;

    // Returns the new playlist id, or -1 on failure/empty name.
    int createPlaylist(const QString &name);
    bool renamePlaylist(int playlistId, const QString &name);
    bool deletePlaylist(int playlistId);
    bool setPlaylistFolder(int playlistId, int folderId); // 0 = unfiled

    QVector<LocalFolder> folders() const;
    int createFolder(const QString &name);
    bool renameFolder(int folderId, const QString &name);
    bool deleteFolder(int folderId); // contained playlists become unfiled

    // Appends unless an entry with the same title+artist already exists.
    // Returns false when skipped/failed.
    bool addTrack(int playlistId, const Track &track);
    // Removes the first entry matching the track's title+artist.
    bool removeTrack(int playlistId, const Track &track);

    // Moodify-local liked music: a persistent liked collection that is
    // entirely separate from Spotify saved tracks / YouTube liked videos.
    // Ordered most recently liked first.
    QVector<Track> likedTracks() const;
    bool isLiked(const Track &track) const;
    bool setLiked(const Track &track, bool liked);

signals:
    void libraryChanged();
    // Incremental liked-set change (setLiked is the only writer to
    // liked_tracks), so listeners can update caches without reloading
    // the whole table.
    void likedChanged(const Track &track, bool liked);

private:
    explicit LocalLibrary(QObject *parent = nullptr);
    bool openDatabase();
    bool touchPlaylist(int playlistId);
    QSqlDatabase db() const;

    QString m_connectionName = QStringLiteral("moodify-local");
    bool m_available = false;
};

} // namespace moodify
