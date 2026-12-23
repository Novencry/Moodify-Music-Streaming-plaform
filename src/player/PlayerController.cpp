#include "PlayerController.h"
#include "PlayerController_p.h"

#include "ArtworkCache.h"
#include "Backend.h"
#include "ListeningStats.h"
#include "LocalLibrary.h"
#include "MetadataClient.h"
#include "ScrobbleClient.h"
#include "SpotifyClient.h"
#include "TrackRegistry.h"

#include "Player.h"
#include "PlayHistoryStore.h"
#include "PlaybackSessionStore.h"
#include "YtDlp.h"
#include "LeadingSilence.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMediaPlayer>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>

#include <algorithm>
#include <cmath>



namespace moodify {

using detail::sameSong;

PlayerController *PlayerController::instance()
{
    static PlayerController *controller = new PlayerController(QCoreApplication::instance());
    return controller;
}

PlayerController::PlayerController(QObject *parent)
    : QObject(parent)
{


    {
        QSettings settings;
        // Restore the persisted volume. This used to hardcode 40 and
        // write it straight back, so the user's volume was reset on
        // every launch no matter what the slider had been left at.
        m_volume = qBound(0, settings.value(QStringLiteral("moodify/volume"), 40).toInt(),
                          100);
        m_muted = settings.value(QStringLiteral("moodify/muted"), false).toBool();
        m_shuffle = settings.value(QStringLiteral("moodify/shuffle"), false).toBool();
        m_repeat = static_cast<RepeatMode>(
            qBound(0, settings.value(QStringLiteral("moodify/repeat"), 0).toInt(), 2));
        // One-time migration for the Off -> Repeat-One -> Repeat-All cycle
        // order: a mode persisted under the old order (notably Repeat-One)
        // would make the first click cycle *away* from looping the current
        // song. Start from Off once so the first click engages Repeat-One;
        // the chosen mode is persisted normally from then on.
        if (!settings.contains(QStringLiteral("moodify/repeatCycleV2"))) {
            settings.setValue(QStringLiteral("moodify/repeatCycleV2"), true);
            m_repeat = RepeatOff;
            settings.setValue(QStringLiteral("moodify/repeat"), int(m_repeat));
        }
    }
    qInfo() << "Restored player state - volume:" << m_volume << "muted:" << m_muted
            << "shuffle:" << m_shuffle << "repeat:" << int(m_repeat);
    loadPlayHistory();
    m_stats = new ListeningStats(this);
    connect(m_stats, &ListeningStats::statsChanged, this,
            [this] { emit listeningStatsChanged(); });

    // Moodify-local liked music (LocalLibrary) is the persistent source of
    // truth for hearts, cached in m_liked for O(1) paint-time lookups.
    // Kept separate from Spotify saved tracks / YouTube liked videos.
    const auto reloadLikedCache = [this] {
        QSet<QString> keys;
        for (const Track &track : LocalLibrary::instance()->likedTracks())
            keys.insert(trackKey(track));
        if (keys != m_liked) {
            m_liked = keys;
            emit likedSongsChanged();
        }
    };
    reloadLikedCache();
    // Incremental updates: setLiked is the only liked_tracks writer, so
    // maintain the cache from likedChanged instead of re-reading the
    // whole table on every libraryChanged (playlist edits included).
    connect(LocalLibrary::instance(), &LocalLibrary::likedChanged, this,
            [this](const Track &track, bool liked) {
                const QString key = trackKey(track);
                bool changed = false;
                if (liked && !m_liked.contains(key)) {
                    m_liked.insert(key);
                    changed = true;
                } else if (!liked && m_liked.remove(key)) {
                    changed = true;
                }
                if (changed)
                    emit likedSongsChanged();
            });

    m_timer.setInterval(250);
    m_timer.setTimerType(Qt::CoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, &PlayerController::tick);

    m_sleepTimer.setSingleShot(true);
    connect(&m_sleepTimer, &QTimer::timeout, this, [this] {
        m_sleepTimerMinutes = 0;
        QSettings().setValue(QStringLiteral("moodify/settings/sleepTimer"), 0); // or it returns on restart
        emit sleepTimerChanged(0);
        if (m_playing)
            togglePlay();
        emit noticeShown(tr("Sleep timer finished. Playback paused"));
    });
    // Restore the Settings sleep-timer choice (index-persisted). The
    // countdown arms on the next playback start (see startAudio), not
    // at launch, so an idle app doesn't burn the timer.
    {
        static const int kSleepMinutes[] = {0, 15, 30, 45, 60, 90};
        const int idx =
            QSettings().value(QStringLiteral("moodify/settings/sleepTimer"), 0).toInt();
        m_sleepTimerMinutes = kSleepMinutes[qBound(0, idx, 5)];
    }

    m_volumeSaveTimer.setSingleShot(true);
    m_volumeSaveTimer.setInterval(250);
    connect(&m_volumeSaveTimer, &QTimer::timeout, this, [this] {
        QSettings settings;
        settings.setValue(QStringLiteral("moodify/volume"), m_volume);
        settings.setValue(QStringLiteral("moodify/muted"), m_muted);
    });

    // Play-history writes were a synchronous full-file rewrite on every
    // track load; debounce them and flush once more at quit.
    m_historySaveTimer.setSingleShot(true);
    m_historySaveTimer.setInterval(2000);
    connect(&m_historySaveTimer, &QTimer::timeout, this, [this] { savePlayHistory(); });
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
            [this] { savePlayHistory(); });
    // Finalize the in-progress play at quit so its listened seconds
    // land in the stats the top-tracks charts are built from.
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        if (!m_stats || !hasTrack())
            return;
        const double fraction = m_currentEndedNaturally ? 1.0
            : m_currentTrack.durationSec > 0
                ? double(m_positionMs) / (double(m_currentTrack.durationSec) * 1000.0)
                : 0.0;
        scrobbleFinalized(m_currentEndedNaturally, fraction);
        m_stats->finalizeCurrent(m_currentEndedNaturally, fraction);
    });
    // Close the stats database while a QCoreApplication still exists
    // (registered after the finalize handler above, so it runs second):
    // otherwise ~ListeningStats runs during ~QCoreApplication teardown
    // and QSqlDatabase warns on every quit (diagnostics #11/#12/#14/#15).
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
            [this] { if (m_stats) m_stats->closeDatabase(); });

    m_resolver = new YtDlp(this);
