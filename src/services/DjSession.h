#pragma once

#include "PersonalMixes.h"
#include "Track.h"

#include <QDateTime>
#include <QHash>
#include <QRandomGenerator>
#include <QString>
#include <QVector>

namespace moodify {

struct AppContext;

// Spotify-DJ-style session planning: instead of one endless generated
// playlist, listening is grouped into short thematic sets (3–5 songs
// per vibe), each with a reason tag explaining the grouping. The
// caller speaks a generated intro (djSetIntro, or a cloud-AI line when
// available) as the set starts, and the DJ button hard-resets to the
// next set, logging a skip against the current set's theme.

struct DjSet {
    QString name; // display name, e.g. "Throwbacks"
    QString reasonTag; // on_repeat | throwbacks | artist_deep_dive |
                       // new_discoveries | liked_rewind | vibe
    QVector<Track> tracks;
};

struct DjSessionInputs {
    PersonalizationInputs personal;
    // Current country's chart tracks (rank order), supplied by the
    // caller from CountryChartsManager; empty until the first fetch.
    QVector<Track> chartTracks;
    QString chartCountry; // display name for the chart set title
    // Per-theme skip counts (DJ hard resets), persisted by the caller;
    // themes the user keeps skipping rank last and drop out at 3+.
    QHash<QString, int> themeSkips;
    // Track keys already used by earlier sets in this session.
    QSet<QString> excludeKeys;
};

// Builds up to `maxSets` thematic sets of `tracksPerSet` tracks from the
// gathered personalization inputs. Pure and deterministic given inputs.
QVector<DjSet> buildDjSets(const DjSessionInputs &inputs, int maxSets = 6, int tracksPerSet = 4);

// What the DJ button plays: songs from every DJ theme plus `suggested` (most
// played and stored recommendations), each once, in random order.
QVector<Track> buildDjQueue(const DjSessionInputs &inputs, const QVector<Track> &suggested,
                            QRandomGenerator &random, int limit = 50);

// Spoken intro line for a set, grounded in the user's actual stats
// (play counts, top artist, time/date, profile name) with variety.
QString djSetIntro(const DjSet &set, const PersonalizationInputs &inputs,
                   const QDateTime &localNow);

// Gathers PersonalizationInputs from the live services (stats windows,
// history, library, catalog, taste prefs + bonuses). Shared by HomePage
// mixes and the DJ session.
PersonalizationInputs gatherPersonalizationInputs(AppContext &context);

} // namespace moodify
