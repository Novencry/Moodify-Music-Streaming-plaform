#pragma once

#include "ListeningStats.h"
#include "Track.h"

#include <QString>
#include <QVector>

namespace moodify {

// Deterministic local DJ announcement lines ("Good evening — next up,
// ...") chosen from the track, its play stats, and the time of day.
// Pure text generation: spoken aloud only when the optional TTS build
// (MOODIFY_TTS) is enabled; otherwise shown as a status line.
QString djLineFor(const Track &track, const QVector<TopTrack> &topTracks, int hourOfDay,
                  bool firstOfSession);

// Speaks a DJ line via OS TTS when built with MOODIFY_TTS (Qt
// TextToSpeech); a no-op stub otherwise. Returns true when the line
// will actually be spoken (so callers can duck playback volume).
namespace DjSpeaker {
bool speakLine(const QString &line);
} // namespace DjSpeaker

} // namespace moodify
