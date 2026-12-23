#pragma once

#include "Track.h"

#include <QColor>
#include <QJsonObject>
#include <functional>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

namespace moodify {

// Client for the self-hosted Moodify Discord bot (bot/ in this repo). The
// bot joins a voice channel and fetches the audio itself; this class only
// sends commands and track metadata over the bot's local HTTP API. It holds
// the pairing token (SecureTokenStore), never the Discord bot token.
// See docs/DISCORD_BOT.md.
class DiscordBotClient : public QObject
{
    Q_OBJECT
public:
    struct VoiceChannel {
        QString id;
        QString name;
    };
    struct Guild {
        QString id;
        QString name;
        // In ALLOWED_GUILD_IDS; only allowed servers list channels.
        bool allowed = true;
        QVector<VoiceChannel> voiceChannels;
        // Where a now-playing message can go.
        QVector<VoiceChannel> textChannels;
    };
    struct Target {
        QString guildId;
        QString channelId;
        QString channelName;
        bool isValid() const { return !guildId.isEmpty() && !channelId.isEmpty(); }
    };

    enum class Reachability { Unknown, Online, Offline, Unpaired };

    // GET /me/state: the "play for me" session, where the bot finds its
    // owner's voice channel itself (docs/DISCORD_BOT_INSTALL_PLAN.md).
    struct MeState {
        bool active = false;
        bool paused = false;
        QString guildName;
        QString channelName;
        QString trackTitle;
        QString trackArtist;
        // Position in the play order, and the track's index in the list
        // sent with /me/play (they differ when shuffled).
        int index = -1;
        int trackIndex = -1;
        int total = 0;
        bool shuffle = false;
        // How far into the track the bot is, as of this reply.
        int positionMs = 0;
        // The bot's idea of the track length (from the YouTube match when
        // the track came without one); 0 when unknown.
        int durationMs = 0;
    };

    // The bot refuses a longer list (MAX_PLAY_TRACKS in bot/src/validate.js).
    static constexpr int kMaxPlayTracks = 200;
    static constexpr const char *kDefaultAddress = "http://127.0.0.1:7837";

    // The bot is a developer-mode feature: without it no menu, setting or
    // request leads to the bot (Settings, Developer mode).
    static constexpr const char *kDeveloperModeKey = "moodify/settings/developerMode";
    static bool isEnabled();

    explicit DiscordBotClient(QNetworkAccessManager *network, QObject *parent = nullptr);

    QString address() const { return m_address; }
    // Accepts only http(s) URLs with a host; returns false and keeps the old
    // address otherwise.
    bool setAddress(const QString &address);
    bool isPaired() const { return !m_token.isEmpty(); }
    // Last known answer from the bot; Unknown until the first request.
    Reachability reachability() const { return m_reachability; }
    // Lightweight authenticated GET /status -> reachabilityChanged.
    void checkStatus();
    // GET /status with the answer: true when the bot answered and accepts
    // this app's pairing.
    void checkStatus(std::function<void(bool online)> done);

    // The voice channel last chosen from the menu, remembered across runs.
    Target lastTarget() const { return m_lastTarget; }

    void pair(const QString &code);
    // Revokes the token on the bot (best effort) and forgets it locally.
    void unpair();
    void fetchGuilds();
    // Joins `target` (a no-op on the bot if already there) and plays `track`.
    void playIn(const Target &target, const Track &track);
    void pause();
    void resume();
    void skip();
    void leave();

    // The bot joins whatever voice channel its owner is in and plays
    // `tracks` from `startIndex`. Errors arrive as mePlayFailed.
    void playForMe(const QVector<Track> &tracks, int startIndex, bool shuffle = false);
    // Reorders what is left of the current play; the song keeps playing.
    void setMeShuffle(bool on);
    // Plays list track `trackIndex` of the current play now.
    void meJump(int trackIndex);
    // pause, resume, skip, previous or stop for the current "me" play.
    void sendMeCommand(const QString &command);
    void fetchMeState();

    // Pure helpers, unit tested.
    static bool isValidAddress(const QString &address);
    static QNetworkRequest buildRequest(const QUrl &base, const QString &path, const QString &token);
    // The bot's `track` object. YouTube ids go through as-is; for Spotify
    // tracks `spotifyMatchVideoId` is the cached YouTube match, if any.
    // Without an id the bot searches by artist, title and duration.
    static QJsonObject trackPayload(const Track &track, const QString &spotifyMatchVideoId = QString());
    static QVector<Guild> parseGuilds(const QJsonObject &reply);
    // How a reply (HTTP status, 0 when the bot could not be reached)
    // changes what we know about the bot.
    static Reachability reachabilityFor(int httpStatus);
    // announceChannels: {guildId: textChannelId}, sent only when not empty.
    static QJsonObject mePlayPayload(const QVector<Track> &tracks, int startIndex,
                                     const QJsonObject &announceChannels = {},
                                     const QColor &announceColor = {}, bool shuffle = false);
    // The text channel chosen in Settings for each server's now-playing
    // messages; an empty channelId turns a server's messages off.
    static QJsonObject announceChannels();
    static QString announceChannel(const QString &guildId);
    static void setAnnounceChannel(const QString &guildId, const QString &channelId);
    // The bar colour of those messages; baby pink until changed.
    static QColor announceColor();
    static void setAnnounceColor(const QColor &color);
    static MeState parseMeState(const QJsonObject &reply);

signals:
    void pairingFinished(bool ok, const QString &message);
    void guildsReady(const QVector<moodify::DiscordBotClient::Guild> &guilds);
    void guildsFailed(const QString &message);
    void reachabilityChanged(moodify::DiscordBotClient::Reachability reachability);
    // One-line outcome of a command, for the status bar.
    void statusMessage(const QString &message);
    void meStateChanged(const moodify::DiscordBotClient::MeState &state);
    // Every playForMe() is answered by one of these two; mePlayStarted
    // comes just before its meStateChanged.
    void mePlayStarted();
    void mePlayFailed(const QString &message);

private:
    using Handler = std::function<void(const QJsonObject &body)>;
    using ErrorHandler = std::function<void(const QString &message)>;
    void post(const QString &path, const QJsonObject &body, Handler onOk, ErrorHandler onError = {});
    void get(const QString &path, Handler onOk, ErrorHandler onError = {});
    void finish(QNetworkReply *reply, const Handler &onOk, const ErrorHandler &onError);
    void sendGuildCommand(const QString &command, const QString &doneMessage);
    void setLastTarget(const Target &target);
    void clearToken();
    void setReachability(Reachability reachability);

    QNetworkAccessManager *m_net = nullptr;
    QString m_address;
    QString m_token;
    Target m_lastTarget;
    Reachability m_reachability = Reachability::Unknown;
};

} // namespace moodify