#ifdef MOODIFY_ARCH_MODULES
    // .arch providers sit first in the playback chain (resolver only;
    // prefetch/downloads keep the yt-dlp path so files land in cache).
    if (auto *arch = Backend::instance()->archModules())
        m_resolver->setArchModuleManager(arch);
#endif
    connect(m_resolver, &YtDlp::audioReady, this, &PlayerController::onAudioReady);
    connect(m_resolver, &YtDlp::streamReady, this, &PlayerController::onStreamReady);
    connect(m_resolver, &YtDlp::audioFailed, this, &PlayerController::onAudioFailed);
    connect(m_resolver, &YtDlp::audioProgress, this, [this](const QString &status) {
        emit statusChanged(status);
    });



    m_radioSearcher = new YtDlp(this);
    connect(m_radioSearcher, &YtDlp::searchFinished, this, &PlayerController::onRadioSearchFinished);
    connect(m_radioSearcher, &YtDlp::searchFailed, this, &PlayerController::onRadioSearchFailed);

    m_autoplaySearcher = new YtDlp(this);
    connect(m_autoplaySearcher, &YtDlp::searchFinished, this,
            &PlayerController::onAutoplaySearchFinished);
    connect(m_autoplaySearcher, &YtDlp::searchFailed, this,
            &PlayerController::onAutoplaySearchFailed);




    m_prefetcher = new YtDlp(this);
    connect(m_prefetcher, &YtDlp::audioReady, this, &PlayerController::onPrefetchAudioReady);
    connect(m_prefetcher, &YtDlp::audioFailed, this, &PlayerController::onPrefetchAudioFailed);

    // Opportunistic cache fill for streamed playback (see m_cacheFiller):
    // completions are logged only; they must never take over playback.
    m_cacheFiller = new YtDlp(this);
    connect(m_cacheFiller, &YtDlp::audioReady, this,
            [](const Track &track, const QString &filePath) {
                qInfo() << "Cached streamed track" << track.title << "->" << filePath;
            });
    connect(m_cacheFiller, &YtDlp::audioFailed, this,
            [](const Track &track, const QString &error) {
                qWarning() << "Cache fill failed for" << track.title << ":" << error;
            });

    m_videoResolver = new YtDlp(this);
    connect(m_videoResolver, &YtDlp::videoReady, this, &PlayerController::onVideoReady);
    connect(m_videoResolver, &YtDlp::videoFailed, this, &PlayerController::onVideoFailed);
    connect(m_videoResolver, &YtDlp::audioProgress, this, [this](const QString &status) {
        emit statusChanged(status);
    });



    connect(Backend::instance()->metadata(), &MetadataClient::metadataReady, this,
            [this](const Track &track, const TrackMetadata &metadata) {
                if (!hasTrack() || !sameSong(m_currentTrack, track))
                    return;
                if (!metadata.genre.isEmpty())
                    m_currentTrack.genre = metadata.genre;
                if (m_currentTrack.album.isEmpty())
                    m_currentTrack.album = metadata.album;
                if (m_currentTrack.year == 0)
                    m_currentTrack.year = metadata.year;
                if (m_currentTrack.artworkUrl.isEmpty())
                    m_currentTrack.artworkUrl = metadata.artworkUrl;
                if (m_playback.currentIndex() >= 0 && m_playback.currentIndex() < m_playback.queue().size())
                    m_playback.queue()[m_playback.currentIndex()] = m_currentTrack;
            });

    // Player creation + signal wiring deferred to ensurePlayer() so
    // startup does not pay QMediaPlayer init before the first frame.

    // Playback-session persistence (queue + track + position across
    // restarts). Saves are debounced: position ticks at 4 Hz while
    // playing, so an already-running save timer is not restarted;
    // the session lands at least every few seconds during playback
    // and synchronously on quit.
    m_sessionSaveTimer.setSingleShot(true);
    m_sessionSaveTimer.setInterval(2000);
    connect(&m_sessionSaveTimer, &QTimer::timeout, this, [this] { saveSession(); });
    const auto scheduleSessionSave = [this] {
        if (!m_sessionSaveTimer.isActive())
            m_sessionSaveTimer.start();
    };
    connect(this, &PlayerController::queueChanged, this, scheduleSessionSave);
    connect(this, &PlayerController::trackChanged, this, scheduleSessionSave);
    connect(this, &PlayerController::positionChanged, this, scheduleSessionSave);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
            [this] { saveSession(); });

    // Reopen where playback left off (paused at the saved position).
    restoreSession();
}

