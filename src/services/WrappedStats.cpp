#include "WrappedStats.h"

#include <QHash>

#include <algorithm>

namespace moodify {

WrappedData buildWrapped(int year, const QVector<TopTrack> &topTracks,
                         const QVector<TopArtist> &topArtists, int totalPlays,
                         qint64 totalListenedSec)
{
    WrappedData data;
    data.year = year;
    data.totalPlays = totalPlays;
    data.totalListenedSec = totalListenedSec;
    data.topArtists = topArtists;
    data.topTracks = topTracks;

    QHash<QString, int> genrePlays;
    for (const TopTrack &entry : topTracks) {
        const QString genre = entry.track.genre.trimmed();
        if (!genre.isEmpty())
            genrePlays[genre] += entry.plays;
    }
    for (auto it = genrePlays.constBegin(); it != genrePlays.constEnd(); ++it)
        data.topGenres.append({it.key(), it.value()});
    std::sort(data.topGenres.begin(), data.topGenres.end(),
              [](const QPair<QString, int> &a, const QPair<QString, int> &b) {
                  if (a.second != b.second)
                      return a.second > b.second;
                  return a.first.compare(b.first, Qt::CaseInsensitive) < 0;
              });
    return data;
}

} // namespace moodify
