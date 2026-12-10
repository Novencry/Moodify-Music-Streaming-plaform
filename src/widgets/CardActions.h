#pragma once

#include "AppContext.h"
#include "CardFactory.h"
#include "LocalLibrary.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SampleData.h"
#include "TrackRegistry.h"


inline QVector<Track> cardContext(moodify::AppContext &context, const CardData &data)
{
    // User-owned playlists resolve against the real local library,
    // never the sample catalog.
    if (data.externalKind == QLatin1String("local"))
        return context.localLibrary.tracks(data.externalId.toInt());
    if (data.externalKind == QLatin1String("liked"))
        return context.localLibrary.likedTracks();
    // Spotify playlists (incl. Spotify Liked Songs) are fetched
    // asynchronously by MainWindow; there is no synchronous track
    // list to play from here.
    if (data.externalKind == QLatin1String("spotify")
        || data.externalKind == QLatin1String("spotify-liked"))
        return {};

    const SampleData &sample = context.sampleData;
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
            tracks = context.trackRegistry.tracksByArtist(data.title);
        return tracks;
    }
    if (!data.representative.title.isEmpty())
        return {data.representative};
    return {};
}

inline void playCard(moodify::AppContext &context, const CardData &data)
{
    if (data.externalKind == QLatin1String("spotify-liked")) {
        context.navigation.openSpotifyLikedSongsRequested();
        return;
    }
    if (data.externalKind == QLatin1String("spotify")) {
        context.navigation.openSpotifyPlaylistRequested(data.externalId);
        return;
    }
    const QVector<Track> tracks = cardContext(context, data);
    if (tracks.isEmpty())
        return;
    Track track = data.representative.title.isEmpty() ? tracks.first() : data.representative;
    context.playerController.playTrack(track, tracks);
}

inline void openCard(moodify::AppContext &context, const CardData &data)
{
    if (data.externalKind == QLatin1String("local")) {
        context.navigation.openLocalPlaylistRequested(data.externalId.toInt());
        return;
    }
    if (data.externalKind == QLatin1String("spotify")) {
        context.navigation.openSpotifyPlaylistRequested(data.externalId);
        return;
    }
    if (data.externalKind == QLatin1String("liked")) {
        context.navigation.openLikedSongsRequested();
        return;
    }
    if (data.externalKind == QLatin1String("spotify-liked")) {
        context.navigation.openSpotifyLikedSongsRequested();
        return;
    }
    if (data.kind == CardData::Playlist)
        context.navigation.openPlaylistRequested(data.id);
    else if (data.kind == CardData::Album)
        context.navigation.openAlbumRequested(data.title);
    else if (data.kind == CardData::Artist)
        context.navigation.openArtistRequested(data.title);
    else if (data.kind == CardData::Song)
        playCard(context, data);
}