Player *PlayerController::ensurePlayer()
{
    if (m_player)
        return m_player;
    m_player = Backend::instance()->player();
    connect(m_player, &Player::positionChanged, this, [this](qint64 ms) {
        if (m_simulated)
            return;
        if (m_pendingSeekMs > 0) {
            // In DSP mode every seek restarts the FFmpeg pipeline, so
            // retrying 12x on successive position reports is very
            // costly; 2 retries there, 12 on the native path.
            const int maxSeekAttempts = m_player->usingDsp() ? 2 : 12;
            if (ms >= m_pendingSeekMs - 1500) {
                m_pendingSeekMs = 0;
                m_pendingSeekAttempts = 0;
            } else if (m_pendingSeekAttempts < maxSeekAttempts) {
                ++m_pendingSeekAttempts;
                m_player->seek(m_pendingSeekMs);
            } else {
                m_pendingSeekMs = 0;
                m_pendingSeekAttempts = 0;
            }
        }
        m_positionMs = int(ms);
        emitPositionChanged();
        maybeStartEarlyAutomix();
    });
    connect(m_player, &Player::durationChanged, this, [this](qint64 ms) {
        if (m_simulated || ms < 1000)
            return;
        m_currentTrack.durationSec = int(ms / 1000);
        if (m_playback.currentIndex() >= 0 && m_playback.currentIndex() < m_playback.queue().size())
            m_playback.queue()[m_playback.currentIndex()].durationSec = m_currentTrack.durationSec;
        TrackRegistry::instance()->remember(QVector<Track>{m_currentTrack});
        qInfo() << "Duration" << m_currentTrack.durationSec << m_currentTrack.title;
        emitPositionChanged();
    });
    connect(m_player, &Player::stateChanged, this, [this](QMediaPlayer::PlaybackState state) {
        if (m_simulated)
            return;
        m_playing = state == QMediaPlayer::PlayingState;
        if (m_playing)
            m_consecutiveLoadFailures = 0;
        qInfo() << "Player state" << int(state) << m_currentTrack.title;
        emit playbackStateChanged(m_playing);
        m_player->setPowerThrottlingExempt(m_playing);
    });
    connect(m_player, &Player::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (m_simulated)
            return;
        qInfo() << "Media status" << int(status) << m_currentTrack.title;
        if (status == QMediaPlayer::EndOfMedia) {
            if (m_repeat == RepeatOne) {
                qInfo() << "RepeatOne: restarting" << m_currentTrack.title;
                scrobbleFinalized(true, 1.0);
                if (m_stats) {
                    m_stats->finalizeCurrent(true, 1.0);
                    m_stats->recordStart(m_currentTrack);
                    m_currentStartedAtMs = QDateTime::currentMSecsSinceEpoch();
                }




                // Restart whatever actually played. The resolved local file is
                // preferred, but fall back to the player's current source:
                // for URL/DSP playback the seek fallback below dead-ends
                // (the native player has no source loaded in DSP mode), which
                // made Repeat-One appear to do nothing at the end of a song.
                QString source = m_currentTrack.localFile;
                const auto isUrlSource = [](const QString &value) {
                    return value.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
                        || value.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)
                        || value.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive);
                };
                if (source.isEmpty() || (!isUrlSource(source) && !QFile::exists(source)))
                    source = m_player->currentPath();
                if (!source.isEmpty() && (isUrlSource(source) || QFile::exists(source))) {
                    const bool isVideoSource = source.contains(QStringLiteral(".video."));
                    if (isVideoSource)
                        m_player->playFileVideo(source);
                    else
                        m_player->playFile(source);
                } else {
                    qWarning() << "RepeatOne: no replayable source for"
                               << m_currentTrack.title << "- falling back to seek";
                    seekTo(0);
                    if (m_player->state() != QMediaPlayer::PlayingState)
                        m_player->togglePause();
                }
                m_positionMs = 0;
                emitPositionChanged();
                return;
            }
            m_currentEndedNaturally = true;
            next();
        }
    });
    connect(m_player, &Player::errorOccurred, this, [this](const QString &error, bool sourceUnreadable) {
        if (m_simulated)
            return;
        // A video that fails to load/decode (e.g. a codec the Windows
        // Media Foundation backend rejects) must not wedge playback:
        // drop back to the audio stream for this track instead of the
        // simulated-clock fallback below.
        if (m_player->videoMode()) {
            qWarning() << "Music video playback failed, falling back to audio:"
                       << error;
            m_videoActive = false;
            emit videoModeChanged(false);
            resolveAudio();
            return;
        }
        // A streamed source that fails to load/decode (expired URL,
        // codec the backend rejects) falls back to the resumable
        // download for this track, once per track, so a broken
        // download cannot loop back into another stream attempt.
        if (m_currentIsStream && m_streamFallbackKey != trackKey(m_currentTrack)) {
            qWarning() << "Stream playback failed, downloading instead:" << error;
            m_streamFallbackKey = trackKey(m_currentTrack);
            m_currentIsStream = false;
            emit statusChanged(tr("Stream failed. Downloading \"%1\" instead…")
                                     .arg(m_currentTrack.title));
            m_pendingSeekMs = m_positionMs;
            m_resolver->fetchAudioDownloadOnly(m_currentTrack);
            return;
        }
        qWarning() << "Player error:" << error;
        if (sourceUnreadable && !m_currentTrack.localFile.isEmpty()
            && YtDlp::isCacheFile(m_currentTrack.localFile)) {
            QFile::remove(m_currentTrack.localFile);
            m_currentTrack.localFile.clear();
            if (m_playback.currentIndex() >= 0 && m_playback.currentIndex() < m_playback.queue().size())
                m_playback.queue()[m_playback.currentIndex()].localFile.clear();
        }
        abandonLoad(error);
    });
    m_player->setVolume(effectiveVolume());
    applyAudioSettings();
    return m_player;
}

bool PlayerController::automixEnabled() const
{
    return QSettings().value(QStringLiteral("moodify/settings/automix"), false).toBool();
}

