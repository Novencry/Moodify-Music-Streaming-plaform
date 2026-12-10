#pragma once

#include "AudioFeatures.h"
#include "ListeningStats.h"
#include "RadioBuilder.h"
#include "Track.h"

#include <QHash>
#include <QString>
#include <QVector>

namespace moodify {

// Everything the personalization builders reason over, gathered by the
// caller from the controller/library (keeps the builders pure and unit
// testable with fixtures).
struct PersonalizationInputs {
    QVector<TopTrack> topTracksAllTime;
    QVector<TopTrack> topTracks30d;
    QVector<TopArtist> topArtists30d;
    QVector<Track> history; // newest first (play-history order)
    QVector<Track> libraryTracks; // liked + playlist tracks
    QVector<Track> catalogTracks; // sample/registry catalog
    QString profileName; // UserProfile display name, empty when unset (DJ greetings)
    // Locally computed audio features by track key (cold-start signal:
    // unheard tracks can match the listener's loud/bright/fast profile).
    QHash<QString, AudioFeatures> audioFeatures;
    RadioPreferences prefs;
    qint64 nowSecs = 0;
};

struct GeneratedPlaylist {
    QString name;
    QString kind; // discover-weekly | daily-mix | daylist | smart
    QString params; // JSON rule params for smart playlists, empty otherwise
    QVector<Track> tracks;
};

// Rule-based smart playlist criteria over ListeningStats windows:
// qualified listens (listened >= minListenedSec) whose last play is
// between minAgeDays and maxAgeDays old (0 = unbounded on that side).
struct SmartRule {
    int minListenedSec = 0;
    int minAgeDays = 0;
    int maxAgeDays = 0;
    bool likedOnly = false;
};

// Applies an external (cloud AI) ordering over an already-built,
// locally scored track list: indices named by the model come first in
// model order, every remaining track keeps its local order afterwards.
// Out-of-range/duplicate indices are ignored, so a bad model reply can
// never drop or invent tracks.
QVector<Track> applyAiRerank(const QVector<Track> &tracks, const QVector<int> &indices);

QString smartRuleToParams(const SmartRule &rule);
SmartRule smartRuleFromParams(const QString &params);

GeneratedPlaylist buildDiscoverWeekly(const PersonalizationInputs &inputs, int limit = 30);
GeneratedPlaylist buildDailyMix(const PersonalizationInputs &inputs, int limit = 30);
GeneratedPlaylist buildDaylist(const PersonalizationInputs &inputs, int hourOfDay, int limit = 30);
QString daylistName(int hourOfDay);

// Smart playlist from a rule: stats matches (plays desc) first, then
// eligible library fill.
QVector<Track> buildSmartPlaylist(const SmartRule &rule, const PersonalizationInputs &inputs,
                                  int limit = 50);

// Refresh cadence by kind: weekly mixes refresh after 7 days, the daily
// mix on calendar-day change, daylist after 6 hours, smart after 7 days.
bool personalMixIsStale(const QString &kind, qint64 generatedAt, qint64 nowSecs);

} // namespace moodify
