#pragma once

#include "ListeningStats.h"
#include "Track.h"

#include <QDateTime>
#include <QString>
#include <QVector>

namespace moodify {

class AiClient;

// Local time at the listener's IP-geolocated timezone (UTC offset from
// ipapi.co, cached for hours, refreshed in the background). Falls back
// to the system local time until the lookup resolves or if it fails —
// DJ greetings and dayparts should follow where the listener actually
// is (e.g. traveling), not the machine's configured zone.
QDateTime djLocalNow();

// Date/time-aware greeting ("Good evening, Ana — happy Friday") for a
// local date-time and an optional profile name (first name only).
// Deterministic per calendar day: the same day yields the same variant.
QString djGreeting(const QDateTime &localNow, const QString &profileName);

// Deterministic local DJ announcement lines ("Good evening — next up,
// ...") chosen from the track, its play stats, and the local date/time.
QString djLineFor(const Track &track, const QVector<TopTrack> &topTracks,
                  const QDateTime &localNow, bool firstOfSession,
                  const QString &profileName = {});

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
