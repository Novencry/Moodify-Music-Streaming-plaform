#include "PlayerController.h"

#include "ArtworkCache.h"
#include "Backend.h"
#include "ListeningStats.h"
#include "LocalLibrary.h"
#include "MetadataClient.h"
#include "Theme.h"
#include "TrackRegistry.h"

#include "Player.h"
#include "YtDlp.h"

#include <QCoreApplication>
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

#include <algorithm>
#include <cmath>



namespace moodify {
namespace {


// Prefetch only the next few tracks: 15 deep (the old value) meant up
// to 15 search+download yt-dlp launches competing with playback.
constexpr int kPrefetchCount = 3;

QString playHistoryFilePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/play-history.json");
}

bool hasCachedAudio(const Track &track)
{
    return !track.localFile.isEmpty() && QFile::exists(track.localFile);
}




bool sameSong(const Track &a, const Track &b)
{
    if (a.artist != b.artist)
        return false;
    return a.title == b.title || b.title.startsWith(a.title + QStringLiteral(" ("));
}


Track prefetchRequest(const Track &track)
{
    Track request = track;
    request.localFile.clear();
    if (request.id.isEmpty())
        request.source = TrackSource::Spotify;
    return request;
}

}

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
        m_volume = 40;
        settings.setValue(QStringLiteral("moodify/volume"), m_volume);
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

    m_player = Backend::instance()->player();
    m_resolver = new YtDlp(this);
    connect(m_resolver, &YtDlp::audioReady, this, &PlayerController::onAudioReady);
    connect(m_resolver, &YtDlp::audioFailed, this, &PlayerController::onAudioFailed);
    connect(m_resolver, &YtDlp::audioProgress, this, [this](const QString &status) {
        emit statusChanged(status);
    });



    m_autoplaySearcher = new YtDlp(this);
    connect(m_autoplaySearcher, &YtDlp::searchFinished, this,
            &PlayerController::onAutoplaySearchFinished);
    connect(m_autoplaySearcher, &YtDlp::searchFailed, this,
            &PlayerController::onAutoplaySearchFailed);




    m_prefetcher = new YtDlp(this);
    connect(m_prefetcher, &YtDlp::audioReady, this, &PlayerController::onPrefetchAudioReady);
    connect(m_prefetcher, &YtDlp::audioFailed, this, &PlayerController::onPrefetchAudioFailed);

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
                if (m_currentIndex >= 0 && m_currentIndex < m_queue.size())
                    m_queue[m_currentIndex] = m_currentTrack;
            });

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
    });
    connect(m_player, &Player::durationChanged, this, [this](qint64 ms) {
        if (m_simulated || ms < 1000)
            return;
        m_currentTrack.durationSec = int(ms / 1000);
        if (m_currentIndex >= 0 && m_currentIndex < m_queue.size())
            m_queue[m_currentIndex].durationSec = m_currentTrack.durationSec;
        qInfo() << "Duration" << m_currentTrack.durationSec << m_currentTrack.title;
        emitPositionChanged();
    });
    connect(m_player, &Player::stateChanged, this, [this](QMediaPlayer::PlaybackState state) {
        if (m_simulated)
            return;
        m_playing = state == QMediaPlayer::PlayingState;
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
                if (m_stats) {
                    m_stats->finalizeCurrent(true, 1.0);
                    m_stats->recordStart(m_currentTrack);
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
    connect(m_player, &Player::errorOccurred, this, [this](const QString &error) {
        if (m_simulated)
            return;
        qWarning() << "Player error:" << error;
        m_simulated = true;
        if (m_playing)
            m_timer.start();
        emit statusChanged(error);
    });
    m_player->setVolume(effectiveVolume());
}

bool PlayerController::autoplayEnabled() const
{

    return QSettings().value(QStringLiteral("moodify/settings/autoplay"), true).toBool();
}

int PlayerController::effectiveVolume() const
{


    const double normalized = m_volume / 100.0;
    return int(std::lround(70.0 * std::pow(normalized, 1.25)));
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

void PlayerController::playTrack(const Track &track, const QVector<Track> &context)
{
    if (!context.isEmpty())
        m_queue = context;

    int index = -1;
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue.at(i) == track) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        m_queue.append(track);
        index = m_queue.size() - 1;
    }
    qInfo() << "Play track" << track.title << "index" << index;
    m_currentIndex = index;


    m_navigationHistory.clear();
    if (m_shuffle)
        rebuildShuffleBag();
    else
        m_shuffleBag.clear();
    TrackRegistry::instance()->remember(m_queue);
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

void PlayerController::loadCurrent(bool autoplay)
{
    if (m_currentIndex < 0 || m_currentIndex >= m_queue.size())
        return;

    if (m_stats) {
        const double fraction = m_currentTrack.durationSec > 0
            ? double(m_positionMs) / (double(m_currentTrack.durationSec) * 1000.0)
            : 0.0;
        m_stats->finalizeCurrent(m_currentEndedNaturally, fraction);
    }
    m_currentEndedNaturally = false;
    m_pendingSeekMs = 0;
    m_pendingSeekAttempts = 0;

    m_currentTrack = m_queue.at(m_currentIndex);
    ensureDisplayData(m_currentTrack);
    m_queue[m_currentIndex] = m_currentTrack;
    m_waitingForPrefetchedCurrent = false;

    const QString key = trackKey(m_currentTrack);
    if (m_recentKeys.isEmpty() || m_recentKeys.last() != key)
        m_recentKeys.append(key);
    while (m_recentKeys.size() > 60)
        m_recentKeys.removeFirst();
    recordPlayHistory(m_currentTrack);
    if (autoplay && m_stats)
        m_stats->recordStart(m_currentTrack);
    emit videoModeChanged(false);


    if (m_currentTrack.genre.trimmed().isEmpty())
        Backend::instance()->metadata()->fetch(m_currentTrack);

    ArtworkCache::instance()->requestArtwork(m_currentTrack);
    Theme::applyTrackTheme(m_currentTrack);
    m_positionMs = 0;
    m_playing = autoplay;
    m_simulated = true;

    emit trackChanged(m_currentTrack);
    emitPositionChanged();
    emit playbackStateChanged(m_playing);
    // Keep the process unthrottled while this track is (meant to be)
    // playing, including the simulated-clock path below where Player
    // itself reports Stopped: a throttled background process freezes
    // the 250ms tick and Repeat-All/Autoplay never advance.
    m_player->setPowerThrottlingExempt(m_playing);

    if (autoplay) {
        beginResolve();
    } else {
        m_player->stop();
        m_timer.stop();
    }
}

void PlayerController::loadPlayHistory()
{
    m_playHistory.clear();
    QFile file(playHistoryFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonArray items =
        QJsonDocument::fromJson(file.readAll()).array();
    for (const QJsonValue &value : items) {
        const QJsonObject object = value.toObject();
        Track track;
        track.source = static_cast<TrackSource>(object.value(QStringLiteral("source")).toInt());
        track.id = object.value(QStringLiteral("id")).toString();
        track.title = object.value(QStringLiteral("title")).toString();
        track.artist = object.value(QStringLiteral("artist")).toString();
        track.album = object.value(QStringLiteral("album")).toString();
        track.albumId = object.value(QStringLiteral("albumId")).toString();
        track.year = object.value(QStringLiteral("year")).toInt();
        track.genre = object.value(QStringLiteral("genre")).toString();
        track.durationSec = object.value(QStringLiteral("durationSec")).toInt();
        track.artworkUrl = object.value(QStringLiteral("artworkUrl")).toString();
        track.coverKey = object.value(QStringLiteral("coverKey")).toString();
        track.explicitFlag = object.value(QStringLiteral("explicit")).toBool();
        if (track.title.trimmed().isEmpty())
            continue;
        ensureDisplayData(track);
        m_playHistory.append(track);
        if (m_playHistory.size() >= 60)
            break;
    }
    qInfo() << "Loaded play history:" << m_playHistory.size() << "tracks";
}

void PlayerController::savePlayHistory() const
{
    QJsonArray items;
    for (const Track &track : std::as_const(m_playHistory)) {
        QJsonObject object;
        object.insert(QStringLiteral("source"), int(track.source));
        object.insert(QStringLiteral("id"), track.id);
        object.insert(QStringLiteral("title"), track.title);
        object.insert(QStringLiteral("artist"), track.artist);
        object.insert(QStringLiteral("album"), track.album);
        object.insert(QStringLiteral("albumId"), track.albumId);
        object.insert(QStringLiteral("year"), track.year);
        object.insert(QStringLiteral("genre"), track.genre);
        object.insert(QStringLiteral("durationSec"), track.durationSec);
        object.insert(QStringLiteral("artworkUrl"), track.artworkUrl);
        object.insert(QStringLiteral("coverKey"), track.coverKey);
        object.insert(QStringLiteral("explicit"), track.explicitFlag);
        items.append(object);
    }

    const QString path = playHistoryFilePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    // QSaveFile writes to a temp file and atomically replaces the
    // target on commit, so a crash mid-write can't corrupt history.
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write(QJsonDocument(items).toJson());
    file.commit();
}

void PlayerController::recordPlayHistory(const Track &track)
{
    if (track.title.trimmed().isEmpty())
        return;
    const QString key = trackKey(track).toLower();
    m_playHistory.removeIf(
        [&key](const Track &entry) { return trackKey(entry).toLower() == key; });
    Track entry = track;
    entry.localFile.clear();
    m_playHistory.prepend(entry);
    while (m_playHistory.size() > 60)
        m_playHistory.removeLast();
    m_historySaveTimer.start(); // debounced; flushed at quit via aboutToQuit
    emit playHistoryChanged(m_playHistory);
}

void PlayerController::beginResolve()
{
    if (m_currentTrack.localFile.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
        || m_currentTrack.localFile.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
        startAudio(m_currentTrack.localFile);
        return;
    }

    const TrackVariant variant = trackVariantOf(m_currentTrack);
    const bool wantsVideo = variant == TrackVariant::MusicVideo
        || variant == TrackVariant::LyricVideo;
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
    m_resolver->fetchAudio(request);
}

void PlayerController::startAudio(const QString &path)
{
    qInfo() << "Starting audio" << path;
    m_simulated = false;
    m_timer.stop();
    m_player->playFile(path);
    if (m_pendingSeekMs > 0)
        m_player->seek(m_pendingSeekMs);
    m_playing = true;
    emit statusChanged(QString());
    emit playbackStateChanged(true);
    schedulePrefetch();
}

void PlayerController::startVideo(const QString &path)
{
    qInfo() << "Starting music video" << path;
    m_simulated = false;
    m_timer.stop();
    emit videoModeChanged(true);
    m_player->playFileVideo(path);
    if (m_pendingSeekMs > 0)
        m_player->seek(m_pendingSeekMs);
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
    emit videoModeChanged(false);
    resolveAudio();
}

void PlayerController::storeResolvedFile(const QString &filePath)
{
    m_currentTrack.localFile = filePath;
    if (m_currentIndex >= 0 && m_currentIndex < m_queue.size())
        m_queue[m_currentIndex] = m_currentTrack;
}

void PlayerController::onAudioReady(const Track &track, const QString &filePath)
{
    if (!sameSong(m_currentTrack, track))
        return;

    qInfo() << "Audio ready" << filePath;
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

void PlayerController::onAudioFailed(const Track &track, const QString &error)
{
    if (!sameSong(m_currentTrack, track))
        return;

    qWarning() << "Audio failed:" << error.simplified();
    m_simulated = true;
    if (m_playing) {
        m_timer.start();

        schedulePrefetch();
    }
    emit statusChanged(error.simplified());
}

void PlayerController::togglePlay()
{
    if (!hasTrack()) {
        if (m_queue.isEmpty())
            return;
        m_currentIndex = 0;
        loadCurrent(true);
        return;
    }

    if (!m_simulated) {
        m_player->togglePause();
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
    m_player->setPowerThrottlingExempt(m_playing);
}

void PlayerController::rebuildShuffleBag()
{
    m_shuffleBag.clear();
    if (m_queue.size() <= 1)
        return;

    QVector<int> bag;
    for (int i = 0; i < m_queue.size(); ++i) {
        if (i != m_currentIndex)
            bag.append(i);
    }

    for (int i = bag.size() - 1; i > 0; --i) {
        const int j = QRandomGenerator::global()->bounded(i + 1);
        std::swap(bag[i], bag[j]);
    }


    const auto artistAt = [this](int index) {
        return m_queue.at(index).artist.simplified().toLower();
    };
    for (int i = 0; i < bag.size(); ++i) {
        const QString previous =
            i == 0 ? artistAt(m_currentIndex) : artistAt(bag.at(i - 1));
        if (previous.isEmpty() || artistAt(bag.at(i)) != previous)
            continue;
        for (int j = i + 1; j < bag.size(); ++j) {
            if (artistAt(bag.at(j)) != previous) {
                std::swap(bag[i], bag[j]);
                break;
            }
        }
    }
    m_shuffleBag = bag;
}

int PlayerController::pickNextIndex()
{
    if (m_queue.isEmpty())
        return -1;
    if (m_queue.size() == 1)
        return m_repeat == RepeatAll ? m_currentIndex : -1;

    if (m_shuffle) {
        while (!m_shuffleBag.isEmpty()) {
            const int index = m_shuffleBag.takeFirst();
            if (index >= 0 && index < m_queue.size() && index != m_currentIndex)
                return index;
        }
        if (m_repeat == RepeatAll) {

            rebuildShuffleBag();
            if (!m_shuffleBag.isEmpty())
                return m_shuffleBag.takeFirst();
        }
        return -1;
    }

    int index = m_currentIndex + 1;
    if (index >= m_queue.size()) {
        if (m_repeat == RepeatAll)
            index = 0;
        else
            return -1;
    }
    return index;
}

void PlayerController::advanceToIndex(int index)
{
    if (index < 0 || index >= m_queue.size())
        return;
    if (index != m_currentIndex && m_currentIndex >= 0) {
        m_navigationHistory.append(m_currentIndex);
        while (m_navigationHistory.size() > 200)
            m_navigationHistory.removeFirst();
    }
    m_currentIndex = index;
    loadCurrent(true);
}

void PlayerController::next()
{
    if (m_queue.isEmpty())
        return;
    const int index = pickNextIndex();
    if (index < 0) {
        qInfo() << "Transport next: queue exhausted (repeat" << int(m_repeat)
                << "shuffle" << m_shuffle << ")";
        maybeAutoplayNext();
        return;
    }
    qInfo() << "Transport next -> index" << index << "of" << m_queue.size()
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


    while (!m_navigationHistory.isEmpty()) {
        const int index = m_navigationHistory.takeLast();
        if (index >= 0 && index < m_queue.size() && index != m_currentIndex) {
            qInfo() << "Transport previous (history) -> index" << index;
            m_currentIndex = index;
            loadCurrent(m_playing);
            return;
        }
    }
    int previousIndex = m_currentIndex - 1;
    if (previousIndex < 0) {
        if (m_repeat == RepeatAll)
            previousIndex = m_queue.size() - 1;
        else {
            seekTo(0);
            return;
        }
    }
    m_currentIndex = previousIndex;
    loadCurrent(m_playing);
}

void PlayerController::seekTo(int seconds)
{
    if (!hasTrack())
        return;
    const int clamped = std::clamp(seconds, 0, qMax(1, m_currentTrack.durationSec));
    m_positionMs = clamped * 1000;
    if (!m_simulated)
        m_player->seek(clamped * 1000);
    emitPositionChanged();
}

void PlayerController::setVolume(int volume)
{
    m_volume = std::clamp(volume, 0, 100);
    if (m_volume > 0)
        m_muted = false;
    m_player->setVolume(m_muted ? 0 : effectiveVolume());
    // Persist debounced: slider drags fire this per step, and writing
    // QSettings twice per step churns the registry/settings sync on
    // the UI thread mid-drag. The audible change above is immediate.
    m_volumeSaveTimer.start();
    emit volumeChanged(m_volume, m_muted);
}

void PlayerController::toggleMute()
{
    m_muted = !m_muted;
    m_player->setVolume(m_muted ? 0 : effectiveVolume());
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
        rebuildShuffleBag();
    else
        m_shuffleBag.clear();
    emit shuffleChanged(m_shuffle);
}

void PlayerController::cycleRepeat()
{
    // First click loops the current song infinitely; second click loops the
    // whole queue; third click turns repeat off.
    m_repeat = m_repeat == RepeatOff ? RepeatOne
               : m_repeat == RepeatOne ? RepeatAll
                                       : RepeatOff;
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
    LocalLibrary::instance()->setLiked(track, !isLiked(track));
}

void PlayerController::toggleLikeCurrent()
{
    if (hasTrack())
        toggleLike(m_currentTrack);
}

void PlayerController::addToQueue(const Track &track)
{
    m_queue.append(track);
    if (m_shuffle)
        rebuildShuffleBag();
    emit queueChanged();
    if (hasTrack())
        schedulePrefetch();
}

void PlayerController::removeFromQueue(int index)
{
    if (index < 0 || index >= m_queue.size() || index == m_currentIndex)
        return;

    const Track removed = m_queue.takeAt(index);
    if (index < m_currentIndex)
        --m_currentIndex;

    const auto remap = [index](QVector<int> &indices) {
        for (int &entry : indices) {
            if (entry > index)
                --entry;
        }
        indices.removeAll(index);
    };
    remap(m_shuffleBag);
    remap(m_navigationHistory);
    qInfo() << "Removed from queue" << removed.title << "by" << removed.artist
            << "at queue index" << index;
    emit queueChanged();
    schedulePrefetch();
}

void PlayerController::setQueue(const QVector<Track> &tracks)
{
    const Track current = m_currentTrack;
    m_queue = tracks;
    if (hasTrack()) {
        int index = -1;
        for (int i = 0; i < m_queue.size(); ++i) {
            if (m_queue.at(i) == current) {
                index = i;
                break;
            }
        }
        if (index < 0) {
            m_queue.prepend(current);
            index = 0;
        }
        m_currentIndex = index;
    }


    m_navigationHistory.clear();
    if (m_shuffle)
        rebuildShuffleBag();
    else
        m_shuffleBag.clear();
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

    if (m_positionMs >= durationMs) {
        qInfo() << "Demo clock finished" << m_currentTrack.title;
        if (m_repeat == RepeatOne) {
            if (m_stats) {
                m_stats->finalizeCurrent(true, 1.0);
                m_stats->recordStart(m_currentTrack);
            }
            m_positionMs = 0;
            emitPositionChanged();
            return;
        }
        m_currentEndedNaturally = true;
        if (m_currentIndex + 1 < m_queue.size() || m_repeat == RepeatAll || m_shuffle) {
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
    m_player->stop();
    m_simulated = true;
    emit videoModeChanged(false);
    emit playbackStateChanged(false);
    m_player->setPowerThrottlingExempt(false);
}

void PlayerController::maybeAutoplayNext()
{
    if (!hasTrack() || !autoplayEnabled()) {
        stopAtQueueEnd();
        return;
    }
    if (m_autoplayPending)
        return;

    startAutoplaySearch();
}

void PlayerController::startAutoplaySearch()
{
    m_autoplaySeed = m_currentTrack;

    const QString genre = m_autoplaySeed.genre.trimmed();
    const QString artist = m_autoplaySeed.artist.trimmed();

    QStringList queries;
    const auto addQuery = [&queries](const QString &query) {
        const QString cleaned = query.simplified();
        if (!cleaned.isEmpty() && !queries.contains(cleaned))
            queries.append(cleaned);
    };

    if (!genre.isEmpty()) {
        addQuery(QStringLiteral("%1 songs").arg(genre));
        if (!artist.isEmpty())
            addQuery(QStringLiteral("%1 %2 songs").arg(artist, genre));
    }
    if (!artist.isEmpty()) {
        addQuery(QStringLiteral("%1 top songs").arg(artist));
        addQuery(QStringLiteral("%1 songs").arg(artist));
    }
    if (queries.isEmpty())
        addQuery(QStringLiteral("%1 songs").arg(m_autoplaySeed.title));

    m_autoplayQueries = queries;
    m_autoplayQueryIndex = 0;
    m_autoplayPending = true;

    const QString basis = !genre.isEmpty() ? genre
                        : !artist.isEmpty() ? artist
                                            : m_autoplaySeed.title;
    qInfo() << "Autoplay: queue ended after" << m_autoplaySeed.title
            << "- searching for more" << basis << "songs";
    emit statusChanged(tr("Autoplay: finding more %1 songs…").arg(basis));
    m_autoplaySearcher->search(m_autoplayQueries.first(), 15);
}

void PlayerController::onAutoplaySearchFinished(const QVector<Track> &tracks)
{
    if (!m_autoplayPending || !hasTrack())
        return;



    if (trackKey(m_currentTrack) != trackKey(m_autoplaySeed)) {
        m_autoplayPending = false;
        return;
    }

    QSet<QString> queuedKeys;
    for (const Track &queued : m_queue)
        queuedKeys.insert(trackKey(queued));
    const QSet<QString> recentKeys(m_recentKeys.begin(), m_recentKeys.end());




    struct ScoredCandidate {
        Track track;
        int score = 0;
    };
    const auto norm = [](const QString &text) {
        return text.simplified().toLower();
    };
    const QString seedArtist = norm(m_autoplaySeed.artist);
    const QString seedGenre = norm(m_autoplaySeed.genre);

    QVector<ScoredCandidate> pool;
    int rank = 0;
    for (const Track &source : tracks) {
        ++rank;
        Track candidate = source;
        if (candidate.title.trimmed().isEmpty())
            continue;
        const QString key = trackKey(candidate);
        if (key == trackKey(m_autoplaySeed) || queuedKeys.contains(key)
            || recentKeys.contains(key))
            continue;

        if (candidate.durationSec > 0
            && (candidate.durationSec < 60 || candidate.durationSec > 600))
            continue;
        ensureDisplayData(candidate);
        if (!m_autoplaySeed.genre.trimmed().isEmpty())
            candidate.genre = m_autoplaySeed.genre.trimmed();

        int score = qMax(0, 15 - rank);
        const QString candidateArtist = norm(candidate.artist);
        if (!seedArtist.isEmpty() && !candidateArtist.isEmpty()) {
            if (candidateArtist == seedArtist)
                score += 40;
            else if (candidateArtist.contains(seedArtist) || seedArtist.contains(candidateArtist))
                score += 25;
        }
        if (!seedGenre.isEmpty() && norm(candidate.genre) == seedGenre)
            score += 15;
        if (candidate.durationSec >= 150 && candidate.durationSec <= 300)
            score += 12;
        else if (candidate.durationSec >= 120 && candidate.durationSec <= 420)
            score += 6;
        if (candidate.explicitFlag == m_autoplaySeed.explicitFlag)
            score += 4;
        if (!candidate.album.isEmpty()
            && norm(candidate.album) == norm(m_autoplaySeed.album))
            score -= 15;
        pool.append({candidate, score});
    }

    // Listening-history bonus for the whole pool in two aggregate
    // queries (was two synchronous queries per candidate).
    if (m_stats && !pool.isEmpty()) {
        QVector<Track> poolTracks;
        poolTracks.reserve(pool.size());
        for (const ScoredCandidate &entry : pool)
            poolTracks.append(entry.track);
        const QVector<int> bonuses = m_stats->scoringBonuses(poolTracks);
        for (int i = 0; i < pool.size() && i < bonuses.size(); ++i)
            pool[i].score += bonuses.at(i);
    }

    QVector<Track> usable;
    QHash<QString, int> artistCounts;
    QString previousArtist = seedArtist;
    while (!pool.isEmpty() && usable.size() < 12) {
        int bestIndex = -1;
        int bestScore = -1000000;
        for (int i = 0; i < pool.size(); ++i) {
            int adjusted = pool.at(i).score;
            const QString artist = norm(pool.at(i).track.artist);
            if (!artist.isEmpty() && artist == previousArtist)
                adjusted -= 30;
            if (artistCounts.value(artist) >= 2)
                adjusted -= 20;
            if (adjusted > bestScore) {
                bestScore = adjusted;
                bestIndex = i;
            }
        }
        if (bestIndex < 0)
            break;
        const ScoredCandidate chosen = pool.takeAt(bestIndex);
        previousArtist = norm(chosen.track.artist);
        artistCounts[previousArtist] += 1;
        usable.append(chosen.track);
    }


    if (usable.size() >= 3 || m_autoplayQueryIndex + 1 >= m_autoplayQueries.size()) {
        finishAutoplay(usable);
        return;
    }

    ++m_autoplayQueryIndex;
    m_autoplaySearcher->search(m_autoplayQueries.at(m_autoplayQueryIndex), 15);
}

void PlayerController::onAutoplaySearchFailed(const QString &error)
{
    if (!m_autoplayPending)
        return;
    qWarning() << "Autoplay search failed:" << error.simplified();

    if (m_autoplayQueryIndex + 1 < m_autoplayQueries.size()) {
        ++m_autoplayQueryIndex;
        m_autoplaySearcher->search(m_autoplayQueries.at(m_autoplayQueryIndex), 15);
        return;
    }

    m_autoplayPending = false;
    stopAtQueueEnd();
}

void PlayerController::finishAutoplay(const QVector<Track> &tracks)
{
    m_autoplayPending = false;

    if (tracks.isEmpty() || !hasTrack()) {
        stopAtQueueEnd();
        return;
    }

    const int firstIndex = m_queue.size();
    m_queue.append(tracks);
    TrackRegistry::instance()->remember(tracks);
    emit queueChanged();

    qInfo() << "Autoplay: continuing with" << tracks.first().title << "by"
            << tracks.first().artist << "(" << tracks.size() << "songs queued)";
    emit statusChanged(tr("Autoplay: playing similar songs"));

    if (m_currentIndex >= 0)
        m_navigationHistory.append(m_currentIndex);
    m_currentIndex = firstIndex;
    if (m_shuffle)
        rebuildShuffleBag();
    loadCurrent(true);
}

void PlayerController::schedulePrefetch()
{
    if (!hasTrack() || m_queue.isEmpty())
        return;

    const int queueSize = m_queue.size();
    QSet<QString> seen;
    seen.insert(trackKey(m_currentTrack));



    QVector<int> upcoming;
    if (m_shuffle && !m_shuffleBag.isEmpty()) {
        upcoming = m_shuffleBag;
    } else {
        for (int offset = 1; offset < queueSize; ++offset) {
            int index = m_currentIndex + offset;
            if (index >= queueSize) {
                if (m_repeat != RepeatAll)
                    break;
                index %= queueSize;
            }
            upcoming.append(index);
        }
    }

    QVector<Track> candidates;
    for (int i = 0; i < qMin(kPrefetchCount, int(upcoming.size())); ++i) {
        const int index = upcoming.at(i);
        if (index < 0 || index >= queueSize)
            continue;

        const Track &candidate = m_queue.at(index);
        const QString key = trackKey(candidate);
        if (seen.contains(key))
            continue;
        seen.insert(key);

        if (hasCachedAudio(candidate) || m_prefetchFailedKeys.contains(key))
            continue;
        if (candidate.localFile.startsWith(QStringLiteral("http"), Qt::CaseInsensitive))
            continue;
        if (candidate.durationSec > 1200)
            continue;
        if (m_prefetchActive && key == trackKey(m_prefetchCurrent))
            continue;

        candidates.append(candidate);
    }

    m_prefetchQueue = candidates;
    if (!m_prefetchActive)
        startNextPrefetch();
}

void PlayerController::startNextPrefetch()
{
    if (m_prefetchActive)
        return;

    while (!m_prefetchQueue.isEmpty()) {
        const Track queued = m_prefetchQueue.takeFirst();



        Track candidate;
        bool found = false;
        for (const Track &entry : m_queue) {
            if (entry == queued) {
                candidate = entry;
                found = true;
                break;
            }
        }
        if (!found)
            continue;

        const QString key = trackKey(candidate);
        if (hasCachedAudio(candidate) || m_prefetchFailedKeys.contains(key)
            || candidate.durationSec > 1200)
            continue;

        m_prefetchCurrent = prefetchRequest(candidate);
        m_prefetchActive = true;
        qInfo() << "Prefetching upcoming song" << candidate.title << "by" << candidate.artist;
        m_prefetcher->fetchAudio(m_prefetchCurrent, true);
        return;
    }

    m_prefetchCurrent = Track();
    m_prefetchActive = false;
}

void PlayerController::cachePrefetchedTrack(const Track &track, const QString &filePath)
{
    for (Track &queued : m_queue) {
        if (!sameSong(queued, track))
            continue;
        queued.localFile = filePath;
        if (queued.id.isEmpty() && !track.id.isEmpty()) {
            queued.id = track.id;
            queued.source = track.source;
        }
        if (!track.title.isEmpty())
            queued.title = track.title;
        if (queued.artworkUrl.isEmpty() && !track.artworkUrl.isEmpty())
            queued.artworkUrl = track.artworkUrl;
    }

    if (hasTrack() && sameSong(m_currentTrack, track)) {
        if (m_currentTrack.id.isEmpty() && !track.id.isEmpty()) {
            m_currentTrack.id = track.id;
            m_currentTrack.source = track.source;
        }
        if (!track.title.isEmpty())
            m_currentTrack.title = track.title;
        if (m_currentTrack.artworkUrl.isEmpty() && !track.artworkUrl.isEmpty())
            m_currentTrack.artworkUrl = track.artworkUrl;
        m_currentTrack.localFile = filePath;
    }
}

void PlayerController::onPrefetchAudioReady(const Track &track, const QString &filePath)
{
    const QString key = trackKey(m_prefetchCurrent);
    m_prefetchActive = false;
    m_prefetchCurrent = Track();
    m_prefetchFailedKeys.remove(key.isEmpty() ? trackKey(track) : key);

    cachePrefetchedTrack(track, filePath);
    qInfo() << "Prefetched (cached)" << track.title << "->" << filePath;

    if (hasTrack() && sameSong(m_currentTrack, track)) {
        m_waitingForPrefetchedCurrent = false;
        storeResolvedFile(filePath);
        if (m_playing)
            startAudio(filePath);
        else
            emit statusChanged(tr("Ready to play \"%1\"").arg(m_currentTrack.title));
    }

    schedulePrefetch();
}

void PlayerController::onPrefetchAudioFailed(const Track &track, const QString &error)
{
    const QString failedKey = trackKey(m_prefetchCurrent);
    qWarning() << "Prefetch failed for" << track.title << ":" << error.simplified();

    m_prefetchActive = false;
    m_prefetchCurrent = Track();
    if (m_prefetchFailedKeys.size() > 1000)
        m_prefetchFailedKeys.clear();
    if (!failedKey.isEmpty())
        m_prefetchFailedKeys.insert(failedKey);
    else
        m_prefetchFailedKeys.insert(trackKey(track));

    const bool wasWaitingForCurrent = hasTrack() && sameSong(m_currentTrack, track)
                                      && (m_waitingForPrefetchedCurrent || m_playing);
    m_waitingForPrefetchedCurrent = false;

    if (wasWaitingForCurrent && m_playing) {


        beginResolve();
        schedulePrefetch();
        return;
    }

    schedulePrefetch();
}

} // namespace moodify

