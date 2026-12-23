#pragma once

#include "PlaybackQueue.h"
#include "RadioBuilder.h"
#include "Track.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <QVector>



namespace moodify {
class ListeningStats;
class YtDlp;
class Player;






class PlayerController : public QObject
{
    Q_OBJECT
public:
    // RepeatMode (moodify::RepeatMode) is defined in PlaybackQueue.h
    // alongside the queue logic this controller delegates transport to.
    static PlayerController *instance();

    const Track &currentTrack() const { return m_currentTrack; }
    int currentIndex() const { return m_playback.currentIndex(); }
    bool hasTrack() const { return m_playback.hasCurrent(); }
    bool isPlaying() const { return m_playing; }
    int positionSeconds() const { return m_positionMs / 1000; }
    int positionMilliseconds() const { return m_positionMs; }
    int durationSeconds() const { return m_currentTrack.durationSec; }

    const QVector<Track> &queue() const { return m_playback.queue(); }



    const QVector<Track> &playHistory() const { return m_playHistory; }
    bool shuffleEnabled() const { return m_shuffle; }
    RepeatMode repeatMode() const { return m_repeat; }

    bool autoplayEnabled() const;
    bool automixEnabled() const;
    // Sleep timer: 0 = off, otherwise pause after N minutes.
    int sleepTimerMinutes() const { return m_sleepTimerMinutes; }
    qint64 sleepTimerRemainingMs() const;
    ListeningStats *listeningStats() const { return m_stats; }
    bool isLiked(const Track &track) const;
    int volume() const { return m_volume; }
    bool muted() const { return m_muted; }
    bool usingRealAudio() const { return !m_simulated; }

    QVector<Track> playlist(const QString &name) const { return m_userPlaylists.value(name); }

    // Gets the first say on every song the user picks (playTrack): when it
    // returns true it has taken the song elsewhere (the Discord bot) and
    // nothing plays here.
    using PlayInterceptor =
        std::function<bool(const Track &track, const QVector<Track> &context, int contextIndex)>;
    void setPlayInterceptor(PlayInterceptor interceptor) { m_playInterceptor = std::move(interceptor); }

public slots:
    // contextIndex: the row picked in `context`, for a list that has the
    // same track more than once; -1 finds the first.
    void playTrack(const Track &track, const QVector<Track> &context = {}, int contextIndex = -1);
    void playTrackAtPosition(const Track &track, const QVector<Track> &context, int positionMs);
    void togglePlay();
    void next();
    void previous();
    void seekTo(int seconds);
    void setVolume(int volume);
    void toggleMute();
    void toggleShuffle();
    void cycleRepeat();
    void toggleLike(const Track &track);
    void toggleLikeCurrent();
    void addToQueue(const Track &track);
    // User video toggle: prefer the music video for the current/next
    // track (or fall back to audio-only for the current track).
    void setVideoMode(bool enabled);
    bool videoMode() const { return m_videoActive; }
    // Inserts after the current track (starts playback when idle).
    void playNext(const Track &track);
    // Radio sessions: play the seed, queue locally gathered similar
    // tracks immediately, then extend from a follow-up search.
    void startRadio(const Track &seed);
    void startRadioForArtist(const QString &artist);
    void startRadioForAlbum(const Track &seed);
    void removeFromQueue(int index);
    void moveInQueue(int from, int to);
    void setQueue(const QVector<Track> &tracks);
    void addToPlaylist(const QString &name, const Track &track);
    void setSleepTimerMinutes(int minutes);
    // Re-reads the Settings → Audio quality / Playback values
    // (normalize volume + volume level, crossfade, automix) and
    // applies them to the player. Called at startup and live from
    // SettingsPage whenever one of those controls changes.
    void applyAudioSettings();

signals:
    void trackChanged(const Track &track);
    // Emitted once per load after the UI has had its paint pass: the
    // heavy follow-up (theme, history, stats, metadata) runs behind it.
    void trackSettled(const Track &track);
    void playbackStateChanged(bool playing);
    void positionChanged(int position, int duration);

    void positionMillisecondsChanged(int positionMs, int durationMs);
    void likedSongsChanged();
    void queueChanged();
    void videoModeChanged(bool active);
    void playHistoryChanged(const QVector<Track> &history);
    void listeningStatsChanged();
    void shuffleChanged(bool enabled);
    void repeatChanged(int mode);
    void sleepTimerChanged(int minutes);
    void volumeChanged(int volume, bool muted);
    void statusChanged(const QString &status);
    // One-off message (confirmation, result, remark): shown briefly, no spinner.
    void noticeShown(const QString &text);

private slots:
    void tick();
    void onAudioReady(const Track &track, const QString &filePath);
    void onStreamReady(const Track &track, const QString &streamUrl);
    void onVideoReady(const Track &track, const QString &filePath);
    void onVideoFailed(const Track &track, const QString &error);
    void onAudioFailed(const Track &track, const QString &error);
    void onAutoplaySearchFinished(const QVector<Track> &tracks);
    void onAutoplaySearchFailed(const QString &error);
    void onRadioSearchFinished(const QVector<Track> &tracks);
    void onRadioSearchFailed(const QString &error);
    void onPrefetchAudioReady(const Track &track, const QString &filePath);
    void onPrefetchAudioFailed(const Track &track, const QString &error);

private:
    explicit PlayerController(QObject *parent = nullptr);

    // Creates the Backend Player (and wires its signals) on first use;
    // Player construction is deferred past app startup.
    Player *ensurePlayer();