void PlayerController::applyAudioSettings()
{
    if (!m_player)
        return;
    const QSettings settings;

    // Normalize volume (EBU R128 loudnorm in the DSP pipeline) and
    // its target loudness level: Quiet/Normal/Loud map to the usual
    // streaming LUFS targets.
    const bool normalize =
        settings.value(QStringLiteral("moodify/settings/normalizeVolume"), true).toBool();
    static const double kLevelLufs[] = {-19.0, -14.0, -11.0};
    const int level = qBound(0, settings.value(QStringLiteral("moodify/settings/volumeLevel"), 1).toInt(), 2);
    m_player->setLoudnessTarget(kLevelLufs[level]);
    m_player->setEbuR128(normalize);

    // Crossfade. Automix implies it (with a longer blend) so queue
    // transitions, including its seamlessly extended ones, blend
    // instead of cutting.
    bool crossfadeEnabled =
        settings.value(QStringLiteral("moodify/settings/crossfade"), false).toBool();
    int crossfadeSecs =
        qBound(1, settings.value(QStringLiteral("moodify/settings/crossfadeSeconds"), 4).toInt(), 12);
    if (automixEnabled()) {
        crossfadeEnabled = true;
        crossfadeSecs = qMax(crossfadeSecs, 8);
    }
    m_player->setCrossfade(crossfadeEnabled, crossfadeSecs * 1000);
}

bool PlayerController::autoplayEnabled() const
{

    return QSettings().value(QStringLiteral("moodify/settings/autoplay"), true).toBool();
}

int PlayerController::effectiveVolume() const
{
    if (m_muted)
        return 0;
    // Perceptual (pow) curve over the full 0-100 range: slider 100 must
    // reach full output. The previous 70x multiplier capped playback at
    // 70% no matter how far the slider was raised (50% slider ≈ 29%
    // output), which read as "volume stuck low".
    const double normalized = m_volume / 100.0;
    return int(std::lround(100.0 * std::pow(normalized, 1.25)));
}

void PlayerController::emitPositionChanged()
{
    emit positionChanged(m_positionMs / 1000, m_currentTrack.durationSec);
    emit positionMillisecondsChanged(m_positionMs,
                                     m_currentTrack.durationSec * 1000);
}

bool PlayerController::isLiked(const Track &track) const
{
    return m_liked.contains(trackKey(track));
}

void PlayerController::playTrack(const Track &track, const QVector<Track> &context, int contextIndex)
{
    if (m_playInterceptor && m_playInterceptor(track, context, contextIndex))
        return;
    const int index = m_playback.locateTrack(track, context, contextIndex);
    qInfo() << "Play track" << track.title << "index" << index;
    m_playback.setCurrentIndex(index);

    m_playback.clearNavigationHistory();
    if (m_shuffle)
        m_playback.rebuildShuffleBag();
    else
        m_playback.clearShuffleBag();
    TrackRegistry::instance()->remember(m_playback.queue());
    loadCurrent(true);
    emit queueChanged();
}

void PlayerController::playTrackAtPosition(const Track &track, const QVector<Track> &context,
                                           int positionMs)
{
    playTrack(track, context);
    if (positionMs <= 0)
        return;
    seekTo(positionMs / 1000);
    m_pendingSeekMs = positionMs;
}

void PlayerController::scrobbleFinalized(bool completedNaturally, double fractionPlayed)
{
    // Same qualification ListeningStats uses for its charts: played to
    // completion (>= 90% counts) or listened for at least 30 seconds.
    // A zero start timestamp means no play was ever recorded (e.g. a
    // session-restored track that was skipped before first play);
    // submitting it would timestamp the listen at the epoch.
    if (m_currentStartedAtMs <= 0
        || m_currentTrack.title.trimmed().isEmpty() || m_currentTrack.durationSec <= 0)
        return;
    const double listenedSec = fractionPlayed * m_currentTrack.durationSec;
    if (!completedNaturally && fractionPlayed < 0.9 && listenedSec < 30)
        return;
    Backend *backend = Backend::instance();
    if (!backend || !backend->scrobbler())
        return;
    backend->scrobbler()->submitListen(m_currentTrack, m_currentStartedAtMs / 1000);
}

void PlayerController::setSleepTimerMinutes(int minutes)
{
    minutes = qMax(0, minutes);
    m_sleepTimerMinutes = minutes;
    if (minutes > 0)
        m_sleepTimer.start(minutes * 60 * 1000);
    else
        m_sleepTimer.stop();
    emit sleepTimerChanged(minutes);
}

qint64 PlayerController::sleepTimerRemainingMs() const
{
    return m_sleepTimer.isActive() ? m_sleepTimer.remainingTime() : 0;
}

