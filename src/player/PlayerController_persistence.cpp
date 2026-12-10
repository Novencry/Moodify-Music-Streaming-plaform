#include "PlayerController.h"
#include "PlayerController_p.h"

#include "PlayHistoryStore.h"
#include "PlaybackSessionStore.h"

#include <QDebug>
#include <QFile>
#include <QThreadPool>

namespace moodify {

using detail::isStreamUrl;

void PlayerController::loadPlayHistory()
{
    loadPlayHistoryFile(defaultPlayHistoryPath(), m_playHistory);
    qInfo() << "Loaded play history:" << m_playHistory.size() << "tracks";
}

void PlayerController::savePlayHistory() const
{
    savePlayHistoryFile(defaultPlayHistoryPath(), m_playHistory);
}

void PlayerController::saveSession() const
{
    // Runs at least every 2 s during playback (position ticks):
    // serialize + write off the GUI thread so a large queue's JSON
    // can never hitch audio/UI. Snapshot is taken here; the worker
    // only touches its own copy.
    PlaybackSession session;
    session.queue = m_playback.queue();
    // Streamed YouTube URLs expire within hours: never persist them.
    // Clearing the path makes the restore re-resolve the track (the
    // opportunistic cache fill usually has the file by then anyway).
    for (Track &track : session.queue) {
        if (track.localFile.contains(QStringLiteral("googlevideo.com")))
            track.localFile.clear();
    }
    session.currentIndex = m_playback.currentIndex();
    session.positionMs = m_positionMs;
    const QString path = defaultPlaybackSessionPath();
    QThreadPool::globalInstance()->start([session, path] {
        savePlaybackSessionFile(path, session);
    });
}

bool PlayerController::restoreSession()
{
    PlaybackSession session;
    if (!loadPlaybackSessionFile(defaultPlaybackSessionPath(), session))
        return false;
    if (session.queue.isEmpty() || session.currentIndex < 0
        || session.currentIndex >= session.queue.size())
        return false;

    QVector<Track> tracks = session.queue;
    for (Track &track : tracks) {
        // A vanished cache/local path must not wedge resume: clear it
        // so playback re-resolves through yt-dlp instead. Remote URLs
        // (Jamendo streams) are kept as-is.
        if (!track.localFile.isEmpty()
            && !track.localFile.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
            && !track.localFile.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)
            && !QFile::exists(track.localFile))
            track.localFile.clear();
        // Expiring stream URLs from a previous session must re-resolve.
        if (track.localFile.contains(QStringLiteral("googlevideo.com")))
            track.localFile.clear();
    }

    m_playback.queue() = tracks;
    m_playback.setCurrentIndex(session.currentIndex);
    if (m_shuffle)
        m_playback.rebuildShuffleBag();

    // Paused load: emits track/position/state, stops the player,
    // records the restored track as the latest history entry (it was
    // the last thing played). Position is applied afterwards because
    // loadCurrent resets it (and m_pendingSeekMs, which startAudio /
    // onAudioReady consume on the first play press).
    loadCurrent(false);

    int positionMs = session.positionMs;
    const int durationMs = m_currentTrack.durationSec * 1000;
    if (positionMs < 0 || (durationMs > 0 && positionMs >= durationMs))
        positionMs = 0; // quit at/after the end: restart this track
    m_positionMs = positionMs;
    m_pendingSeekMs = positionMs;
    m_restorePendingResume = true;

    emit queueChanged();
    emitPositionChanged();

    // Warm the resolver so pressing play is instant; with m_playing
    // false the ready callback only stores the file, never starts it.
    if (m_currentTrack.localFile.isEmpty()) {
        resolveAudio();
        m_resolveDeferred = false;
    }

    qInfo() << "Restored playback session:" << tracks.size() << "queued track(s),"
            << "current at" << positionMs << "ms";
    return true;
}

void PlayerController::recordPlayHistory(const Track &track)
{
    if (track.title.trimmed().isEmpty())
        return;
    const QString key = trackKey(track).toLower();
    m_playHistory.removeIf(
        [&key](const Track &entry) { return trackKey(entry).toLower() == key; });
    Track entry = track;
    if (!isStreamUrl(entry.localFile))
        entry.localFile.clear();
    m_playHistory.prepend(entry);
    while (m_playHistory.size() > 60)
        m_playHistory.removeLast();
    m_historySaveTimer.start(); // debounced; flushed at quit via aboutToQuit
    emit playHistoryChanged(m_playHistory);
}

}
