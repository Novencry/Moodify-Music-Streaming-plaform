#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QVector>

#include "Track.h"



class QProcess;
namespace moodify {

class ArchModuleManager;
class SpotifyTrackResolver;

// One YouTube search hit as far as match selection cares: its id and its
// length in seconds (0 when yt-dlp did not report one).
struct YtSearchCandidate {
    QString videoId;
    QString title;
    double durationSec = 0;
};







class YtDlp : public QObject {
    Q_OBJECT
public:
    explicit YtDlp(QObject *parent = nullptr);


    static QString executable();

    void search(const QString &query, int maxResults = 15);

    // Abandon any in-flight search: bumps the search generation (so a
    // parse already queued on the thread pool is dropped on arrival)
    // and retires the running yt-dlp process. Emits no signals. Called
    // when the query is cleared so a stale search cannot resurrect
    // results for text the user has already deleted.
    void cancelSearch();

    // Parse a yt-dlp `--dump-single-json` search payload into tracks.
    // Pure (no QObject, no GUI state, no display-data enrichment):
    // safe to call from thread-pool workers, which is exactly where
    // search() runs it — the payload for a 60-result search is the
    // largest JSON parse on the search path. Returns false and fills
    // `error` (untranslated, e.g. the QJsonParseError text) on failure.
    static bool parseSearchJson(const QByteArray &json, QVector<Track> &tracks,
                                QString &error);






    void fetchAudio(const Track &track, bool prefetch = false);
    // Playback entry point (Android-method hybrid): try a progressive
    // stream first and fall back to the download cache on any failure.
    // One-shot: only the next downloadVideo call on this instance may
    // stream, so prefetch/download instances keep pure-download behavior.
    void fetchAudioStreamFirst(const Track &track);
    // Playback entry point that skips the stream attempt entirely (used
    // when a streamed source errored mid-play).
    void fetchAudioDownloadOnly(const Track &track);
    // .arch JS providers (Android parity): consulted before the yt-dlp
    // stream attempt on the playback resolver instance only.
    void setArchModuleManager(ArchModuleManager *manager) { m_archModules = manager; }
    void fetchVideo(const Track &track);

    // Settings switches for the stream-first path (default on).
    static bool streamFirstEnabled();
    static bool opportunisticCacheEnabled();
    // Parse `yt-dlp -g` output: the first http(s) line, trimmed, or an
    // empty string. Pure so the stream resolver is unit-testable.
    static QString parseStreamUrl(const QByteArray &output);

    // Kill every yt-dlp child this object spawned (search and the
    // fire-and-forget audio/video downloads). Called before launching
    // the updater installer: a still-running bundled yt-dlp.exe would
    // lock the file NSIS is about to overwrite ("Error opening file
    // for writing"). Signals from the killed processes are dropped.
    void stopAllProcesses();

    // yt-dlp format selector for a Settings → Streaming quality index
    // (0 Automatic, 1 Low, 2 Normal, 3 High, 4 Very High). Pure so the
    // mapping is unit-testable.
    static QString audioFormatForQuality(int qualityIndex);

    // Cached audio is named "<id>.q<tier>.<ext>", tier 1 (Low) to 4
    // (Very High; Automatic picks the same stream). A cached file is
    // reused when its tier is at least the current setting's; untagged
    // files from older builds are always reused. Pure for unit tests.
    static int qualityTier(int qualityIndex);

    // Adaptive bitrate for Automatic quality: maps a measured download
    // bandwidth (bytes/sec, 0 = unmeasured) to a tier 1–4. The estimator
    // feeds on yt-dlp's own progress speeds (EMA in the download
    // handler); step-downs apply immediately, step-ups as the EMA and
    // subsequent downloads prove the headroom. Pure for unit tests.
    static int adaptiveTierForBandwidth(double bytesPerSec);
    static double measuredBandwidthBps();
    static QString audioFileTag(int tier);
    static QString pickCachedAudio(const QStringList &fileNames, const QString &id,
                                   int minTier);

    // Picks the search hit to download for a song of `expectedDurationSec`
    // (0 = unknown). Hits are in the search engine's relevance order; the
    // first whose length is within max(15 s, 10%) of the expected length
    // wins, which rejects extended mixes, live sets and similar versions.
    // A hit with no reported length is used only when no measured hit fits.
    // Returns an index into `candidates`, or -1 when none is acceptable.
    // Pure so the selection is unit-testable.
    static int pickSearchMatch(const QVector<YtSearchCandidate> &candidates,
                               int expectedDurationSec);

    // YouTube answers some logged-out searches with no results at all
    // ("Lil Tjay - Sex Sounds", "Ella Mai - Naked"), though the videos
    // exist. These are the queries to try next, in order: artist and
    // title with one title word left out, then artist, title and year.
    static QStringList fallbackSearchQueries(const Track &track);
    // A fallback query no longer names the whole title, so its hits are
    // kept only when their title holds every word of the song's title
    // (bracketed parts such as "(feat. X)" ignored).
    static QVector<YtSearchCandidate> withTitleWords(const QVector<YtSearchCandidate> &candidates,
                                                     const QString &title);

    static QString cacheDir();

