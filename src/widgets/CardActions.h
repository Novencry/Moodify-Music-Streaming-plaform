#pragma once

#include "CardFactory.h"
#include "LocalLibrary.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "TrackRegistry.h"


inline QVector<Track> cardContext(const CardData &data)
{
    // User-owned playlists resolve against the real local library,
    // never the sample catalog.
    if (data.externalKind == QLatin1String("local"))
        return moodify::LocalLibrary::instance()->tracks(data.externalId.toInt());
    if (data.externalKind == QLatin1String("liked"))
        return moodify::LocalLibrary::instance()->likedTracks();
    // Spotify playlists (incl. Spotify Liked Songs) are fetched
    // asynchronously by MainWindow; there is no synchronous track
    // list to play from here.
    if (data.externalKind == QLatin1String("spotify")
        || data.externalKind == QLatin1String("spotify-liked"))
        return {};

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
        if (tracks.isEmpty())
            tracks = TrackRegistry::instance()->tracksByArtist(data.title);
        return tracks;
    }
    if (!data.representative.title.isEmpty())
        return {data.representative};
    return {};
}

inline void playCard(const CardData &data)
{
    if (data.externalKind == QLatin1String("spotify-liked")) {
        Navigation::instance()->openSpotifyLikedSongsRequested();
        return;
    }
    if (data.externalKind == QLatin1String("spotify")) {
        Navigation::instance()->openSpotifyPlaylistRequested(data.externalId);
        return;
    }
    const QVector<Track> context = cardContext(data);
    if (context.isEmpty())
        return;
    Track track = data.representative.title.isEmpty() ? context.first() : data.representative;
    moodify::PlayerController::instance()->playTrack(track, context);
}

inline void openCard(const CardData &data)
{
    if (data.externalKind == QLatin1String("local")) {
        Navigation::instance()->openLocalPlaylistRequested(data.externalId.toInt());
        return;
    }
    if (data.externalKind == QLatin1String("spotify")) {
        Navigation::instance()->openSpotifyPlaylistRequested(data.externalId);
        return;
    }
    if (data.externalKind == QLatin1String("liked")) {
        Navigation::instance()->openLikedSongsRequested();
        return;
    }
    if (data.externalKind == QLatin1String("spotify-liked")) {
        Navigation::instance()->openSpotifyLikedSongsRequested();
        return;
    }
    if (data.kind == CardData::Playlist)
        Navigation::instance()->openPlaylistRequested(data.id);
    else if (data.kind == CardData::Album)
        Navigation::instance()->openAlbumRequested(data.title);
    else if (data.kind == CardData::Artist)
        Navigation::instance()->openArtistRequested(data.title);
    else if (data.kind == CardData::Song)
        playCard(data);
}
