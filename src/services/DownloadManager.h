#pragma once

#include "LocalLibrary.h"
#include "Track.h"

#include <QObject>
#include <QQueue>

namespace moodify {

class YtDlp;

// User-controlled offline downloads on top of YtDlp's audio cache:
// fetches tracks sequentially through its own YtDlp instance and
// records each completed file in LocalLibrary (surviving the cache's
// 800 MB rotation cycle — playback re-resolves pruned files by id).
// Owned by Backend (lazy getter, like DiscordRichPresence); the
// LocalLibrary is injectable for tests.
class DownloadManager : public QObject
{
    Q_OBJECT
public:
    explicit DownloadManager(LocalLibrary *library = nullptr, QObject *parent = nullptr);

    void downloadTracks(const QVector<Track> &tracks, int playlistId = 0);
    void downloadTrack(const Track &track, int playlistId = 0);
    bool removeDownload(const Track &track);
    int removeDownloads(const QVector<Track> &tracks);
    bool removeAllDownloads();
    int pendingCount() const { return m_queue.size() + (m_active ? 1 : 0); }

signals:
    void progressChanged(int completed, int total);
    void downloadsChanged();
    void downloadFailed(const QString &trackTitle, const QString &error);

private:
    struct Job {
        Track track;
        int playlistId = 0;
    };

    void startNext();
    void finishOne();
    void migrateCachedDownloads();

    LocalLibrary *m_library = nullptr;
    YtDlp *m_fetcher = nullptr;
    QQueue<Job> m_queue;
    Job m_activeJob;
    bool m_active = false;
    int m_completed = 0;
    int m_total = 0;
};

} // namespace moodify
