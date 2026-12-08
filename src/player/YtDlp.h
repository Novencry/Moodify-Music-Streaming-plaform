#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QVector>

#include "Track.h"



class QProcess;
namespace moodify {

class SpotifyTrackResolver;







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

