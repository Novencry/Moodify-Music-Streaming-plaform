#include "TrackRegistry.h"

TrackRegistry *TrackRegistry::instance()
{
    static TrackRegistry registry;
    return &registry;
}

void TrackRegistry::appendUnique(QVector<Track> &tracks, QSet<QString> &keys,
                                 const Track &track)
{
    // Hash-set membership instead of a linear scan (was O(n) per track
    // per remember() call, i.e. O(n^2) over a whole queue).
    const QString key = trackKey(track);
    if (keys.contains(key)) {
        // The first-seen copy is kept, but metadata it lacked (a duration
        // learned from the decoder, artwork) is filled in from later ones.
        // Nothing to offer means no scan of the (up to 100 entry) bucket.
        if (track.durationSec <= 0 && track.artworkUrl.isEmpty() && track.genre.isEmpty()
            && track.year <= 0)
            return;
        for (Track &stored : tracks) {
            if (trackKey(stored) != key)
                continue;
            if (stored.durationSec <= 0 && track.durationSec > 0)
                stored.durationSec = track.durationSec;
            if (stored.artworkUrl.isEmpty())
                stored.artworkUrl = track.artworkUrl;
            if (stored.genre.isEmpty())
                stored.genre = track.genre;
            if (stored.year <= 0)
                stored.year = track.year;
            break;
        }
        return;
    }
    keys.insert(key);
    tracks.append(track);
    // Per-bucket FIFO cap instead of the old clear-everything cliff.
    constexpr int kMaxPerBucket = 100;
    while (tracks.size() > kMaxPerBucket) {
        keys.remove(trackKey(tracks.first()));
        tracks.removeFirst();
    }
}

void TrackRegistry::remember(const QVector<Track> &tracks)
{
    for (const Track &track : tracks) {
        if (!track.artist.isEmpty()) {
            const QString artistKey = track.artist.toLower();
            appendUnique(m_byArtist[artistKey], m_artistKeys[artistKey], track);
        }
        if (!track.album.isEmpty()) {
            const QString albumKey = track.album.toLower();
            appendUnique(m_byAlbum[albumKey], m_albumKeys[albumKey], track);
        }
    }
}

QVector<Track> TrackRegistry::tracksByArtist(const QString &artist) const
{
    return m_byArtist.value(artist.toLower());
}

QVector<Track> TrackRegistry::tracksByAlbum(const QString &album) const
{
    return m_byAlbum.value(album.toLower());
}
