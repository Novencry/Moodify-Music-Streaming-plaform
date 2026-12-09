#include "PlayerController.h"
#include "PlayerController_p.h"

#include "TrackRegistry.h"
#include "YtDlp.h"

#include <QDebug>
#include <QFile>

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
    request.localFile.clear();
    if (request.id.isEmpty())
        request.source = TrackSource::Spotify;
    return request;
}

} // namespace

using detail::sameSong;
void PlayerController::schedulePrefetch()
{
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

void PlayerController::cachePrefetchedTrack(const Track &track, const QString &filePath)
{
    for (Track &queued : m_playback.queue()) {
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

}