    // Explicit downloads (DownloadManager) live here, a sibling of
    // cacheDir(): the cache cycle and prune never touch it.
    static QString offlineDir();
    // The yt-dlp Moodify uses (YTDLP_PATH, PATH, then known install places).
    static QString findExecutable();
    static bool isCacheFile(const QString &path);
    // Moves a file out of cacheDir() into offlineDir() and returns its
    // new path; any other path (or a failed move) is returned unchanged.
    static QString moveToOfflineDir(const QString &path);
    // Route this instance's audio downloads into offlineDir() and keep
    // them out of the cache cycle's played set.
    void setOfflineStorage(bool enabled) { m_offlineStorage = enabled; }

    // Looks in offlineDir() first, then cacheDir().
    static QString findCachedFile(const QString &id, int minTier);

    // Settings → cache management: total bytes of downloaded audio/video
    // in cacheDir(), and a best-effort clear (files locked by the
    // currently playing track are skipped by the OS and stay).
    static qint64 cacheSizeBytes();
    static int clearCache();

    // Download-cache cycle: the cache fills up to this hard cap, then
    // the whole cache is cleared and refilling starts over. The same
    // clear-and-restart happens once every cached song has been
    // played (see notePlayed).
    static constexpr qint64 kMaxCacheBytes = 800LL * 1024 * 1024;

    // Record that the cached file for `videoId` was actually played
    // (not merely prefetched). When every file currently in the cache
    // has been played, the cache is cleared (best effort — the file
    // playing right now is locked and stays) and the cycle restarts.
    // The clear itself is deferred one event-loop turn so the file
    // that triggered it is never deleted out from under the player
    // that is just about to open it.
    void notePlayed(const QString &videoId);

    // Pure helpers behind the cycle (unit-testable): the cache file
    // name for a video is "<id>.<ext>" (audio) or
    // "<id>.video.avc.mp4" (video), and YouTube ids contain no dot,
    // so the id is everything before the first dot. An empty file
    // list is never "all played".
    static QString cacheIdForFileName(const QString &fileName);
    static bool allCacheFilesPlayed(const QStringList &fileNames,
                                    const QStringList &playedIds);

signals:
    void searchFinished(const QVector<Track> &tracks);
    void searchFailed(const QString &error);
    void audioProgress(const QString &status);
    void audioReady(const Track &track, const QString &filePath);
    // A progressive stream URL is ready to play (expires hours later;
    // never persisted as a local file). The track's id is the resolved
    // YouTube video id, ready for a follow-up download/cache fill.
    void streamReady(const Track &track, const QString &streamUrl);
    void audioFailed(const Track &track, const QString &error);
    void videoReady(const Track &track, const QString &filePath);
    void videoFailed(const Track &track, const QString &error);

private:
    void resolveSpotifyAudio(const Track &track, bool prefetch);
    // `fallbacks`: the queries still to try when this one finds nothing;
    // `isFallback`: this query is one of them (see fallbackSearchQueries).
    void searchYouTube(const Track &track, const QString &query, int expectedDurationSec,
                       bool prefetch, const QString &rememberAs, QStringList fallbacks = {},
                       bool isFallback = false);
    void startDownload(const Track &track, const QString &videoId, const QString &videoTitle,
                       const QString &spotifyId, bool forPlayback);
    // `forPlayback` marks requests that serve actual playback (as
    // opposed to prefetch): a completed/served download then counts
    // toward the cache-cycle's "played" set via notePlayed().
    void downloadVideo(const Track &track, const QString &videoId, bool video = false,
                       bool forPlayback = false, const QString &spotifyId = QString());
    // Resolve a direct stream URL with `yt-dlp -g`; on any failure fall
    // back into downloadVideo (the pre-hybrid behavior), so streaming
    // can never make playback worse than downloading.
    void resolveStreamFirst(const Track &track, const QString &videoId, int effectiveQuality,
                            int tier, const QString &spotifyId);
    // Try .arch providers (searchTracks -> getTrackStreamUrl) and emit
    // streamReady on a hit. Returns false when no provider answers.
    bool tryArchStream(const Track &track);
    static void removeLowerTierAudio(const QString &id, int tier, const QString &dirPath);
    static QString findVideoFile(const QString &id);
    static void pruneCache();
    static void pruneCacheImpl();

    QProcess *m_searchProcess = nullptr;
    QProcess *m_streamProcess = nullptr;
    quint64 m_streamGeneration = 0;
    QString m_lastPlayedId;
    bool m_offlineStorage = false;
    // One-shot playback-mode flags for the next downloadVideo call on
    // this instance (see fetchAudioStreamFirst/fetchAudioDownloadOnly).
    bool m_streamNext = false;
    bool m_nextDownloadOnly = false;
    ArchModuleManager *m_archModules = nullptr;
    // Incremented by every search()/cancelSearch(). A search's process
    // finish captures its generation; the off-thread parse and the
    // queued emit both re-check it, so results from a superseded
    // search can never be emitted after a newer one has started.
    quint64 m_searchGeneration = 0;
    SpotifyTrackResolver *m_spotify = nullptr;
    quint64 m_spotifyGeneration = 0;
};

} // namespace moodify

