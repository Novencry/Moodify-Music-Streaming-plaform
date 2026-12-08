#pragma once

#include <QObject>
#include <QString>



class Navigation : public QObject
{
    Q_OBJECT
public:
    static Navigation *instance();

signals:
    void openArtistRequested(const QString &artist);
    void openAlbumRequested(const QString &album);
    void openPlaylistRequested(int playlistId);
    // User-owned playlists (local library / connected accounts).
    void openLocalPlaylistRequested(int playlistId);
    void openSpotifyPlaylistRequested(const QString &playlistId);
    // Local (on-device) liked songs; Spotify saved tracks are separate.
    void openLikedSongsRequested();
    void openSpotifyLikedSongsRequested();
    void openLyricsRequested();
    void openProfileRequested();
    void openSettingsRequested();
    void openHomeRequested();

private:
    explicit Navigation(QObject *parent = nullptr);
};
