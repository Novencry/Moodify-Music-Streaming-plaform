#pragma once

#include "Track.h"

#include <QObject>
#include <QString>
#include <QVector>



class Navigation : public QObject
{
    Q_OBJECT
public:
    static Navigation *instance();

signals:
    void openArtistRequested(const QString &artist);
    void openAlbumRequested(const QString &album);
    // A release from an artist page's discography, by its Deezer id.
    void openDeezerAlbumRequested(const QString &album, const QString &artist,
                                  const QString &deezerId);
    void openPlaylistRequested(int playlistId);
    // User-owned playlists (local library / connected accounts).
    void openLocalPlaylistRequested(int playlistId);
    void openSpotifyPlaylistRequested(const QString &playlistId);
    // Local (on-device) liked songs; Spotify saved tracks are separate.
    void openLikedSongsRequested();
    void openSpotifyLikedSongsRequested();
    // Virtual track collections (personal mixes, smart playlists):
    // opens a generated PlaylistPage for the given tracks.
    void openTracksRequested(const QString &title, const QVector<Track> &tracks);
    void openLyricsRequested();
    void openProfileRequested();
    void openSettingsRequested();
    void openHomeRequested();

private:
    explicit Navigation(QObject *parent = nullptr);
};
