#pragma once

#include "AppContext.h"
#include "MediaCardWidget.h"
#include "SampleData.h"

inline CardData playlistCard(const PlaylistInfo &playlist)
{
    CardData card;
    card.title = playlist.title;
    card.subtitle = playlist.creator;
    card.coverKey = playlist.title;
    card.color1 = playlist.color1;
    card.color2 = playlist.color2;
    card.id = playlist.id;
    card.kind = CardData::Playlist;
    card.representative = playlist.tracks.value(0);
    return card;
}

inline CardData albumCard(const AlbumInfo &album)
{
    CardData card;
    card.title = album.title;
    card.subtitle = QStringLiteral("%1 • %2").arg(album.artist).arg(album.year);
    card.coverKey = album.title;
    card.color1 = album.color1;
    card.color2 = album.color2;
    card.id = album.id;
    card.kind = CardData::Album;
    card.representative = album.tracks.value(0);
    return card;
}

inline CardData artistCard(moodify::AppContext &context, const ArtistInfo &artist)
{
    CardData card;
    card.title = artist.name;
    card.subtitle = QStringLiteral("Artist");
    card.coverKey = artist.name;
    card.color1 = artist.color1;
    card.color2 = artist.color2;
    card.circular = true;
    card.id = artist.id;
    card.kind = CardData::Artist;
    for (const Track &track : context.sampleData.tracks()) {
        if (track.artist == artist.name) {
            card.representative = track;
            break;
        }
    }
    return card;
}


inline CardData artistCardForTrack(const Track &track)
{
    CardData card;
    card.title = track.artist;
    card.subtitle = QStringLiteral("Artist");
    card.coverKey = track.coverKey.isEmpty() ? track.album : track.coverKey;
    card.color1 = track.color1;
    card.color2 = track.color2;
    card.circular = true;
    card.kind = CardData::Artist;
    card.representative = track;
    return card;
}

inline CardData albumCardForTrack(const Track &track)
{
    CardData card;
    card.title = track.album;
    card.subtitle = track.artist;
    card.coverKey = track.coverKey;
    card.color1 = track.color1;
    card.color2 = track.color2;
    card.kind = CardData::Album;
    card.representative = track;
    return card;
}
