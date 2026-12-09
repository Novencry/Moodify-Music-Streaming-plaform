#pragma once

#include "Track.h"

#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>

namespace moodify {

// Taste/offline constraints every personalized queue builder honors.
// Keys are trackKey(track) for tracks and normalized (lowercase,
// simplified) artist names for banned artists — see RadioBuilder.cpp.
struct RadioPreferences {
    QSet<QString> hiddenTrackKeys;
    QSet<QString> dislikedTrackKeys;
    QSet<QString> bannedArtistKeys;
    QSet<QString> likedTrackKeys;
    QHash<QString, int> bonusByKey; // listening-stats scoring bonuses
    bool offlineOnly = false; // only tracks with a local file are eligible
};

// Taste-only eligibility (hidden/disliked track or banned artist),
// for filtering ordinary track lists. Radio builders apply the full
// eligibility rules (offline + duration) on top via RadioPreferences.
bool tasteEligible(const Track &track, const RadioPreferences &prefs);

// Pure radio-queue builders shared by track/artist/album radio, prompt
// playlists, and personal mixes: filter by taste preferences, score
// candidates against the seed (same artist/album/genre, liked, stats
// bonus, duration sweet spot), then greedily pick with artist-diversity
// penalties — the same shaping autoplay uses at queue end. No I/O, no
// singletons: callers gather candidates and preferences.
QVector<Track> buildTrackRadio(const Track &seed, const QVector<Track> &candidates,
                               const RadioPreferences &prefs, int limit = 25);
QVector<Track> buildArtistRadio(const QString &artist, const QVector<Track> &candidates,
                                const RadioPreferences &prefs, int limit = 25);
// Album tracks (same album + artist as the seed) first, in candidate
// order, then similar fill.
QVector<Track> buildAlbumRadio(const Track &seed, const QVector<Track> &candidates,
                               const RadioPreferences &prefs, int limit = 25);

} // namespace moodify
