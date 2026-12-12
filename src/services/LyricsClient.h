#pragma once

#include <functional>

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrlQuery>

#include "Track.h"



class QNetworkAccessManager;
class QNetworkReply;
class QProcess;
class QTimer;
namespace moodify {
class ArchModuleManager;










class LyricsClient : public QObject {
    Q_OBJECT
public:
    enum class Format { Plain, Lrc, Ttml };

    explicit LyricsClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    void setArchModuleManager(ArchModuleManager *modules) { m_modules = modules; }

    void fetch(const Track &track);
    void fetch(const QString &artist, const QString &title, const QString &album = {},
               int durationSec = 0, const QString &videoId = {});
    void cancel();

    // Precise candidate matching for search-based providers (pure and
    // unit-tested): normalized title/artist comparison (diacritic- and
    // punctuation-insensitive, "feat."/noise tails stripped) plus
    // duration proximity. matchScore() is higher-is-better;
    // isPlausibleMatch() is the acceptance gate — a synced wrong song
    // must never beat or pass as the right one.
    static int matchScore(const QString &queryArtist, const QString &queryTitle,
                          const QString &candArtist, const QString &candTitle,
                          int queryDurationSec, int candDurationSec, bool synced);
    static bool isPlausibleMatch(const QString &queryArtist, const QString &queryTitle,
                                 const QString &candArtist, const QString &candTitle,
                                 int queryDurationSec, int candDurationSec, bool synced);

    static QStringList allProviders();
    // YouLyPlus v2 JSON -> timed (optionally word-timed) LRC or plain
    // text; empty on malformed/empty input. Pure, unit-tested.
    static QString parseYouLyPlusLyrics(const QByteArray &json);
    // YouTube auto-caption WebVTT -> LRC: rolling-cue dedupe, tag
    // stripping, centisecond timestamps. Pure, unit-tested.
    static QString parseVttToLrc(const QByteArray &vtt);
    static bool isProviderEnabled(const QString &providerId);
    static void setProviderEnabled(const QString &providerId, bool enabled);

signals:
    void lyricsReady(const QString &artist, const QString &title, const QString &lyrics,
                     LyricsClient::Format format, const QString &provider);
    void lyricsFailed(const QString &artist, const QString &title, const QString &error);

private:
    struct Query {
        QString rawArtist;
        QString rawTitle;
        QString artist;
        QString title;
        QString album;
        QString videoId;
        int durationSec = 0;
        quint64 gen = 0;
    };

    struct FallbackPlain {
        QString artist;
        QString title;
        QString text;
        Format format = Format::Plain;
        QString provider;
        quint64 gen = 0;
    };

    void acceptLyrics(const Query &q, const QString &artist, const QString &title,
                      const QString &text, Format format, const QString &provider, int nextStep);
    void runStep(const Query &q, int stepIndex);
    // Parallel race: all enabled providers start together; each one
    // settles exactly once (first synced wins immediately, plain hits
    // are kept as fallback until every provider has settled).
    void startParallel(const Query &q);
    void settleProvider(const Query &q, int providerIndex);
    void tryLrclib(const Query &q, int nextStep);
    void trySimpMusic(const Query &q, int nextStep);
    void tryBetterLyrics(const Query &q, int nextStep);
    void tryUnison(const Query &q, int nextStep);
    void tryPaxsenix(const Query &q, int nextStep);
    void tryBinimum(const Query &q, int nextStep);
    void tryLrcRed(const Query &q, int nextStep);
    void tryKuGou(const Query &q, int nextStep);
    void tryMegalobiz(const Query &q, int nextStep);
    void tryMusixmatch(const Query &q, int nextStep);
    void mxmEnsureSecret(const Query &q, int nextStep, std::function<void()> onReady);
    void mxmEnsureToken(const Query &q, int nextStep, std::function<void()> onReady);
    void mxmApiGet(const Query &q, int nextStep, const QString &method, QUrlQuery params,
                   std::function<void(const QJsonObject &)> onOk);
    void mxmRunSearch(const Query &q, int nextStep);
    void mxmRunSubtitle(const Query &q, int nextStep, int commontrackId);
    // True once the fetch was superseded or the parallel race was won:
    // replies aborted at that point are not provider failures.
    bool isQueryDone(const Query &q) const;
    // Android parity providers: YouLyPlus (TTML mirroring + word-timed
    // LRC, ported from the Android `youlyplus` module) and YouTube
    // auto-subtitles via yt-dlp (Android's InnerTube transcript path).
    void tryYouLyPlus(const Query &q, int nextStep);
    void tryYouTubeSubtitles(const Query &q, int nextStep);
    // lyrics.ovh: plain-text last resort (no key, unsynced only) for
    // tracks every synced provider missed. Raced like the others but
    // plain hits only ever become the fallback, never a race winner.
    void tryLyricsOvh(const Query &q, int nextStep);

    static Format detectFormat(const QString &text);
    void loadDiskCache();
    void saveDiskCache();
    QNetworkReply *trackReply(QNetworkReply *reply);
    void abortAllReplies();
    static QString cacheKeyFor(const QString &artist, const QString &title)
    {
        return (artist.trimmed() + QLatin1Char('|') + title.trimmed()).toLower();
    }

    struct CacheEntry {
        QString text;
        Format format = Format::Plain;
        QString provider;
    };

    // Cache insert + debounced persist to lyrics-cache.json (the
    // in-memory map alone lost every provider's work on restart).
    void cacheLyrics(const QString &key, const CacheEntry &entry);

    QNetworkAccessManager *m_net = nullptr;
    // In-flight yt-dlp subtitle fetch for the YouTube provider.
    QProcess *m_ytSubProcess = nullptr;
    // Every in-flight provider reply (parallel race tracks them all;
    // the old single-reply member aborted siblings by construction).
    QSet<QNetworkReply *> m_replies;
    ArchModuleManager *m_modules = nullptr;
    quint64 m_generation = 0;
    // Parallel-race state for the current fetch generation.
    bool m_parallel = false;
    bool m_parallelEmitted = false;
    quint64 m_parallelGen = 0;
    int m_pendingProviders = 0;
    QSet<int> m_settledProviders;
    FallbackPlain m_fallbackPlain;
    QHash<QString, CacheEntry> m_cache;
    QTimer *m_cacheSaveTimer = nullptr;
};

Q_DECLARE_METATYPE(LyricsClient::Format)

} // namespace moodify

