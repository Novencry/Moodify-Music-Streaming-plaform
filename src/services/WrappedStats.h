#pragma once

#include "ListeningStats.h"

#include <QPair>
#include <QString>
#include <QVector>

namespace moodify {

// Aggregated year-in-music data for the Wrapped-style recap page,
// derived from ListeningStats windows (the caller supplies the
// already-windowed aggregates).
struct WrappedData {
    int year = 0;
    int totalPlays = 0;
    qint64 totalListenedSec = 0;
    QVector<TopArtist> topArtists;
    QVector<TopTrack> topTracks;
    QVector<QPair<QString, int>> topGenres; // genre -> qualified plays
};

WrappedData buildWrapped(int year, const QVector<TopTrack> &topTracks,
                         const QVector<TopArtist> &topArtists, int totalPlays,
                         qint64 totalListenedSec);

} // namespace moodify
