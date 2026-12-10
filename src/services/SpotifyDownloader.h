#pragma once

#include "Track.h"

#include <QObject>
#include <QQueue>
#include <QString>
#include <QVector>

class QProcess;

namespace moodify {

class SpotifyTrackResolver;

// Direct downloader for Spotify (and YouTube) tracks: scrapes title+artist
// from the Spotify page (same path Heartthrob's media-dl worker uses),
// finds a YouTube match, then runs yt-dlp to save an mp3 under a readable
// name (Artist - Title.mp3) in the user's download folder. Serialised:
// one yt-dlp at a time, batches queue up. Unrelated to YtDlp::fetchAudio,
// which downloads opaque-named cache files for playback.
class SpotifyDownloader : public QObject {
    Q_OBJECT
public:
    explicit SpotifyDownloader(QObject *parent = nullptr);

    // Default target: <Music>/Moodify. Setting it to an empty string
    // restores the default. Persisted to QSettings so later launches
    // and the Settings page share it.
    static QString defaultTargetDir();
    static QString targetDir();
    static void setTargetDir(const QString &dir);

    // Adds tracks to the queue and starts the worker if idle. A track
    // whose output file already exists (same final path on disk) is
    // skipped and reported through trackSkipped(). Spotify- and
    // YouTube-sourced tracks are accepted; anything else is rejected
    // with trackFailed before it runs.
    void enqueue(const Track &track);
    void enqueue(const QVector<Track> &tracks);

    // Abort the running yt-dlp and drop every queued track. Finishes
    // with batchFinished(ok, failed) for whatever landed before the stop.
    void cancelAll();

    bool isBusy() const { return m_running || !m_queue.isEmpty(); }
    int pending() const { return m_queue.size() + (m_running ? 1 : 0); }
    int totalInBatch() const { return m_totalInBatch; }

    // Pure helpers (unit-testable): path for <dir>/<Artist> - <Title>.mp3
    // and the filename-safe sanitisation (strip Windows-reserved chars,
    // collapse runs of whitespace, trim to 120 chars).
    static QString sanitizeFilename(const QString &text);
    static QString outputPath(const QString &dir, const Track &track);

signals:
    void batchStarted(int total);
    void progress(int done, int total, const QString &status);
    void trackDownloaded(const Track &track, const QString &localPath);
    void trackSkipped(const Track &track, const QString &localPath);
    void trackFailed(const Track &track, const QString &error);
    void batchFinished(int ok, int failed);

private:
    struct Job {
        Track track;
        QString outputPath;
    };

    void startNext();
    void resolveSpotifyMeta(const Job &job);
    void searchYoutube(const Job &job, const QString &query, int expectedDurationSec);
    void runYtDlp(const Job &job, const QString &videoId);
    void finishJob(bool ok, const QString &message, const QString &localPath);
    void emitProgress(const QString &status);
    void failCurrent(const QString &error);

    QQueue<Job> m_queue;
    Job m_currentJob;
    bool m_running = false;
    int m_doneInBatch = 0;
    int m_okInBatch = 0;
    int m_failedInBatch = 0;
    int m_totalInBatch = 0;
    QProcess *m_process = nullptr;
    SpotifyTrackResolver *m_resolver = nullptr;
};

} // namespace moodify
