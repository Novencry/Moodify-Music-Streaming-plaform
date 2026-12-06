#include "TrackRegistry.h"

TrackRegistry *TrackRegistry::instance()
{
    static TrackRegistry registry;
    return &registry;
}

void TrackRegistry::appendUnique(QVector<Track> &tracks, const Track &track)
{
    for (const Track &existing : tracks) {
        if (existing == track)
            return;
    }
    tracks.append(track);
}

void TrackRegistry::remember(const QVector<Track> &tracks)
{
    for (const Track &track : tracks) {
        if (!track.artist.isEmpty())
            appendUnique(m_byArtist[track.artist.toLower()], track);
        if (!track.album.isEmpty())
            appendUnique(m_byAlbum[track.album.toLower()], track);
    }


    if (m_byArtist.size() + m_byAlbum.size() > 1000) {
        m_byArtist.clear();
        m_byAlbum.clear();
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
