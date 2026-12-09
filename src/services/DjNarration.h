#pragma once

#include "ListeningStats.h"
#include "Track.h"

#include <QString>
#include <QVector>

namespace moodify {

class AiClient;

// Deterministic local DJ announcement lines ("Good evening — next up,
// ...") chosen from the track, its play stats, and the time of day.
// Pure text generation; the spoken rendering is DjSpeaker below.
QString djLineFor(const Track &track, const QVector<TopTrack> &topTracks, int hourOfDay,
                  bool firstOfSession);

// The DJ voice. Primary: Groq neural speech (AiClient::requestSpeech,
// e.g. Orpheus "autumn") whenever Cloud AI is configured — a user key
// from Settings or the shared key baked into release builds. Fallback:
// OS voices via Qt TextToSpeech (MOODIFY_TTS builds). Lines are spoken
// one at a time; a newer line replaces one still queued behind it.
// Returns true when the line will actually be spoken (so callers can
// duck playback volume).
namespace DjSpeaker {
void setSpeechClient(AiClient *client);
bool speakLine(const QString &line);
} // namespace DjSpeaker

} // namespace moodify
