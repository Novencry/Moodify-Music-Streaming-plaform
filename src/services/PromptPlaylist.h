#pragma once

#include "PersonalMixes.h"
#include "Track.h"

#include <QString>
#include <QVector>

namespace moodify {

// A parsed prompt plan: extra genre/mood keywords and named artists
// merged into the local scoring. The built-in keyword profiles produce
// one locally; the optional cloud AI (AiClient) produces one remotely.
// Either way the same eligibility and diversity shaping applies.
struct PromptPlan {
    QStringList genreKeywords;
    QStringList artists;

    bool isEmpty() const { return genreKeywords.isEmpty() && artists.isEmpty(); }
};

// Local, offline prompt-to-playlist: parses free-text vibe prompts
// ("something for a rainy drive", "gym energy") into keyword boosts
// (moods, genres, mentioned artists) and builds a queue with the same
// taste/offline eligibility and artist-diversity shaping as radio and
// mixes. No network involved; an optional externally supplied plan
// (e.g. from the cloud AI) is merged into the local keyword boosts.
QVector<Track> buildPromptPlaylist(const QString &prompt, const PersonalizationInputs &inputs,
                                   int limit = 30);
QVector<Track> buildPromptPlaylist(const QString &prompt, const PersonalizationInputs &inputs,
                                   const PromptPlan &externalPlan, int limit = 30);

} // namespace moodify
