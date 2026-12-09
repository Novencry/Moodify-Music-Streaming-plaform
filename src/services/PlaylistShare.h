#pragma once

#include "Track.h"

#include <QString>
#include <QVector>

namespace moodify {

// Portable playlist descriptor: the track metadata needed to rebuild
// the playlist anywhere (re-resolved by title/artist/id on import).
// Shared either as a moodify://playlist/<base64url> link or as a
// .moodify-playlist.json file.
struct SharedPlaylistTrack {
    QString source; // "youtube" | "spotify"
    QString id;
    QString title;
    QString artist;
    QString album;
    int durationSec = 0;
    QString artworkUrl;
};

struct SharedPlaylist {
    QString title;
    QVector<SharedPlaylistTrack> tracks;
};

SharedPlaylistTrack sharedTrackFromTrack(const Track &track);
Track trackFromShared(const SharedPlaylistTrack &shared);
SharedPlaylist sharedPlaylistFromTracks(const QString &title, const QVector<Track> &tracks);

QString encodeShareLink(const SharedPlaylist &playlist);
bool decodeShareLink(const QString &link, SharedPlaylist *out, QString *error = nullptr);

QByteArray sharedPlaylistToJson(const SharedPlaylist &playlist);
bool sharedPlaylistFromJson(const QByteArray &json, SharedPlaylist *out,
                            QString *error = nullptr);

} // namespace moodify
