#pragma once

#include "DiscordBotClient.h"
#include "Track.h"

#include <QElapsedTimer>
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

    // Developer mode is on, a bot folder is set up and a bot token is saved.
    static bool isAvailable();
    bool isActive() const { return m_state.active; }
    bool isStarting() const { return m_starting; }
    // Developer mode was turned off: ends a play, also one still starting.
    void shutDown();
    DiscordBotClient::MeState state() const { return m_state; }
    // The track the bot is on, from the list this Moodify sent it (cover,
    // duration, ids); title and artist only when the list does not match.
    // Empty when no play is active.
    Track currentTrack() const;
    // How far into currentTrack() the bot is now (estimated between polls).
    int positionMilliseconds() const;
    // The current track's length: its own, else the bot's YouTube match's.
    int durationMilliseconds() const;

    // startIndex -1 plays the whole list: from the top, or from a random
    // track when shuffle is on. With shuffle the rest of the list is
    // played in random order.
    void play(const QVector<Track> &tracks, int startIndex = 0, bool shuffle = false);
    // Shuffles (or unshuffles) what is left of the active play.
    void setShuffle(bool on);
    // Plays `context` from the picked song: at `contextIndex`, or where the
    // song is first found. When the bot already plays that same list it
    // jumps there, keeping the play's history.
    void playFrom(const Track &track, const QVector<Track> &context, bool shuffle,
                  int contextIndex = -1);
    // The part of a `total`-long list sent to the bot, which takes at most
    // DiscordBotClient::kMaxPlayTracks: positions in the list, ascending,
    // always with startIndex. In order: the songs from startIndex on, plus
    // earlier ones when they fit. Shuffled: a random pick of the whole list.
    static QVector<int> playWindow(int total, int startIndex, bool shuffle);
    // Where `track` is in `tracks` (same id and source, else same title
    // and artist), or -1.
    static int indexOf(const QVector<Track> &tracks, const Track &track);
    void togglePause();
    void next();
    void previous();
    void stop();

signals:
    void stateChanged();
    // While a play is active these follow the bot, shaped like the
    // PlayerController signals so views can show either source.
    void activeChanged(bool active);
    void trackChanged(const Track &track);
    void playbackStateChanged(bool playing);
    void positionMillisecondsChanged(int positionMs, int durationMs);
    // A one-line message for the player bar.
    void notice(const QString &text);

private:
    struct Request {
        QVector<Track> tracks;
        int startIndex = 0;
        bool shuffle = false;
    };
    void sendRequest();
    void ensureRunning(const std::function<void(bool ok)> &done);
    void startBot(const std::function<void(bool ok)> &done);
    void pairWithLocalBot(const QString &botDir, const std::function<void(bool ok)> &done);
    void applyState(const DiscordBotClient::MeState &state);
    void setKeepAwake(bool on);

    DiscordBotClient *m_bot = nullptr;
    QTimer *m_poll = nullptr;
    DiscordBotClient::MeState m_state;
    Request m_request; // the latest play asked for
    // Positions in m_request.tracks of the tracks the bot was sent.
    QVector<int> m_window;
    QVector<Track> m_tracks; // the tracks the bot was sent
    Track m_shownTrack;
    QElapsedTimer m_positionClock;
    bool m_starting = false;
    bool m_shuffleWanted = false;
    bool m_launching = false; // ensureRunning() in progress
    int m_playsInFlight = 0; // playForMe() calls not answered yet
    bool m_keepingAwake = false;
};

} // namespace moodify
