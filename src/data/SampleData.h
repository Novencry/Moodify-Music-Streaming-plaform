#pragma once

#include "Track.h"

#include <QColor>
#include <QString>
#include <QVector>

struct ArtistInfo {
    int id = -1;
    QString name;
    QString bio;
    qint64 monthlyListeners = 0;
    QColor color1;
    QColor color2;
    bool verified = true;
};

struct AlbumInfo {
    int id = -1;
    QString title;
    QString artist;
    int year = 2025;
    QColor color1;
    QColor color2;
    QVector<Track> tracks;
};

struct PlaylistInfo {
    int id = -1;
    QString title;
    QString description;
    QString creator;
    QColor color1;
    QColor color2;
    bool isPublic = true;
    QVector<Track> tracks;
};



class SampleData
{
public:
    static SampleData &instance();

    const QVector<Track> &tracks() const { return m_tracks; }
    const QVector<ArtistInfo> &artists() const { return m_artists; }
    const QVector<AlbumInfo> &albums() const { return m_albums; }
    const QVector<PlaylistInfo> &playlists() const { return m_playlists; }

    const ArtistInfo *artistByName(const QString &name) const;
    const ArtistInfo *artistById(int id) const;
    const AlbumInfo *albumByTitle(const QString &title) const;
    const AlbumInfo *albumById(int id) const;
    const PlaylistInfo *playlistById(int id) const;

    QVector<AlbumInfo> albumsByArtist(const QString &artist) const;
    QVector<Track> likedSongs() const;

    QStringList lyricLines(const Track &track) const;

private:
    SampleData();
    QVector<Track> m_tracks;
    QVector<ArtistInfo> m_artists;
    QVector<AlbumInfo> m_albums;
    QVector<PlaylistInfo> m_playlists;
};
