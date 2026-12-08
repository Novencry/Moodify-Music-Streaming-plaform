#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QVector>

#include "Track.h"



class QProcess;
namespace moodify {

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






    void fetchAudio(const Track &track, bool prefetch = false);
    void fetchVideo(const Track &track);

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

    // Picks the search hit to download for a song of `expectedDurationSec`
    // (0 = unknown). Hits are in the search engine's relevance order; the
    // first whose length is within max(15 s, 10%) of the expected length
    // wins, which rejects extended mixes, live sets and similar versions.
    // A hit with no reported length is used only when no measured hit fits.
    // Returns an index into `candidates`, or -1 when none is acceptable.
    // Pure so the selection is unit-testable.
    static int pickSearchMatch(const QVector<YtSearchCandidate> &candidates,
                               int expectedDurationSec);

    static QString cacheDir();

    // Settings → cache management: total bytes of downloaded audio/video
    // in cacheDir(), and a best-effort clear (files locked by the
    // currently playing track are skipped by the OS and stay).
    static qint64 cacheSizeBytes();
    static int clearCache();

signals:
    void searchFinished(const QVector<Track> &tracks);
    void searchFailed(const QString &error);
    void audioProgress(const QString &status);
    void audioReady(const Track &track, const QString &filePath);
    void audioFailed(const Track &track, const QString &error);
    void videoReady(const Track &track, const QString &filePath);
    void videoFailed(const Track &track, const QString &error);

private:
    static QString findExecutable();
    void parseSearchOutput(const QByteArray &json);
    void resolveSpotifyAudio(const Track &track, bool prefetch);
    void searchYouTube(const Track &track, const QString &query, int expectedDurationSec,
                       bool prefetch, const QString &rememberAs);
    void startDownload(const Track &track, const QString &videoId, const QString &videoTitle,
                       const QString &spotifyId);
    void downloadVideo(const Track &track, const QString &videoId, bool video = false,
                       const QString &spotifyId = QString());
    static QString findCachedFile(const QString &id);
    static QString findVideoFile(const QString &id);
    static void pruneCache();
    static void pruneCacheImpl();

    QProcess *m_searchProcess = nullptr;
    SpotifyTrackResolver *m_spotify = nullptr;
    quint64 m_spotifyGeneration = 0;
};

} // namespace moodify

