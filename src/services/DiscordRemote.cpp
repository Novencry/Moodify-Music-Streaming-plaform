#include "DiscordRemote.h"

#include "ArtworkCache.h"
#include "DiscordBotSetup.h"

#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QRandomGenerator>
#include <QTimer>
#include <memory>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace moodify {

namespace {
// Often enough that a new song shows in about a second.
constexpr int kPollMs = 1000;

QString lastOutputLine(const QString &output)
{
    const QStringList lines = output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.last().trimmed();
}
} // namespace

DiscordRemote::DiscordRemote(DiscordBotClient *bot, QObject *parent)
    : QObject(parent), m_bot(bot), m_poll(new QTimer(this))
{
    m_poll->setInterval(kPollMs);
    connect(m_poll, &QTimer::timeout, m_bot, &DiscordBotClient::fetchMeState);
    connect(m_bot, &DiscordBotClient::meStateChanged, this, &DiscordRemote::applyState);
    connect(m_bot, &DiscordBotClient::mePlayFailed, this, [this](const QString &message) {
        qInfo().noquote() << "Discord bot: play failed:" << message;
        m_starting = false;
        emit notice(message);
        emit stateChanged();
    });
}

DiscordRemote::~DiscordRemote()
{
    // The bot watches Moodify's process id and exits on its own.
    setKeepAwake(false);
}

bool DiscordRemote::isAvailable()
{
    const QString botDir = DiscordBotSetup::configuredBotDir();
    return DiscordBotSetup::isBotDir(botDir) && DiscordBotSetup::hasBotToken(botDir);
}

void DiscordRemote::play(const QVector<Track> &tracks, int startIndex, bool shuffle)
{
    if (tracks.isEmpty() || m_starting)
        return;
    if (startIndex < 0)
        startIndex = shuffle ? int(QRandomGenerator::global()->bounded(tracks.size())) : 0;
    startIndex = qBound(0, startIndex, int(tracks.size()) - 1);
    m_starting = true;
    emit stateChanged();
    ensureRunning([this, tracks, startIndex, shuffle](bool ok) {
        if (!ok) {
            m_starting = false;
            emit stateChanged();
            return;
        }
        emit notice(tr("Joining your voice channel..."));
        qInfo().noquote() << "Discord bot: asking it to play" << tracks.size() << "track(s)";
        m_tracks = tracks;
        m_bot->playForMe(tracks, startIndex, shuffle);
    });
}

Track DiscordRemote::currentTrack() const
{
    if (!m_state.active || m_state.trackTitle.isEmpty())
        return {};
    // The bot trims titles to 200 characters (DiscordBotClient::trackPayload).
    if (m_state.trackIndex >= 0 && m_state.trackIndex < m_tracks.size()) {
        const Track &track = m_tracks.at(m_state.trackIndex);
        if (track.title.left(200).trimmed() == m_state.trackTitle)
            return track;
    }
    Track track;
    track.title = m_state.trackTitle;
    track.artist = m_state.trackArtist;
    return track;
}

int DiscordRemote::positionMilliseconds() const
{
    if (!m_state.active)
        return 0;
    qint64 position = m_state.positionMs;
    if (!m_state.paused && m_positionClock.isValid())
        position += m_positionClock.elapsed();
    const qint64 duration = durationMilliseconds();
    return int(duration > 0 ? qMin(position, duration) : position);
}

