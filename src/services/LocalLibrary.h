#pragma once

#include "AudioFeatures.h"
#include "Track.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QUuid>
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
    QString coverUrl;
    QString firstArtworkUrl;
    QString firstCoverKey;
};

struct LocalFolder
{
    int id = -1;
    QString name;
    int playlistCount = 0;
};

// One explicitly downloaded track (audio in the on-device cache). The
// record outlives the cache cycle: localFile may point at a pruned cache
// file, in which case playback re-resolves by external id as usual.
struct DownloadRecord
{
    Track track;
    int playlistId = 0; // local playlist it was downloaded for, 0 = manual
    qint64 downloadedAt = 0;
};

// Taste feedback beyond likes: Hide removes a track from track lists,
// Dislike is a negative taste signal (excluded from radio/mixes/autoplay),
// BanArtist excludes an artist from personalized queues entirely. Track
// keys are trackKey(track); artist keys are normalized (lowercase,
// trimmed) artist names.
enum class TasteFeedbackKind { Hide, Dislike, BanArtist };

struct PodcastSubscription
{
    QString feedUrl;
    QString title;
    QString artworkUrl;
    bool autoDownload = false;
    qint64 lastChecked = 0;
};

struct PodcastEpisode
{
    QString feedUrl;
    QString guid;
    QString title;
    QString audioUrl;
    int durationSec = 0;
    qint64 publishedAt = 0; // epoch seconds, 0 = unknown
    QString localFile; // downloaded enclosure, empty until downloaded
    int resumeMs = 0; // playback position to resume at
    bool finished = false;
};

// A generated playlist (personal mix / smart playlist) with its track
// snapshot. `kind` selects the generator (see PersonalMixes), `params`
// carries its rule parameters as JSON.
struct SmartPlaylist
{
    int id = -1;
    QString name;
    QString kind;
    QString params;
    qint64 generatedAt = 0;
    QVector<Track> tracks;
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

    // Non-singleton construction against an explicit database file.
    // Production code uses instance() (database in the app-data
    // directory); tests construct their own instance on a temporary
    // file instead of touching the user's real library. Each instance
    // owns a uniquely named QSQLITE connection, closed and deregistered
    // on destruction, so instances never collide with the singleton.
    explicit LocalLibrary(QObject *parent = nullptr);
    explicit LocalLibrary(const QString &databasePath, QObject *parent = nullptr);
    ~LocalLibrary() override;

    bool available() const { return m_available; }
    QString databasePath() const;
    // Non-empty when opening found the database damaged and repaired it:
    // what was restored and where the damaged files were kept.
    QString recoveryNotice() const { return m_recoveryNotice; }

    QVector<LocalPlaylist> playlists() const;
    QVector<Track> tracks(int playlistId) const;
    QString playlistCoverUrl(int playlistId) const;

    // Returns the new playlist id, or -1 on failure/empty name.
    int createPlaylist(const QString &name, const QString &coverUrl = QString());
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
    // Appends all tracks that are not already present in one transaction and
    // emits libraryChanged() once. Returns the number of tracks added.
    int addTracks(int playlistId, const QVector<Track> &tracks);
    // Fills in artwork for tracks that have none, keyed by track external id,
    // in one transaction. Returns the number of rows updated.
    int setTrackArtwork(int playlistId, const QHash<QString, QString> &urlByExternalId);
    // Removes the first entry matching the track's title+artist.
    bool removeTrack(int playlistId, const Track &track);

    // Moodify-local liked music: a persistent liked collection that is
    // entirely separate from Spotify saved tracks / YouTube liked videos.
    // Ordered most recently liked first.
    QVector<Track> likedTracks() const;
    bool isLiked(const Track &track) const;
    bool setLiked(const Track &track, bool liked);

    // Explicit downloads (offline listening). Records persist which
    // tracks the user chose to download; the audio lives in YtDlp's
    // cache directory (localFile from recordDownload).
    bool recordDownload(const Track &track, const QString &localFile, int playlistId = 0);
    bool removeDownload(const Track &track);
    int removeDownloadsForPlaylist(int playlistId);
    void removeAllDownloads();
    bool isDownloaded(const Track &track) const;
    QVector<DownloadRecord> downloads() const; // newest first
    QSet<QString> downloadedKeys() const;

    // Taste feedback (see TasteFeedbackKind). Keys are trackKey(track)
    // for Hide/Dislike and normalized artist names for BanArtist.
    bool setTasteFeedback(TasteFeedbackKind kind, const QString &key, bool on);
    bool hasTasteFeedback(TasteFeedbackKind kind, const QString &key) const;
    QStringList tasteFeedbackKeys(TasteFeedbackKind kind) const;
    // Same keys as a set. (Constructing a QSet directly from
    // tasteFeedbackKeys(...).begin()/.end() on separate temporaries is
    // UB — iterators from different containers never compare equal.)
    QSet<QString> tasteFeedbackKeySet(TasteFeedbackKind kind) const;

    // Locally computed audio features per track key (cold-start signal
    // for recommendations; see AudioFeatures). Invalid (all-zero) when
    // the track has not been analyzed yet.
    bool setAudioFeatures(const QString &key, const AudioFeatures &features);
    AudioFeatures audioFeatures(const QString &key) const;
    QHash<QString, AudioFeatures> allAudioFeatures() const;

    // Podcast subscriptions + episodes (RSS). Episodes keep their
    // downloaded file and resume position across refreshes.
    QVector<PodcastSubscription> podcastSubscriptions() const;
    bool addPodcastSubscription(const QString &feedUrl, const QString &title,
                                const QString &artworkUrl);
    bool removePodcastSubscription(const QString &feedUrl);
    bool setPodcastAutoDownload(const QString &feedUrl, bool on);
    bool touchPodcastChecked(const QString &feedUrl, qint64 checkedSecs);
    int upsertPodcastEpisodes(const QString &feedUrl, const QVector<PodcastEpisode> &episodes);
    QVector<PodcastEpisode> podcastEpisodes(const QString &feedUrl) const; // newest first
    bool setEpisodeResume(const QString &feedUrl, const QString &guid, int resumeMs, bool finished);
    bool setEpisodeLocalFile(const QString &feedUrl, const QString &guid, const QString &localFile);

    // Generated playlists (personal mixes / smart playlists) with their
    // track snapshots. Saving replaces the snapshot for (name, kind).
    int saveSmartPlaylist(const QString &name, const QString &kind, const QString &params,
                          const QVector<Track> &tracks, qint64 generatedAt);
    QVector<SmartPlaylist> smartPlaylists() const;
    bool deleteSmartPlaylist(int id);

    // Rewrites title/artist/album for every stored copy of a local file
    // (playlists, likes, downloads, smart snapshots) after its tags were
    // edited on disk. Returns the number of rows updated.
    int updateLocalTrackMetadata(const QString &localFile, const QString &title,
                                 const QString &artist, const QString &album);

signals:
    void libraryChanged();
    // Incremental liked-set change (setLiked is the only writer to
    // liked_tracks), so listeners can update caches without reloading
    // the whole table.
    void likedChanged(const Track &track, bool liked);

private:
    bool openDatabase();
    void closeDatabase();
    void recoverIfDamaged(const QString &path);
    int salvageFrom(const QString &damagedPath);
    bool touchPlaylist(int playlistId);
    QSqlDatabase db() const;

    QString m_databasePath; // empty = default app-data location
    QString m_connectionName =
        QStringLiteral("moodify-local-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    bool m_available = false;
    QString m_recoveryNotice;
    QString m_salvageSource;
};

} // namespace moodify
