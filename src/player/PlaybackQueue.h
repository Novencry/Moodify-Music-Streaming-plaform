#pragma once

#include "Track.h"

#include <QVector>

namespace moodify {

// Repeat modes. The integer values are persisted in QSettings
// ("moodify/repeat") and are part of the on-disk format — do not
// renumber. The button cycles Off -> One -> All -> Off (see
// cycleRepeatMode).
enum RepeatMode { RepeatOff = 0, RepeatAll = 1, RepeatOne = 2 };

inline RepeatMode cycleRepeatMode(RepeatMode mode)
{
    return mode == RepeatOff ? RepeatOne
           : mode == RepeatOne ? RepeatAll
                               : RepeatOff;
}

// Queue order, current position, the shuffle bag, and transport-history
// state — plus the pure index arithmetic for next/previous/prefetch
// lookahead. Extracted from PlayerController so this logic can be unit
// tested without Player, YtDlp, or any singleton: construct one, feed it
// tracks, assert on the indices it picks.
//
// PlayerController owns one by value and delegates its transport
// decisions here; it keeps owning audio resolution/playback, prefetch,
// autoplay, likes, and all persistence. This class holds no settings and
// performs no I/O. Shuffle/repeat *settings* stay with the caller and are
// passed in per call, which keeps the persisted values in one place.
class PlaybackQueue
{
public:
    const QVector<Track> &queue() const { return m_queue; }
    QVector<Track> &queue() { return m_queue; }
    bool isEmpty() const { return m_queue.isEmpty(); }
    int size() const { return m_queue.size(); }

    // Mirrors PlayerController::hasTrack(): a current index has been set.
    // (Callers that dereference must still bounds-check, as before.)
    bool hasCurrent() const { return m_currentIndex >= 0; }
    int currentIndex() const { return m_currentIndex; }
    void setCurrentIndex(int index) { m_currentIndex = index; }
    const Track *currentTrack() const
    {
        return (m_currentIndex >= 0 && m_currentIndex < m_queue.size())
            ? &m_queue.at(m_currentIndex)
            : nullptr;
    }

    const QVector<int> &shuffleBag() const { return m_shuffleBag; }
    const QVector<int> &navigationHistory() const { return m_navigationHistory; }

    int indexOfTrack(const Track &track) const;

    // PlayerController::playTrack setup: adopt `context` as the queue
    // when non-empty, then locate `track` in it (appending it when it is
    // not already present). Returns the track's index; the caller sets it
    // current. Does not touch navigation history. `contextIndex` names the
    // copy of a track that is in `context` more than once.
    int locateTrack(const Track &track, const QVector<Track> &context, int contextIndex = -1);

    // PlayerController::setQueue: replace the queue while keeping the
    // currently loaded track current. When nothing is loaded the queue is
    // simply replaced; when the current track is missing from the new
    // queue it is prepended so playback position is preserved. Indices in
    // the old queue are meaningless afterwards, so transport history is
    // dropped and the shuffle bag is rebuilt (`shuffle` on) or cleared.
    void setQueue(const QVector<Track> &tracks, const Track &currentTrack, bool shuffle);

    // Appends tracks (e.g. autoplay results) and returns the index of the
    // first appended track, or -1 when nothing was appended.
    int appendTracks(const QVector<Track> &tracks);

    // Inserts a track immediately after the current one ("Play next"):
    // index+1 when something is current, appended otherwise. Current
    // index, shuffle bag, and navigation history are remapped so they
    // keep pointing at the same tracks. Duplicates are allowed.
    // Returns the inserted index.
    int insertNext(const Track &track);

    // Removes the track at `index`, remapping the shuffle bag and
    // navigation history and shifting the current index down when the
    // removal precedes it. Refuses (returns false) for invalid indices
    // and for the currently playing track, which must never vanish from
    // under the player.
    bool removeAt(int index, Track *removed = nullptr);

    // Moves the track at `from` to position `to`, remapping the current
    // index, shuffle bag and navigation history so they keep pointing at
    // the same tracks. Returns false for invalid or identical indices.
    bool moveItem(int from, int to);

    // Records the current index in transport history (previous() walks
    // it), capped at the most recent 200 entries. Used when advancing to
    // a new track and when autoplay appends a continuation.
    void recordCurrentInNavigationHistory();
    void clearNavigationHistory() { m_navigationHistory.clear(); }

    // Move current to `index`, recording the previous position in
    // history. Returns false (and changes nothing) for invalid indices.
    bool advanceTo(int index);

    // Previous-track resolution: pops valid entries from navigation
    // history first, then falls back to current-1 (wrapping to the last
    // track under Repeat-All). Returns the index to play, or -1 when
    // there is nowhere to go (the caller restarts the current track).
    // Does not move the current index itself.
    int takePreviousIndex(bool repeatAll);

    // Next-track resolution. Under shuffle, draws from the bag (all
    // other indices in random order, rebuilt when exhausted under
    // Repeat-All). Otherwise steps forward, wrapping under Repeat-All.
    // Returns -1 when the queue is exhausted.
    int pickNextIndex(bool shuffle, bool repeatAll);

    // Rebuilds the shuffle bag: every index except the current one, in
    // random order, with a best-effort pass that avoids playing the same
    // artist twice in a row.
    void rebuildShuffleBag();
    void clearShuffleBag() { m_shuffleBag.clear(); }

    // The next `count` indices playback would visit: the head of the
    // shuffle bag under shuffle, otherwise the following positions
    // (wrapping under Repeat-All). Used for prefetch lookahead; entries
    // are not filtered beyond index validity at generation time.
    QVector<int> upcomingIndices(bool shuffle, bool repeatAll, int count) const;

private:
    QVector<Track> m_queue;
    int m_currentIndex = -1;
    QVector<int> m_shuffleBag;
    QVector<int> m_navigationHistory;
};

} // namespace moodify