int DiscordRemote::indexOf(const QVector<Track> &tracks, const Track &track)
{
    for (int i = 0; i < tracks.size(); ++i) {
        const Track &candidate = tracks.at(i);
        if (!track.id.isEmpty() && candidate.source == track.source && candidate.id == track.id)
            return i;
    }
    for (int i = 0; i < tracks.size(); ++i) {
        const Track &candidate = tracks.at(i);
        if (candidate.title.compare(track.title, Qt::CaseInsensitive) == 0
            && candidate.artist.compare(track.artist, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

void DiscordRemote::playFrom(const Track &track, const QVector<Track> &context, bool shuffle)
{
    if (m_state.active) {
        if (const int index = indexOf(m_tracks, track); index >= 0) {
            m_bot->meJump(index);
            return;
        }
    }
    QVector<Track> list = context.isEmpty() ? QVector<Track>{track} : context;
    int start = indexOf(list, track);
    if (start < 0) {
        list.prepend(track);
        start = 0;
    }
    play(list, start, shuffle);
}

int DiscordRemote::durationMilliseconds() const
{
    return m_shownTrack.durationSec > 0 ? m_shownTrack.durationSec * 1000 : m_state.durationMs;
}

void DiscordRemote::setShuffle(bool on)
{
    if (m_state.active && m_state.shuffle != on)
        m_bot->setMeShuffle(on);
}

void DiscordRemote::togglePause()
{
    if (m_state.active)
        m_bot->sendMeCommand(m_state.paused ? QStringLiteral("resume") : QStringLiteral("pause"));
}

void DiscordRemote::next()
{
    if (m_state.active)
        m_bot->sendMeCommand(QStringLiteral("skip"));
}

void DiscordRemote::previous()
{
    if (m_state.active)
        m_bot->sendMeCommand(QStringLiteral("previous"));
}

void DiscordRemote::stop()
{
    if (m_state.active)
        m_bot->sendMeCommand(QStringLiteral("stop"));
}

void DiscordRemote::ensureRunning(const std::function<void(bool ok)> &done)
{
    m_bot->checkStatus([this, done](bool online) {
        if (online)
            done(true);
        else
            startBot(done);
    });
}

void DiscordRemote::startBot(const std::function<void(bool ok)> &done)
{
    const QString botDir = DiscordBotSetup::configuredBotDir();
    if (!DiscordBotSetup::isBotDir(botDir)) {
        emit notice(tr("Set up the Discord bot in Settings first."));
        done(false);
        return;
    }
    if (!DiscordBotSetup::hasBotToken(botDir)) {
        emit notice(tr("Save your bot token in Settings first."));
        done(false);
        return;
    }
    const QString script = DiscordBotSetup::startScriptPath(botDir);
    if (!QFileInfo::exists(script)) {
        emit notice(tr("scripts\\bot.ps1 was not found next to the bot folder."));
        done(false);
        return;
    }

    // Started for this play only: it exits when the play ends
    // (BOT_EXIT_WHEN_DONE) or when this Moodify process is gone (MOODIFY_PID).
    QProcessEnvironment environment = DiscordBotSetup::botProcessEnvironment(botDir);
    environment.insert(QStringLiteral("MOODIFY_PID"), QString::number(QCoreApplication::applicationPid()));
    environment.insert(QStringLiteral("BOT_EXIT_WHEN_DONE"), QStringLiteral("1"));

    auto *process = new QProcess(this);
    process->setWorkingDirectory(botDir);
    process->setProcessEnvironment(environment);
    process->setProcessChannelMode(QProcess::MergedChannels);
    emit notice(tr("Starting the Discord bot..."));
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    connect(process, &QProcess::finished, this,
            [this, process, botDir, done, clock](int exitCode, QProcess::ExitStatus status) {
                const QString output = QString::fromLocal8Bit(process->readAll());
                process->deleteLater();
                qInfo().noquote() << "Discord bot: start script finished in" << clock->elapsed() << "ms, exit"
                                  << exitCode;
                if (status != QProcess::NormalExit || exitCode != 0) {
                    emit notice(tr("The Discord bot did not start: %1").arg(lastOutputLine(output)));
                    done(false);
                    return;
                }
                if (m_bot->isPaired())
                    done(true);
                else
                    pairWithLocalBot(botDir, done);
            });
    connect(process, &QProcess::errorOccurred, this, [this, process, done](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        emit notice(tr("The Discord bot did not start: %1").arg(process->errorString()));
        done(false);
    });
    process->start(QStringLiteral("powershell.exe"),
                   {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
                    QStringLiteral("-File"), script, QStringLiteral("start")});
}

void DiscordRemote::pairWithLocalBot(const QString &botDir, const std::function<void(bool ok)> &done)
{
    const QString code = DiscordBotSetup::readPairingCode(botDir);
    if (code.isEmpty()) {
        emit notice(tr("Pair the Discord bot in Settings first."));
        done(false);
        return;
    }
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(m_bot, &DiscordBotClient::pairingFinished, this,
                          [this, connection, done](bool ok, const QString &message) {
                              disconnect(*connection);
                              if (!ok)
                                  emit notice(message);
                              done(ok);
                          });
    m_bot->pair(code);
}

void DiscordRemote::applyState(const DiscordBotClient::MeState &state)
{
    const bool wasActive = m_state.active;
    const bool wasPaused = m_state.paused;
    m_state = state;
    m_positionClock.start();
    if (state.active)
        m_starting = false;
    if (state.active && !m_poll->isActive())
        m_poll->start();
    else if (!state.active)
        m_poll->stop();
    setKeepAwake(state.active && !state.paused);
    if (wasActive && !state.active) {
        qInfo() << "Discord bot: play ended";
        emit notice(tr("Discord play ended"));
    }

    const Track track = currentTrack();
    const bool trackSwitched = track.id != m_shownTrack.id || track.source != m_shownTrack.source
                               || track.title != m_shownTrack.title || track.artist != m_shownTrack.artist;
    m_shownTrack = track;
    if (state.active != wasActive)
        emit activeChanged(state.active);
    if (state.active) {
        if (trackSwitched && !track.title.isEmpty()) {
            // Covers load on request, as PlayerController does for local songs.
            if (ArtworkCache *artwork = ArtworkCache::instance())
                artwork->requestArtwork(track);
            emit trackChanged(track);
        }
        if (!wasActive || trackSwitched || state.paused != wasPaused)
            emit playbackStateChanged(!state.paused);
        emit positionMillisecondsChanged(state.positionMs, durationMilliseconds());
    }
    emit stateChanged();
}

void DiscordRemote::setKeepAwake(bool on)
{
    if (on == m_keepingAwake)
        return;
    m_keepingAwake = on;
#ifdef Q_OS_WIN
    // The system stays awake while the bot plays; the display may still sleep.
    SetThreadExecutionState(on ? (ES_CONTINUOUS | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS);
#endif
}

} // namespace moodify
