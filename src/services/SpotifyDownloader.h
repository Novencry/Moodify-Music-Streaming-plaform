#pragma once

#include "SpotifyTrackResolver.h"
#include "Track.h"

#include <QObject>
#include <QQueue>
#include <QString>
#include <QVector>

#include <functional>

class QProcess;

namespace moodify {

// Direct downloader for Spotify (and YouTube) tracks: scrapes title+artist
// from the Spotify page (same path Heartthrob's media-dl worker uses),
// finds the audio (official YouTube Music track first, then the match
// playback remembered, then a general YouTube search, which may return
// a music video), then runs yt-dlp to save an mp3 under a readable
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
    // The saved file for `mp3Path`: the mp3 itself, or the same name with
    // another audio extension (no ffmpeg). Empty when not downloaded.
    static QString existingDownload(const QString &mp3Path);
    // yt-dlp -o template for a path without extension (literal % escaped).
    static QString outputTemplateFor(const QString &stem);

    // One YouTube Music "songs" hit with the details that prove it is the
    // Spotify recording (official track uploads carry the same master).
    struct OfficialCandidate {
        QString videoId;
        QString title;
        QString artist;
        int durationSec = 0;
    };
    static QString officialSearchUrl(const SpotifyTrackMeta &meta);
    // Same song title, no cover/remix/live/... variant the Spotify title lacks.
    static bool titleMatches(const QString &candidateTitle, const QString &spotifyTitle);
    // Title, artist and length (within max(4 s, 3%); unknown length on
    // either side skips that check) all agree with the Spotify track.
    static bool isOfficialMatch(const OfficialCandidate &candidate, const SpotifyTrackMeta &meta,
                                int expectedSec);
    // Parse `--print "%(id)s\t%(duration)s\t%(artist)s\t%(channel)s\t%(title)s"` lines.
    static QVector<OfficialCandidate> parseOfficialInfo(const QByteArray &output);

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
        quint64 serial = 0;
    };

    void startNext();
    void scheduleNext();
    void resolveSpotifyMeta(const Job &job);
    void findOfficialTrack(const Job &job, const SpotifyTrackMeta &meta, int expectedSec);
    void verifyOfficialTrack(const Job &job, const SpotifyTrackMeta &meta, int expectedSec,
                             const QStringList &videoIds);
    void fallbackMatch(const Job &job, const SpotifyTrackMeta &meta, int expectedSec);
    bool isCurrent(const Job &job) const;
    // Runs yt-dlp as the current process (cancelAll kills it); `done`
    // gets ok=false when it failed to start, crashed or exited non-zero.
    void runYtDlpQuery(const QStringList &args, int timeoutMs,
                       std::function<void(bool ok, const QByteArray &out, const QByteArray &err)> done);
    // See YtDlp::fallbackSearchQueries for `fallbacks` and `isFallback`.
    void searchYoutube(const Job &job, const QString &query, int expectedDurationSec,
                       QStringList fallbacks = {}, bool isFallback = false);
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
    // Bumped per started job and on cancelAll: callbacks of a cancelled or
    // finished job never match, even when the same song is queued again.
    quint64 m_jobSerial = 0;
    QProcess *m_process = nullptr;
    SpotifyTrackResolver *m_resolver = nullptr;
};

} // namespace moodify
