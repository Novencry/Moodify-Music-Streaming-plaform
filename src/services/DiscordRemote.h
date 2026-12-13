#pragma once

#include "DiscordBotClient.h"
#include "Track.h"

#include <QObject>
#include <QVector>
#include <functional>

class QTimer;

namespace moodify {

// Moodify as the remote control of the Discord bot for one "play" (a song
// or a playlist): starts the bot on demand, pairs it, asks it to join the
// owner's voice channel, forwards pause/resume/skip/previous/stop, and
// mirrors the bot's state while it plays. The bot exits by itself when the
// play ends or Moodify goes away (BOT_EXIT_WHEN_DONE, MOODIFY_PID).
// Lifecycle: docs/DISCORD_BOT_INSTALL_PLAN.md, "The bot's lifecycle".
class DiscordRemote : public QObject
{
    Q_OBJECT
public:
    explicit DiscordRemote(DiscordBotClient *bot, QObject *parent = nullptr);
    ~DiscordRemote() override;

    // A bot folder is set up and a bot token is saved.
    static bool isAvailable();
    bool isActive() const { return m_state.active; }
    bool isStarting() const { return m_starting; }
    DiscordBotClient::MeState state() const { return m_state; }
    // The track the bot is on, from the list this Moodify sent it (so the
    // player bar has its cover); empty when the bot's state does not match it.
    Track currentTrack() const;

    void play(const QVector<Track> &tracks, int startIndex = 0);
    void togglePause();
    void next();
    void previous();
    void stop();

signals:
    void stateChanged();
    // A one-line message for the player bar.
    void notice(const QString &text);

private:
    void ensureRunning(const std::function<void(bool ok)> &done);
    void startBot(const std::function<void(bool ok)> &done);
    void pairWithLocalBot(const QString &botDir, const std::function<void(bool ok)> &done);
    void applyState(const DiscordBotClient::MeState &state);
    void setKeepAwake(bool on);

    DiscordBotClient *m_bot = nullptr;
    QTimer *m_poll = nullptr;
    DiscordBotClient::MeState m_state;
    QVector<Track> m_tracks;
    bool m_starting = false;
    bool m_keepingAwake = false;
};

} // namespace moodify