    void loadCurrent(bool autoplay);
    void finishLoad(quint64 generation, const Track &track, bool autoplay,
                    bool outgoingEndedNaturally, double outgoingFraction);
    // Reopen state: queue + current track + position from
    // playback-session.json (restored paused; first play resumes at
    // the saved position via m_pendingSeekMs).
    bool restoreSession();
    void saveSession() const;
    void resolveAudio();
    void startVideo(const QString &path);









    void advanceToIndex(int index);
    void loadPlayHistory();
    void savePlayHistory() const;
    void recordPlayHistory(const Track &track);
    void emitPositionChanged();
    void beginResolve();
    void startAudio(const QString &path);
    void skipLeadingSilence(const QString &path);
    void stopAtQueueEnd();
    // A load or playback error leaves nothing to play: stop the clock and
    // the playing state, surface `message`, and make the next Play resolve
    // the track again instead of running a silent simulated clock.
    void abandonLoad(const QString &message);
    void storeResolvedFile(const QString &filePath);
    int effectiveVolume() const;



    // Submits the outgoing play to ListenBrainz when it qualifies
    // (>= 30 s listened or completed) — call before finalizeCurrent.
    void scrobbleFinalized(bool completedNaturally, double fractionPlayed);
    void maybeAutoplayNext();
    void maybeStartEarlyAutomix();
    QVector<Track> radioCandidates(const Track &seed) const;
    RadioPreferences radioPreferencesFor(const QVector<Track> &candidates) const;
    void startAutoplaySearch();
    void finishAutoplay(const QVector<Track> &tracks);



    void schedulePrefetch();
    void startNextPrefetch();
    void cachePrefetchedTrack(const Track &request, const Track &track, const QString &filePath);

    Track m_currentTrack;
    // Queue order/current index/shuffle bag/transport history. The pure
    // index logic lives in PlaybackQueue (unit tested); this controller
    // keeps m_currentTrack (the loaded, possibly metadata-updated copy).
    PlaybackQueue m_playback;
    bool m_playing = false;
    bool m_shuffle = false;
    RepeatMode m_repeat = RepeatOff;
    int m_positionMs = 0;
    PlayInterceptor m_playInterceptor;
    int m_volume = 40; // restored from QSettings in the constructor
    bool m_muted = false;
    bool m_simulated = true;

    QSet<QString> m_liked;
    QHash<QString, QVector<Track>> m_userPlaylists;

    QTimer m_sleepTimer;
    int m_sleepTimerMinutes = 0;
    qint64 m_currentStartedAtMs = 0;
    QTimer m_timer;
    // Debounces persisting volume during slider drags (see setVolume).
    QTimer m_volumeSaveTimer;
    // Debounces play-history JSON rewrites (see recordPlayHistory).
    QTimer m_historySaveTimer;
    // Debounces playback-session.json rewrites (queue/position saves).
    QTimer m_sessionSaveTimer;
    // True between a session restore and the first play press, so the
    // resumed play still gets a stats row + scrobble timestamp.
    bool m_restorePendingResume = false;
    YtDlp *m_resolver = nullptr;
    Player *m_player = nullptr;
    YtDlp *m_autoplaySearcher = nullptr;
    bool m_autoplayPending = false;
    YtDlp *m_radioSearcher = nullptr;
    int m_radioGeneration = 0;
    bool m_radioPending = false;
    bool m_radioHasSeed = false;
    bool m_radioAlbum = false;
    Track m_radioSeed;
    QString m_radioArtist;
    quint64 m_radioLoadGeneration = 0;
    bool m_radioStartedFromQueue = false;
    // True when the pending autoplay search was started early by
    // Automix (mid-track): finishing it only extends the queue
    // instead of cutting to the new track.
    bool m_autoplayEarly = false;
    QString m_automixSeedKey;
    Track m_autoplaySeed;
    QStringList m_autoplayQueries;
    int m_autoplayQueryIndex = -1;
    QVector<QString> m_recentKeys;
    QVector<Track> m_playHistory;
    ListeningStats *m_stats = nullptr;
    bool m_currentEndedNaturally = false;
    int m_pendingSeekMs = 0;
    int m_pendingSeekAttempts = 0;
    YtDlp *m_prefetcher = nullptr;
    // Fills the download cache for a track that is already playing from
    // a stream (opportunistic caching). Deliberately NOT the prefetcher:
    // its ready callback may take over the current track, which must
    // never restart a playing stream.
    YtDlp *m_cacheFiller = nullptr;
    // The current source is an expiring stream URL, not a local file.
    bool m_currentIsStream = false;
    // Track key for which the stream->download fallback already ran, so
    // a failing download cannot loop back into another stream attempt.
    QString m_streamFallbackKey;
    YtDlp *m_videoResolver = nullptr;
    bool m_videoActive = false; // a music video is actually playing
    bool m_videoWants = false; // user toggle: prefer video when available
    QString m_videoOptOutKey; // trackKey the user toggled video off for
    QVector<Track> m_prefetchQueue;
    Track m_prefetchCurrent;
    bool m_prefetchActive = false;
    bool m_waitingForPrefetchedCurrent = false;
    // The current track is loaded but its audio has not been resolved
    // yet (paused load, or the queue ended); the next play resolves it.
    // Skip-on-failure stops after this many broken tracks in a row, so a
    // queue that cannot load (offline, Repeat-All) never cycles forever.
    static constexpr int kMaxConsecutiveLoadFailures = 5;
    int m_consecutiveLoadFailures = 0;
    bool m_resolveDeferred = false;
    quint64 m_loadGeneration = 0;
    QSet<QString> m_prefetchFailedKeys;
};

} // namespace moodify

