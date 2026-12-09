#pragma once

#include "SavedLibrary.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace moodify {

// One candidate release (from the local catalog, the track registry, or
// NotificationService's new-release items).
struct ReleaseCandidate {
    QString title; // album title
    QString artist;
    QString artworkUrl;
    int year = 0;
};

struct ReleaseRadarItem {
    QString title;
    QString artist;
    QString artworkUrl;
    int year = 0;
};

// Builds the Release Radar feed: candidates by followed (saved) artists,
// excluding albums the user already saved, newest first. Pure and
// deterministic — NotificationService supplies the network-fetched new
// releases on top of the local catalog candidates.
QVector<ReleaseRadarItem> buildReleaseRadar(const QStringList &followedArtists,
                                            const QVector<SavedAlbum> &savedAlbums,
                                            const QVector<ReleaseCandidate> &candidates,
                                            int limit = 12);

} // namespace moodify