void PlayerController::loadCurrent(bool autoplay)
{
    if (m_playback.currentIndex() < 0 || m_playback.currentIndex() >= m_playback.queue().size())
        return;

    const bool outgoingEndedNaturally = m_currentEndedNaturally;
    // A track that ended naturally was fully heard, even if the end of the
    // queue already reset the position to 0.
    const double outgoingFraction = outgoingEndedNaturally ? 1.0
        : m_currentTrack.durationSec > 0
            ? double(m_positionMs) / (double(m_currentTrack.durationSec) * 1000.0)
            : 0.0;
    if (m_stats)
        scrobbleFinalized(outgoingEndedNaturally, outgoingFraction);
    m_currentEndedNaturally = false;
    m_resolveDeferred = false;
    m_autoplayEarly = false;
    m_automixSeedKey.clear();
    m_pendingSeekMs = 0;
    m_pendingSeekAttempts = 0;
    // A fresh load supersedes any pending session-resume bookkeeping
    // (restoreSession re-arms it afterwards when restoring).
    m_restorePendingResume = false;

    m_currentTrack = m_playback.queue().at(m_playback.currentIndex());
    ensureDisplayData(m_currentTrack);
    m_playback.queue()[m_playback.currentIndex()] = m_currentTrack;
    m_waitingForPrefetchedCurrent = false;

    const QString key = trackKey(m_currentTrack);
    if (m_recentKeys.isEmpty() || m_recentKeys.last() != key)
        m_recentKeys.append(key);
    while (m_recentKeys.size() > 60)
        m_recentKeys.removeFirst();
    if (autoplay && m_stats)
        m_currentStartedAtMs = QDateTime::currentMSecsSinceEpoch();
    m_videoActive = false;
    emit videoModeChanged(false);

    ArtworkCache::instance()->requestArtwork(m_currentTrack);
    m_positionMs = 0;
    m_playing = autoplay;
    m_simulated = true;

    const quint64 generation = ++m_loadGeneration;
    emit trackChanged(m_currentTrack);
    emitPositionChanged();
    emit playbackStateChanged(m_playing);
    // Keep the process unthrottled while this track is (meant to be)
    // playing, including the simulated-clock path below where Player
    // itself reports Stopped: a throttled background process freezes
    // the 250ms tick and Repeat-All/Autoplay never advance.
    if (m_player)
        m_player->setPowerThrottlingExempt(m_playing);

    if (!autoplay) {
        m_resolveDeferred = true;
        if (m_player)
            m_player->stop();
        m_timer.stop();
    }

    // Everything below touches disk, the database or the audio backend. It
    // runs after the UI has had its paint pass, in click order.
    const Track track = m_currentTrack;
    QMetaObject::invokeMethod(
        this,
        [this, generation, track, autoplay, outgoingEndedNaturally, outgoingFraction] {
            finishLoad(generation, track, autoplay, outgoingEndedNaturally, outgoingFraction);
        },
        Qt::QueuedConnection);
}

void PlayerController::finishLoad(quint64 generation, const Track &track, bool autoplay,
                                  bool outgoingEndedNaturally, double outgoingFraction)
{
    if (m_stats)
        m_stats->finalizeCurrent(outgoingEndedNaturally, outgoingFraction);
    if (generation != m_loadGeneration)
        return;

    if (autoplay) {
        if (m_playing && m_simulated)
            beginResolve();
        else if (!m_playing)
            m_resolveDeferred = true;
    }

    emit trackSettled(track);

    recordPlayHistory(track);
    if (autoplay && m_stats)
        m_stats->recordStart(track);
    if (track.genre.trimmed().isEmpty())
        Backend::instance()->metadata()->fetch(track);
}


void PlayerController::beginResolve()
{
    // Offline-only mode: local files and explicit downloads (whose cache
    // files the resolver would find anyway) play; everything else stops
    // with a clear status instead of touching the network.
    if (QSettings().value(QStringLiteral("moodify/offlineOnly"), false).toBool()) {
        const bool localOk = !m_currentTrack.localFile.isEmpty()
            && QFile::exists(m_currentTrack.localFile)
            && !m_currentTrack.localFile.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
            && !m_currentTrack.localFile.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
        bool available = localOk || LocalLibrary::instance()->isDownloaded(m_currentTrack);
        if (!available && !m_currentTrack.id.isEmpty())
            available = !YtDlp::findCachedFile(m_currentTrack.id, 1).isEmpty();
        if (!available) {
            abandonLoad(tr("Offline mode: \"%1\" is not downloaded").arg(m_currentTrack.title));
            return;
        }
    }
    if (m_currentTrack.localFile.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
        || m_currentTrack.localFile.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
        startAudio(m_currentTrack.localFile);
        return;
    }

    const TrackVariant variant = trackVariantOf(m_currentTrack);
    const bool streamableSource = m_currentTrack.localFile.isEmpty()
        || m_currentTrack.localFile.contains(QStringLiteral(".video."));
    const bool wantsVideo = streamableSource
        && (m_videoWants || variant == TrackVariant::MusicVideo
            || variant == TrackVariant::LyricVideo)
        && trackKey(m_currentTrack) != m_videoOptOutKey;
    if (wantsVideo && m_currentTrack.localFile.contains(QStringLiteral(".video."))
        && QFile::exists(m_currentTrack.localFile)) {
        startVideo(m_currentTrack.localFile);
        return;
    }

    if (wantsVideo) {
        emit statusChanged(tr("Loading music video \"%1\"…").arg(m_currentTrack.title));
        m_timer.start();
        m_videoResolver->fetchVideo(m_currentTrack);
        return;
    }

    if (!m_currentTrack.localFile.isEmpty() && QFile::exists(m_currentTrack.localFile)) {
        startAudio(m_currentTrack.localFile);
        return;
    }

    resolveAudio();
}

void PlayerController::resolveAudio()
{
    Track request = m_currentTrack;
    if (request.id.isEmpty()) {


        request.source = TrackSource::Spotify;
    }

    emit statusChanged(tr("Loading \"%1\"…").arg(m_currentTrack.title));
    m_timer.start();




    if (m_prefetchActive && trackKey(request) == trackKey(m_prefetchCurrent)) {
        m_waitingForPrefetchedCurrent = true;
        return;
    }
    m_waitingForPrefetchedCurrent = false;
    m_resolver->fetchAudioStreamFirst(request);
}

