#pragma once

#include "Track.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace moodify {

// Everything needed to reopen Moodify exactly where playback left
// off: the queue (in playback order), which entry was current, and
// the position within it. Persisted to "playback-session.json" in
// the app-data directory (same pattern as PlayHistoryStore).
//
// Unlike play history, tracks keep their localFile: a downloaded
// cache file or an imported local file must still resolve instantly
// after relaunch. PlayerController clears paths that no longer exist
// at restore time so stale entries fall back to yt-dlp resolution.
struct PlaybackSession {
    QVector<Track> queue;
    int currentIndex = -1;
    int positionMs = 0;
};

QString defaultPlaybackSessionPath();

// Pure (de)serialization — unit-testable without the player.
// Parsing is tolerant: entries with an empty title are skipped (the
// current index is remapped), the queue is capped, and any missing
// or malformed field falls back to a safe default.
QByteArray serializePlaybackSession(const PlaybackSession &session);
bool parsePlaybackSession(const QByteArray &json, PlaybackSession &session);

bool loadPlaybackSessionFile(const QString &path, PlaybackSession &session);
bool savePlaybackSessionFile(const QString &path, const PlaybackSession &session);

} // namespace moodify
