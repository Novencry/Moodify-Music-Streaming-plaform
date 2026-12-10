#include "PlayerController.h"
#include "PlayerController_p.h"

#include "TrackRegistry.h"
#include "YtDlp.h"

#include <QDebug>
#include <QFile>
#include <QSettings>

namespace moodify {
namespace {

// Prefetch only the next few tracks: 15 deep (the old value) meant up
// to 15 search+download yt-dlp launches competing with playback.
constexpr int kPrefetchCount = 3;

bool hasCachedAudio(const Track &track)
{
    return !track.localFile.isEmpty() && QFile::exists(track.localFile);
}

Track prefetchRequest(const Track &track)
{
    Track request = track;
    if (!detail::isStreamUrl(request.localFile))
        request.localFile.clear();
    if (request.id.isEmpty())
        request.source = TrackSource::Spotify;
    return request;
}

} // namespace

using detail::sameSong;
void PlayerController::schedulePrefetch()
{
    // Offline-only mode must not prefetch (download) ahead either.
    if (QSettings().value(QStringLiteral("moodify/offlineOnly"), false).toBool())
        return;
    if (!hasTrack() || m_playback.queue().isEmpty())
        return;

    const int queueSize = m_playback.queue().size();
    QSet<QString> seen;
    seen.insert(trackKey(m_currentTrack));



    const QVector<int> upcoming =
        m_playback.upcomingIndices(m_shuffle, m_repeat == RepeatAll, kPrefetchCount);

    QVector<Track> candidates;
    for (int i = 0; i < qMin(kPrefetchCount, int(upcoming.size())); ++i) {
        const int index = upcoming.at(i);
        if (index < 0 || index >= queueSize)
            continue;

        const Track &candidate = m_playback.queue().at(index);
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
        for (const Track &entry : m_playback.queue()) {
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

void PlayerController::cachePrefetchedTrack(const Track &request, const Track &track,
                                            const QString &filePath)
{
    const QString requestKey = trackKey(request);
    for (Track &queued : m_playback.queue()) {
        if (trackKey(queued) != requestKey)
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

    if (hasTrack() && trackKey(m_currentTrack) == requestKey) {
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
    const Track request = m_prefetchCurrent;
    const QString requestKey = trackKey(request);
    const bool isCurrent = hasTrack() && trackKey(m_currentTrack) == requestKey;
    m_prefetchActive = false;
    m_prefetchCurrent = Track();
    m_prefetchFailedKeys.remove(requestKey);

    cachePrefetchedTrack(request, track, filePath);
    qInfo() << "Prefetched (cached)" << track.title << "->" << filePath;

    if (isCurrent) {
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
    const Track request = m_prefetchCurrent;
    const QString requestKey = trackKey(request);
    qWarning() << "Prefetch failed for" << track.title << ":" << error.simplified();

    m_prefetchActive = false;
    m_prefetchCurrent = Track();
    if (m_prefetchFailedKeys.size() > 1000)
        m_prefetchFailedKeys.clear();
    m_prefetchFailedKeys.insert(requestKey);

    const bool wasWaitingForCurrent = hasTrack() && trackKey(m_currentTrack) == requestKey
                                      && (m_waitingForPrefetchedCurrent || m_playing);
    m_waitingForPrefetchedCurrent = false;

    if (wasWaitingForCurrent && m_playing) {


        beginResolve();
        schedulePrefetch();
        return;
    }

    schedulePrefetch();
}

}