// Jumps over dead air at the start of a downloaded YouTube song once the
// background check answers (it lands during the silence, so it is not heard).
void PlayerController::skipLeadingSilence(const QString &path)
{
    if (m_currentIsStream || !LeadingSilence::isDownloadedSong(path)
        || !QSettings().value(QStringLiteral("moodify/settings/trimLeadingSilence"), true).toBool())
        return;
    const QString key = trackKey(m_currentTrack);
    LeadingSilence::detect(this, path, [this, key](int skipMs) {
        if (skipMs <= 0 || trackKey(m_currentTrack) != key || m_pendingSeekMs > 0 || m_positionMs >= skipMs)
            return;
        ensurePlayer()->seek(skipMs);
    });
}

void PlayerController::startAudio(const QString &path)
{
    qInfo() << "Starting audio" << path;
    m_currentIsStream = path.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
        || path.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
    m_simulated = false;
    m_timer.stop();
    ensurePlayer()->playFile(path);
    if (m_pendingSeekMs > 0)
        ensurePlayer()->seek(m_pendingSeekMs);
    else
        skipLeadingSilence(path);
    if (m_sleepTimerMinutes > 0 && !m_sleepTimer.isActive())
        m_sleepTimer.start(m_sleepTimerMinutes * 60 * 1000);
    m_playing = true;
    if (m_videoActive) {
        m_videoActive = false;
        emit videoModeChanged(false);
    }
    emit statusChanged(QString());
    emit playbackStateChanged(true);
    schedulePrefetch();
}

void PlayerController::setVideoMode(bool enabled)
{
    m_videoWants = enabled;
    if (!hasTrack())
        return; // remembered for the next load (see beginResolve)
    if (enabled) {
        m_videoOptOutKey.clear();
        if (m_videoActive)
            return;
        if (m_currentTrack.localFile.contains(QStringLiteral(".video."))
            && QFile::exists(m_currentTrack.localFile)) {
            startVideo(m_currentTrack.localFile);
            return;
        }
        if (!m_currentTrack.localFile.isEmpty()
            && !m_currentTrack.localFile.contains(QStringLiteral(".video.")))
            return; // a local audio file has no video to switch to
        emit statusChanged(tr("Loading music video \"%1\"…").arg(m_currentTrack.title));
        m_timer.start();
        m_videoResolver->fetchVideo(m_currentTrack);
    } else {
        m_videoOptOutKey = trackKey(m_currentTrack);
        if (m_videoActive) {
            // Reload as audio at the current position.
            m_pendingSeekMs = m_positionMs;
            loadCurrent(true);
        }
    }
}

void PlayerController::startVideo(const QString &path)
{
    qInfo() << "Starting music video" << path;
    m_simulated = false;
    m_videoActive = true;
    m_timer.stop();
    emit videoModeChanged(true);
    ensurePlayer()->playFileVideo(path);
    if (m_pendingSeekMs > 0)
        ensurePlayer()->seek(m_pendingSeekMs);
    m_playing = true;
    emit videoModeChanged(true);
    emit statusChanged(QString());
    emit playbackStateChanged(true);
    schedulePrefetch();
}

void PlayerController::onVideoReady(const Track &track, const QString &filePath)
{
    if (!sameSong(m_currentTrack, track))
        return;

    qInfo() << "Music video ready" << filePath;
    if (m_currentTrack.id.isEmpty() && !track.id.isEmpty()) {
        m_currentTrack.id = track.id;
        m_currentTrack.source = TrackSource::YouTube;
    }
    if (!track.title.isEmpty())
        m_currentTrack.title = track.title;
    if (m_currentTrack.artworkUrl.isEmpty() && !track.artworkUrl.isEmpty())
        m_currentTrack.artworkUrl = track.artworkUrl;
    storeResolvedFile(filePath);

    if (m_playing)
        startVideo(filePath);
    else
        emit statusChanged(tr("Ready to play \"%1\"").arg(m_currentTrack.title));
}

void PlayerController::onVideoFailed(const Track &track, const QString &error)
{
    if (!sameSong(m_currentTrack, track))
        return;

    qWarning() << "Music video failed, falling back to audio:" << error.simplified();
    m_videoActive = false;
    emit videoModeChanged(false);
    resolveAudio();
}

void PlayerController::storeResolvedFile(const QString &filePath)
{
    m_currentTrack.localFile = filePath;
    if (m_playback.currentIndex() >= 0 && m_playback.currentIndex() < m_playback.queue().size())
        m_playback.queue()[m_playback.currentIndex()] = m_currentTrack;
}

void PlayerController::onAudioReady(const Track &track, const QString &filePath)
{
    if (!sameSong(m_currentTrack, track))
        return;

    qInfo() << "Audio ready" << filePath;
    m_streamFallbackKey.clear();
    m_prefetchFailedKeys.remove(trackKey(m_currentTrack));
    m_prefetchFailedKeys.remove(trackKey(track));
    if (m_currentTrack.id.isEmpty() && !track.id.isEmpty()) {
        m_currentTrack.id = track.id;
        m_currentTrack.source = TrackSource::YouTube;
    }

    if (!track.title.isEmpty())
        m_currentTrack.title = track.title;
    if (m_currentTrack.artworkUrl.isEmpty() && !track.artworkUrl.isEmpty())
        m_currentTrack.artworkUrl = track.artworkUrl;
    storeResolvedFile(filePath);

    if (m_playing)
        startAudio(filePath);
    else
        emit statusChanged(tr("Ready to play \"%1\"").arg(m_currentTrack.title));
}

