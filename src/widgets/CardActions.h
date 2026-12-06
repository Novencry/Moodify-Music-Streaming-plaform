#pragma once

#include "CardFactory.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SampleData.h"


inline QVector<Track> cardContext(const CardData &data)
{
    const SampleData &sample = SampleData::instance();
    if (data.kind == CardData::Playlist) {
        if (const PlaylistInfo *playlist = sample.playlistById(data.id))
            return playlist->tracks;
    } else if (data.kind == CardData::Album) {
        if (const AlbumInfo *album = sample.albumById(data.id))
            return album->tracks;
    } else if (data.kind == CardData::Artist) {
        QVector<Track> tracks;
        for (const Track &track : sample.tracks()) {
            if (track.artist == data.title)
                tracks.append(track);
        }
        return tracks;
    }
    if (!data.representative.title.isEmpty())
        return {data.representative};
    return {};
}

inline void playCard(const CardData &data)
{
    const QVector<Track> context = cardContext(data);
    if (context.isEmpty())
        return;
    Track track = data.representative.title.isEmpty() ? context.first() : data.representative;
    moodify::PlayerController::instance()->playTrack(track, context);
}

inline void openCard(const CardData &data)
{
    if (data.kind == CardData::Playlist)
        Navigation::instance()->openPlaylistRequested(data.id);
    else if (data.kind == CardData::Album)
        Navigation::instance()->openAlbumRequested(data.title);
    else if (data.kind == CardData::Artist)
        Navigation::instance()->openArtistRequested(data.title);
    else if (data.kind == CardData::Song)
        playCard(data);
}
