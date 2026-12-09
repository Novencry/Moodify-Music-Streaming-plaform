#pragma once

#include "PersonalMixes.h"
#include "Track.h"

#include <QString>
#include <QVector>

namespace moodify {

// Local, offline prompt-to-playlist: parses free-text vibe prompts
// ("something for a rainy drive", "gym energy") into keyword boosts
// (moods, genres, mentioned artists) and builds a queue with the same
// taste/offline eligibility and artist-diversity shaping as radio and
// mixes. No network or AI service involved.
QVector<Track> buildPromptPlaylist(const QString &prompt, const PersonalizationInputs &inputs,
                                   int limit = 30);

} // namespace moodify