void PlayerController::onStreamReady(const Track &track, const QString &streamUrl)
{
    if (!sameSong(m_currentTrack, track))
        return;

    qInfo() << "Stream ready" << streamUrl.left(60) << "…";
    m_prefetchFailedKeys.remove(trackKey(m_currentTrack));
    m_prefetchFailedKeys.remove(trackKey(track));
    if (m_currentTrack.id.isEmpty() && !track.id.isEmpty()) {
        m_currentTrack.id = track.id;
        m_currentTrack.source = TrackSource::YouTube;
    }
    if (!track.title.isEmpty())
        m_currentTrack.title = track.title;
    if (m_currentTrack.artworkUrl.isEmpty() && !track.artworkUrl.isEmpty())
        m_currentTrack.artworkUrl = track.artworkUrl;
    // Unlike a downloaded file the URL expires within hours: keep it in
    // memory only (never in the persisted session), so a restart
    // re-resolves the track instead of playing a dead link.
    m_currentTrack.localFile = streamUrl;
    if (m_playback.currentIndex() >= 0 && m_playback.currentIndex() < m_playback.queue().size())
        m_playback.queue()[m_playback.currentIndex()] = m_currentTrack;

    if (m_playing)
        startAudio(streamUrl);
    else
        emit statusChanged(tr("Ready to play \"%1\"").arg(m_currentTrack.title));

    // Opportunistic caching (Android-method hybrid): while the stream
    // plays, fill the download cache in the background so the next play
    // is local. The filler must never take over playback (see header).
    if (YtDlp::opportunisticCacheEnabled() && !track.id.isEmpty()) {
        Track fill = track;
        fill.source = TrackSource::YouTube;
        m_cacheFiller->fetchAudio(fill, true);
    }
}

void PlayerController::onAudioFailed(const Track &track, const QString &error)
{
    if (!sameSong(m_currentTrack, track))
        return;

    qWarning() << "Audio failed:" << error.simplified();
    abandonLoad(error.simplified());
}

void PlayerController::abandonLoad(const QString &message)
{
    m_simulated = true;
    m_timer.stop();
    ++m_consecutiveLoadFailures;
    if (m_playing && m_repeat != RepeatOne
        && m_consecutiveLoadFailures < kMaxConsecutiveLoadFailures
        && !m_playback.upcomingIndices(m_shuffle, m_repeat == RepeatAll, 1).isEmpty()) {
        // A broken track must not stop the whole playlist: report it and
        // move on as if it had ended. Repeat-One and the end of the queue
        // fall through to the stop below, so a broken track cannot loop.
        emit statusChanged(message);
        next();
        return;
    }
    m_resolveDeferred = true;
    if (m_playing) {
        m_playing = false;
        emit playbackStateChanged(false);
    }
    if (m_player)
        m_player->setPowerThrottlingExempt(false);
    emit statusChanged(message);
}

void PlayerController::togglePlay()
{
    if (!hasTrack()) {
        if (m_playback.queue().isEmpty())
            return;
        m_playback.setCurrentIndex(0);
        loadCurrent(true);
        return;
    }

    // First play after a session restore: the resumed play still
    // needs its stats row / scrobble timestamp.
    if (!m_playing && m_restorePendingResume) {
        m_restorePendingResume = false;
        if (m_stats)
            m_stats->recordStart(m_currentTrack);
        m_currentStartedAtMs = QDateTime::currentMSecsSinceEpoch();
    }

    if (!m_simulated) {
        ensurePlayer()->togglePause();
        return;
    }

    if (m_resolveDeferred && !m_playing) {
        m_resolveDeferred = false;
        if (m_positionMs > 0)
            m_pendingSeekMs = m_positionMs;
        m_playing = true;
        emit playbackStateChanged(true);
        beginResolve();
        return;
    }

    if (!m_playing && !m_currentTrack.localFile.isEmpty()
        && (QFile::exists(m_currentTrack.localFile)
            || m_currentTrack.localFile.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
            || m_currentTrack.localFile.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))) {
        startAudio(m_currentTrack.localFile);
        return;
    }

    m_playing = !m_playing;
    if (m_playing) {
        m_timer.start();
        schedulePrefetch();
    } else {
        m_timer.stop();
    }
    emit playbackStateChanged(m_playing);
    if (m_player)
        m_player->setPowerThrottlingExempt(m_playing);
}

void PlayerController::advanceToIndex(int index)
{
    if (!m_playback.advanceTo(index))
        return;
    loadCurrent(true);
}

void PlayerController::next()
{
    if (m_playback.queue().isEmpty())
        return;
    const int index = m_playback.pickNextIndex(m_shuffle, m_repeat == RepeatAll);
    if (index < 0) {
        qInfo() << "Transport next: queue exhausted (repeat" << int(m_repeat)
                << "shuffle" << m_shuffle << ")";
        maybeAutoplayNext();
        return;
    }
    qInfo() << "Transport next -> index" << index << "of" << m_playback.queue().size()
            << "(repeat" << int(m_repeat) << "shuffle" << m_shuffle << ")";
    advanceToIndex(index);
}

void PlayerController::previous()
{
    if (!hasTrack())
        return;
    if (m_positionMs > 3000) {
        seekTo(0);
        return;
    }


    const int index = m_playback.takePreviousIndex(m_repeat == RepeatAll);
    if (index < 0) {
        seekTo(0);
        return;
    }
    qInfo() << "Transport previous -> index" << index;
    m_playback.setCurrentIndex(index);
    loadCurrent(m_playing);
}

void PlayerController::seekTo(int seconds)
{
    if (!hasTrack())
        return;
    const int clamped = std::clamp(seconds, 0, qMax(1, m_currentTrack.durationSec));
    m_positionMs = clamped * 1000;
    if (!m_simulated)
        ensurePlayer()->seek(clamped * 1000);
    emitPositionChanged();
}

