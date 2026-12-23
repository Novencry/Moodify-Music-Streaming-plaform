#pragma once

#include "Track.h"

#include <QPoint>
#include <QString>
#include <QVector>

class QWidget;


namespace moodify {
struct AppContext;
}

namespace TrackMenus {



// list and row: the playlist the track is shown in and its position there;
// "Play in Discord" then plays the list from that song.
void show(moodify::AppContext &context, QWidget *parent, const Track &track,
          const QPoint &globalPosition,
          int queueIndex = -1, int localPlaylistId = -1,
          const QVector<Track> &list = {}, int row = -1);

// A link that opens something real, or an empty string when there is none
// (the "Copy link" action is disabled then). Spotify links need a real
// 22-character id; YouTube links need an 11-character video id.
QString shareUrl(const Track &track);
// kind is "album" or "playlist".
QString spotifyUrl(const QString &kind, const QString &id);

}
