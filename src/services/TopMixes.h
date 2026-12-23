#pragma once

#include "PersonalMixes.h"
#include "Track.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace moodify {

// What the public catalogs know about an artist (see ArtistCatalog).
struct ArtistFacts {
    QString genre;
    QString pictureUrl;
    QVector<Track> related; // the artist's radio: their songs and similar artists'
    qint64 fetchedAt = 0;
};

// One playlist of the "Your top mixes" row on Home.
struct TopMix {
    QString title;
    QString artist; // whose photo is the cover
    QVector<Track> tracks;
};

// "A, B" credits list the main artist first.
QString leadArtist(const QString &credit);
QString artistKey(const QString &name); // key of ArtistFacts maps

// The listener's artists, most played first; the last 30 days weigh more.
QStringList favoriteArtists(const PersonalizationInputs &inputs, int limit);

// "Hip-Hop/Rap" -> "Hip Hop".
QString genreLabel(const QString &catalogGenre);

// A mix for each of the top artists, then one for each genre shared by at
// least two favorites. The listener's own songs alternate with related ones.
QVector<TopMix> buildTopMixes(const PersonalizationInputs &inputs,
                              const QHash<QString, ArtistFacts> &facts, int artistMixes = 4,
                              int genreMixes = 4, int tracksPerMix = 50);

// "Drake, SZA, Future and more", without `exceptArtist`.
QString mixArtistsLine(const QVector<Track> &tracks, const QString &exceptArtist = {});

} // namespace moodify