void PlayerController::setVolume(int volume)
{
    m_volume = std::clamp(volume, 0, 100);
    if (m_volume > 0)
        m_muted = false;
    if (m_player)
        m_player->setVolume(effectiveVolume());
    // Persist debounced: slider drags fire this per step, and writing
    // QSettings twice per step churns the registry/settings sync on
    // the UI thread mid-drag. The audible change above is immediate.
    m_volumeSaveTimer.start();
    emit volumeChanged(m_volume, m_muted);
}

void PlayerController::toggleMute()
{
    m_muted = !m_muted;
    if (m_player)
        m_player->setVolume(effectiveVolume());
    QSettings().setValue(QStringLiteral("moodify/muted"), m_muted);
    emit volumeChanged(m_volume, m_muted);
}

void PlayerController::toggleShuffle()
{
    m_shuffle = !m_shuffle;
    qInfo() << "Shuffle toggled:" << m_shuffle;
    emit statusChanged(m_shuffle ? tr("Shuffle on") : tr("Shuffle off"));
    QSettings().setValue(QStringLiteral("moodify/shuffle"), m_shuffle);
    if (m_shuffle)
        m_playback.rebuildShuffleBag();
    else
        m_playback.clearShuffleBag();
    emit shuffleChanged(m_shuffle);
}

void PlayerController::cycleRepeat()
{
    // First click loops the current song infinitely; second click loops the
    // whole queue; third click turns repeat off.
    m_repeat = cycleRepeatMode(m_repeat);
    qInfo() << "Repeat mode:" << int(m_repeat);
    emit statusChanged(m_repeat == RepeatOne ? tr("Looping this song")
                                              : m_repeat == RepeatAll ? tr("Looping queue")
                                                                      : tr("Repeat off"));
    QSettings().setValue(QStringLiteral("moodify/repeat"), int(m_repeat));
    emit repeatChanged(int(m_repeat));
}

void PlayerController::toggleLike(const Track &track)
{
    // Persists to the Moodify-local liked store; its libraryChanged signal
    // refreshes m_liked and re-emits likedSongsChanged (see constructor).
    const bool liked = !isLiked(track);
    LocalLibrary::instance()->setLiked(track, liked);
    // Mirror to Spotify Liked Songs when the track came from Spotify
    // (raw 22-char base62 id) and an account is connected.
    if (track.source == TrackSource::Spotify && track.id.size() == 22
        && Backend::instance()->spotify()
        && Backend::instance()->spotify()->isAuthenticated()) {
        Backend::instance()->spotify()->setTracksSaved({track.id}, liked);
    }
}

void PlayerController::toggleLikeCurrent()
{
    if (hasTrack())
        toggleLike(m_currentTrack);
}

void PlayerController::addToQueue(const Track &track)
{
    m_playback.queue().append(track);
    if (m_shuffle)
        m_playback.rebuildShuffleBag();
    emit queueChanged();
    if (hasTrack())
        schedulePrefetch();
}

void PlayerController::removeFromQueue(int index)
{
    Track removed;
    if (!m_playback.removeAt(index, &removed))
        return;

    qInfo() << "Removed from queue" << removed.title << "by" << removed.artist
            << "at queue index" << index;
    emit queueChanged();
    schedulePrefetch();
}

void PlayerController::moveInQueue(int from, int to)
{
    if (!m_playback.moveItem(from, to))
        return;
    emit queueChanged();
    schedulePrefetch();
}

void PlayerController::setQueue(const QVector<Track> &tracks)
{
    m_playback.setQueue(tracks, m_currentTrack, m_shuffle);
    emit queueChanged();
    if (hasTrack())
        schedulePrefetch();
}

void PlayerController::addToPlaylist(const QString &name, const Track &track)
{
    QVector<Track> &tracks = m_userPlaylists[name];
    for (const Track &existing : tracks) {
        if (existing == track)
            return;
    }
    tracks.append(track);
}

void PlayerController::tick()
{
    if (!m_playing || !hasTrack() || !m_simulated)
        return;

    const int durationMs = qMax(1, m_currentTrack.durationSec) * 1000;
    if (m_currentTrack.durationSec <= 0)
        return;
    m_positionMs += m_timer.interval();
    maybeStartEarlyAutomix();

    if (m_positionMs >= durationMs) {
        qInfo() << "Demo clock finished" << m_currentTrack.title;
        if (m_repeat == RepeatOne) {
            scrobbleFinalized(true, 1.0);
            if (m_stats) {
                m_stats->finalizeCurrent(true, 1.0);
                m_stats->recordStart(m_currentTrack);
                m_currentStartedAtMs = QDateTime::currentMSecsSinceEpoch();
            }
            m_positionMs = 0;
            emitPositionChanged();
            return;
        }
        m_currentEndedNaturally = true;
        if (m_playback.currentIndex() + 1 < m_playback.queue().size() || m_repeat == RepeatAll || m_shuffle) {
            next();
            return;
        }
        m_positionMs = durationMs;
        emitPositionChanged();
        if (m_autoplayPending)
            return;
        maybeAutoplayNext();
        return;
    }

    emitPositionChanged();
}

void PlayerController::stopAtQueueEnd()
{
    m_playing = false;
    m_timer.stop();
    if (m_player)
        m_player->stop();
    m_simulated = true;
    m_resolveDeferred = true;
    m_positionMs = 0;
    emitPositionChanged();
    m_videoActive = false;
    emit videoModeChanged(false);
    emit playbackStateChanged(false);
    if (m_player)
        m_player->setPowerThrottlingExempt(false);
}



} // namespace moodify

