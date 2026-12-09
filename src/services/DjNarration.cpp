#include "DjNarration.h"

#include <QHash>
#include <QLocale>

#ifdef MOODIFY_TTS
#include <QTextToSpeech>
#endif

namespace moodify {
namespace {

QString greetingForHour(int hourOfDay)
{
    if (hourOfDay >= 5 && hourOfDay < 12)
        return QStringLiteral("Good morning");
    if (hourOfDay >= 12 && hourOfDay < 17)
        return QStringLiteral("Good afternoon");
    if (hourOfDay >= 17 && hourOfDay < 22)
        return QStringLiteral("Good evening");
    return QStringLiteral("Up late tonight");
}

} // namespace

QString djLineFor(const Track &track, const QVector<TopTrack> &topTracks, int hourOfDay,
                  bool firstOfSession)
{
    const QString greeting = greetingForHour(hourOfDay);
    const QString who = track.title.isEmpty()
        ? QString()
        : QStringLiteral("%1 by %2").arg(track.title, track.artist);

    // A personal-stats callout when the track is a proven favorite.
    for (const TopTrack &entry : topTracks) {
        if (trackKey(entry.track) == trackKey(track) && entry.plays > 0) {
            return QStringLiteral("%1 — next up, %2, one of your most played (%3 plays).")
                .arg(greeting, who)
                .arg(QLocale::system().toString(entry.plays));
        }
    }

    const QStringList intros = {
        QStringLiteral("%1 — here's %2."),
        QStringLiteral("%1. Coming up: %2."),
        QStringLiteral("%1, and now %2."),
        QStringLiteral("%1 — let's hear %2."),
    };
    const uint pick = qHash(track.title + track.artist) % uint(intros.size());
    return intros.at(int(pick)).arg(greeting, who);
}

namespace DjSpeaker {

bool speakLine(const QString &line)
{
#ifdef MOODIFY_TTS
    if (line.isEmpty())
        return false;
    // Leaked on purpose: creating/destroying QTextToSpeech per line is
    // wasteful, and the engine lives for the app's lifetime.
    static auto *speech = new QTextToSpeech;
    static QString pendingLine;
    static bool hooked = false;
    static bool warnedUnavailable = false;
    if (speech->state() == QTextToSpeech::Ready) {
        qInfo() << "DJ:" << line;
        speech->say(line);
        return true;
    }
    if (QTextToSpeech::availableEngines().isEmpty()) {
        if (!warnedUnavailable) {
            warnedUnavailable = true;
            qWarning() << "DJ narration unavailable: no speech engines installed";
        }
        return false;
    }
    // Engine still loading (first use): speak once it becomes Ready
    // instead of silently dropping the line.
    pendingLine = line;
    if (!hooked) {
        hooked = true;
        QObject::connect(speech, &QTextToSpeech::stateChanged, speech,
                         [eng = speech](QTextToSpeech::State state) {
                             if (state == QTextToSpeech::Ready && !pendingLine.isEmpty()) {
                                 qInfo() << "DJ:" << pendingLine;
                                 eng->say(pendingLine);
                                 pendingLine.clear();
                             } else if (state == QTextToSpeech::Error && !warnedUnavailable) {
                                 warnedUnavailable = true;
                                 qWarning() << "DJ narration: speech engine failed to start";
                             }
                         });
    }
    return true; // queued: pending until the engine reports Ready
#else
    Q_UNUSED(line);
    return false;
#endif
}

} // namespace DjSpeaker

} // namespace moodify
