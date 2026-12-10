#include "ReleaseRadar.h"

#include <algorithm>

namespace moodify {
namespace {

QString norm(const QString &text)
{
    return text.simplified().toLower();
}

} // namespace

QVector<ReleaseRadarItem> buildReleaseRadar(const QStringList &followedArtists,
                                            const QVector<SavedAlbum> &savedAlbums,
                                            const QVector<ReleaseCandidate> &candidates,
                                            int limit)
{
    QSet<QString> followed;
    for (const QString &artist : followedArtists) {
        const QString key = norm(artist);
        if (!key.isEmpty())
            followed.insert(key);
    }
    QSet<QString> saved;
    for (const SavedAlbum &album : savedAlbums)
        saved.insert(norm(album.artist) + QLatin1Char('|') + norm(album.title));

    QVector<ReleaseRadarItem> result;
    QSet<QString> seen;
    for (const ReleaseCandidate &candidate : candidates) {
        if (candidate.title.trimmed().isEmpty() || candidate.artist.trimmed().isEmpty())
            continue;
        if (!followed.contains(norm(candidate.artist)))
            continue;
        const QString key = norm(candidate.artist) + QLatin1Char('|') + norm(candidate.title);
        if (saved.contains(key) || seen.contains(key))
            continue;
        seen.insert(key);
        result.append({candidate.title, candidate.artist, candidate.artworkUrl, candidate.year});
    }

    std::sort(result.begin(), result.end(), [](const ReleaseRadarItem &a, const ReleaseRadarItem &b) {
        if (a.year != b.year)
            return a.year > b.year;
        const int byArtist = a.artist.compare(b.artist, Qt::CaseInsensitive);
        if (byArtist != 0)
            return byArtist < 0;
        return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
    });
    if (static_cast<int>(result.size()) > limit)
        result.resize(limit);
    return result;
}

} // namespace moodify
