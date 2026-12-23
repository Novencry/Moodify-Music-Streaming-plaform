#include "PlaybackQueue.h"

#include <QRandomGenerator>

#include <algorithm>
#include <utility>

namespace moodify {

int PlaybackQueue::indexOfTrack(const Track &track) const
{
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue.at(i) == track)
            return i;
    }
    return -1;
}

int PlaybackQueue::locateTrack(const Track &track, const QVector<Track> &context, int contextIndex)
{
    if (!context.isEmpty())
        m_queue = context;
    if (contextIndex >= 0 && contextIndex < context.size() && context.at(contextIndex) == track)
        return contextIndex;

    int index = indexOfTrack(track);
    if (index < 0) {
        m_queue.append(track);
        index = m_queue.size() - 1;
    }
    return index;
}

void PlaybackQueue::setQueue(const QVector<Track> &tracks, const Track &currentTrack,
                             bool shuffle)
{
    const bool hadCurrent = hasCurrent();
    m_queue = tracks;
    m_navigationHistory.clear();
    if (hadCurrent) {
        int index = indexOfTrack(currentTrack);
        if (index < 0) {
            m_queue.prepend(currentTrack);
            index = 0;
        }
        m_currentIndex = index;
    }
    if (shuffle)
        rebuildShuffleBag();
    else
        m_shuffleBag.clear();
}

int PlaybackQueue::appendTracks(const QVector<Track> &tracks)
{
    if (tracks.isEmpty())
        return -1;
    const int firstIndex = m_queue.size();
    m_queue.append(tracks);
    return firstIndex;
}

int PlaybackQueue::insertNext(const Track &track)
{
    const int position = m_currentIndex >= 0 ? m_currentIndex + 1 : m_queue.size();
    m_queue.insert(position, track);
    const auto remap = [position](QVector<int> &indices) {
        for (int &index : indices) {
            if (index >= position)
                ++index;
        }
    };
    remap(m_shuffleBag);
    remap(m_navigationHistory);
    return position;
}

bool PlaybackQueue::removeAt(int index, Track *removed)
{
    if (index < 0 || index >= m_queue.size() || index == m_currentIndex)
        return false;

    if (removed)
        *removed = m_queue.at(index);
    m_queue.removeAt(index);
    if (index < m_currentIndex)
        --m_currentIndex;

    const auto remap = [index](QVector<int> &indices) {
        indices.removeAll(index);
        for (int &entry : indices) {
            if (entry > index)
                --entry;
        }
    };
    remap(m_shuffleBag);
    remap(m_navigationHistory);
    return true;
}

bool PlaybackQueue::moveItem(int from, int to)
{
    if (from < 0 || from >= m_queue.size() || to < 0 || to >= m_queue.size() || from == to)
        return false;

    m_queue.move(from, to);
    const auto remap = [from, to](int index) {
        if (index == from)
            return to;
        if (from < to && index > from && index <= to)
            return index - 1;
        if (from > to && index >= to && index < from)
            return index + 1;
        return index;
    };
    m_currentIndex = remap(m_currentIndex);
    for (int &entry : m_shuffleBag)
        entry = remap(entry);
    for (int &entry : m_navigationHistory)
        entry = remap(entry);
    return true;
}

void PlaybackQueue::recordCurrentInNavigationHistory()
{
    if (m_currentIndex < 0)
        return;
    m_navigationHistory.append(m_currentIndex);
    while (m_navigationHistory.size() > 200)
        m_navigationHistory.removeFirst();
}

bool PlaybackQueue::advanceTo(int index)
{
    if (index < 0 || index >= m_queue.size())
        return false;
    if (index != m_currentIndex)
        recordCurrentInNavigationHistory();
    m_currentIndex = index;
    return true;
}

int PlaybackQueue::takePreviousIndex(bool repeatAll)
{
    while (!m_navigationHistory.isEmpty()) {
        const int index = m_navigationHistory.takeLast();
        if (index >= 0 && index < m_queue.size() && index != m_currentIndex)
            return index;
    }
    int previousIndex = m_currentIndex - 1;
    if (previousIndex < 0) {
        if (repeatAll)
            previousIndex = m_queue.size() - 1;
        else
            return -1;
    }
    return previousIndex;
}

void PlaybackQueue::rebuildShuffleBag()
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

    // Best effort: avoid the same artist twice in a row (also against the
    // current track for the first pick). When every remaining candidate
    // is the same artist there is nothing better to swap in.
    const auto artistAt = [this](int index) {
        return m_queue.at(index).artist.simplified().toLower();
    };
    for (int i = 0; i < bag.size(); ++i) {
        const QString previous = i > 0 ? artistAt(bag.at(i - 1))
            : m_currentIndex >= 0      ? artistAt(m_currentIndex)
                                       : QString();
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

int PlaybackQueue::pickNextIndex(bool shuffle, bool repeatAll)
{
    if (m_queue.isEmpty())
        return -1;
    if (m_queue.size() == 1)
        return repeatAll ? m_currentIndex : -1;

    if (shuffle) {
        while (!m_shuffleBag.isEmpty()) {
            const int index = m_shuffleBag.takeFirst();
            if (index >= 0 && index < m_queue.size() && index != m_currentIndex)
                return index;
        }
        if (repeatAll) {
            rebuildShuffleBag();
            if (!m_shuffleBag.isEmpty())
                return m_shuffleBag.takeFirst();
        }
        return -1;
    }

    int index = m_currentIndex + 1;
    if (index >= m_queue.size()) {
        if (repeatAll)
            index = 0;
        else
            return -1;
    }
    return index;
}

QVector<int> PlaybackQueue::upcomingIndices(bool shuffle, bool repeatAll, int count) const
{
    QVector<int> upcoming;
    if (count <= 0 || m_queue.isEmpty())
        return upcoming;

    if (shuffle && !m_shuffleBag.isEmpty()) {
        upcoming = m_shuffleBag.mid(0, count);
        return upcoming;
    }

    for (int offset = 1; offset < m_queue.size() && upcoming.size() < count; ++offset) {
        int index = m_currentIndex + offset;
        if (index >= m_queue.size()) {
            if (!repeatAll)
                break;
            index %= m_queue.size();
        }
        upcoming.append(index);
    }
    return upcoming;
}

} // namespace moodify
