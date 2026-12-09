#include "DjNarration.h"

#include "AiClient.h"

#include <QAudioOutput>
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QLocale>
#include <QMediaPlayer>
#include <QStandardPaths>
#include <QUrl>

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

// OS-voice fallback (Qt TextToSpeech). Returns true when the line will
// be spoken now or once the engine finishes loading.
bool speakQtLine(const QString &line)
{
    // Documented kill-switch (also used by the DJ smoke test, where
    // loading speech/multimedia plugins under coverage instrumentation
    // is counterproductive): forces the text-only path.
    if (qEnvironmentVariableIsSet("MOODIFY_DISABLE_TTS"))
        return false;
#ifdef MOODIFY_TTS
    // Leaked on purpose: creating/destroying QTextToSpeech per line is
    // wasteful, and the engine lives for the app's lifetime.
    static auto *speech = new QTextToSpeech;
    static QString pendingLine;
    static bool hooked = false;
    static bool warnedUnavailable = false;
    if (speech->state() == QTextToSpeech::Ready) {
        qInfo() << "DJ (OS voice):" << line;
        speech->say(line);
        return true;
    }
    if (QTextToSpeech::availableEngines().isEmpty()) {
        if (!warnedUnavailable) {
            warnedUnavailable = true;
            qWarning() << "DJ narration unavailable: no speech engines installed "
                          "(texttospeech plugins missing next to the executable?)";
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
                                 qInfo() << "DJ (OS voice):" << pendingLine;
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

// --- Groq neural speech (primary voice when Cloud AI is configured) ---
AiClient *speechClient = nullptr;
QMediaPlayer *speechPlayer = nullptr;
QAudioOutput *speechOutput = nullptr;
bool speechBusy = false; // Groq request in flight or audio playing
bool speechPlaying = false;
quint64 speechRequestId = 0;
QString speechPendingLine; // latest line queued behind the current one
QString speechCurrentLine; // line awaiting its Groq reply (for fallback)
bool speechWarnedFailure = false;

void finishGroqSpeech();

// Groq streams WAV with placeholder chunk sizes (0xFFFFFFFF); some
// backends reject or misjudge those. Rewrite the RIFF and data sizes
// to the real byte counts before handing the file to the player.
QByteArray normalizeWavHeader(QByteArray wav)
{
    const auto readU32 = [&wav](qsizetype offset) -> quint32 {
        return quint32(quint8(wav.at(offset))) | (quint32(quint8(wav.at(offset + 1))) << 8)
            | (quint32(quint8(wav.at(offset + 2))) << 16)
            | (quint32(quint8(wav.at(offset + 3))) << 24);
    };
    const auto writeU32 = [&wav](qsizetype offset, quint32 value) {
        wav[offset] = char(value & 0xFF);
        wav[offset + 1] = char((value >> 8) & 0xFF);
        wav[offset + 2] = char((value >> 16) & 0xFF);
        wav[offset + 3] = char((value >> 24) & 0xFF);
    };
    if (wav.size() < 44 || !wav.startsWith(QByteArrayLiteral("RIFF")))
        return wav;
    writeU32(4, quint32(wav.size() - 8));
    qsizetype offset = 12;
    while (offset + 8 <= wav.size()) {
        const QString id = QString::fromLatin1(wav.mid(offset, 4));
        const quint32 chunkSize = readU32(offset + 4);
        if (id == QLatin1String("data")) {
            writeU32(offset + 4, quint32(wav.size() - (offset + 8)));
            break;
        }
        if (chunkSize == 0xFFFFFFFF)
            break; // unknown-length chunk before data: leave as-is
        offset += 8 + qsizetype(chunkSize) + (qsizetype(chunkSize) % 2);
    }
    return wav;
}

// Creates the playback pipeline on first use (first WAV reply), so
// merely configuring a speech client never loads media plugins.
QMediaPlayer *ensureSpeechPlayer()
{
    if (speechPlayer)
        return speechPlayer;
    speechOutput = new QAudioOutput(QCoreApplication::instance());
    speechOutput->setVolume(1.0);
    speechPlayer = new QMediaPlayer(QCoreApplication::instance());
    speechPlayer->setAudioOutput(speechOutput);
    QObject::connect(speechPlayer, &QMediaPlayer::playbackStateChanged,
                     QCoreApplication::instance(),
                     [](QMediaPlayer::PlaybackState state) {
                         if (state == QMediaPlayer::StoppedState && speechPlaying)
                             finishGroqSpeech();
                     });
    QObject::connect(speechPlayer,
                     qOverload<QMediaPlayer::Error, const QString &>(&QMediaPlayer::errorOccurred),
                     QCoreApplication::instance(),
                     [](QMediaPlayer::Error, const QString &error) {
                         if (!speechBusy)
                             return;
                         if (!speechWarnedFailure) {
                             speechWarnedFailure = true;
                             qWarning() << "DJ narration: audio playback failed:" << error;
                         }
                         const QString line = speechCurrentLine;
                         finishGroqSpeech();
                         if (!line.isEmpty())
                             speakQtLine(line);
                     });
    return speechPlayer;
}

bool startGroqSpeech(const QString &line)
{
    const quint64 id = speechClient->requestSpeech(line);
    if (id == 0)
        return false;
    speechBusy = true;
    speechPlaying = false;
    speechRequestId = id;
    speechCurrentLine = line;
    return true;
}

void finishGroqSpeech()
{
    speechBusy = false;
    speechPlaying = false;
    speechRequestId = 0;
    speechCurrentLine.clear();
    if (!speechPendingLine.isEmpty()) {
        const QString next = speechPendingLine;
        speechPendingLine.clear();
        DjSpeaker::speakLine(next);
    }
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

void setSpeechClient(AiClient *client)
{
    if (speechClient == client)
        return;
    speechClient = client;
    if (!speechClient)
        return;

    QObject::connect(speechClient, &AiClient::speechReady, QCoreApplication::instance(),
                     [](quint64 requestId, const QByteArray &wavData) {
                         if (!speechBusy || requestId != speechRequestId)
                             return; // stale reply for a superseded line
                         const QString dir = QStandardPaths::writableLocation(
                             QStandardPaths::TempLocation);
                         const QString path =
                             dir + QStringLiteral("/moodify-dj-%1.wav")
                                       .arg(qHash(speechCurrentLine));
                         QFile file(path);
                         if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                             const QString line = speechCurrentLine;
                             finishGroqSpeech();
                             speakQtLine(line);
                             return;
                         }
                         file.write(normalizeWavHeader(wavData));
                         file.close();
                         qInfo() << "DJ (Groq voice):" << speechCurrentLine;
                         speechPlaying = true;
                         QMediaPlayer *player = ensureSpeechPlayer();
                         player->setSource(QUrl::fromLocalFile(path));
                         player->play();
                     });
    QObject::connect(speechClient, &AiClient::aiRequestFailed,
                     QCoreApplication::instance(),
                     [](quint64 requestId, const QString &operation, const QString &error) {
                         if (operation != QLatin1String("speech") || !speechBusy
                             || requestId != speechRequestId)
                             return;
                         if (!speechWarnedFailure) {
                             speechWarnedFailure = true;
                             qWarning() << "DJ narration: Groq speech failed, "
                                           "falling back to OS voice:"
                                        << error;
                         }
                         const QString line = speechCurrentLine;
                         finishGroqSpeech();
                         if (!line.isEmpty())
                             speakQtLine(line);
                     });
}

bool speakLine(const QString &line)
{
    if (line.trimmed().isEmpty())
        return false;

    // Neural voice first when Cloud AI is configured (user key or the
    // shared key baked into release builds). One line at a time; a
    // newer line replaces the queued one behind it.
    if (speechClient && speechClient->isConfigured()) {
        if (speechBusy) {
            speechPendingLine = line;
            return true;
        }
        if (startGroqSpeech(line))
            return true;
    }
    return speakQtLine(line);
}

} // namespace DjSpeaker

} // namespace moodify
