#pragma once

#include "Track.h"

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
        // In ALLOWED_GUILD_IDS; only allowed servers list voice channels.
        bool allowed = true;
        QVector<VoiceChannel> voiceChannels;
    };
    struct Target {
        QString guildId;
        QString channelId;
        QString channelName;
        bool isValid() const { return !guildId.isEmpty() && !channelId.isEmpty(); }
    };

    enum class Reachability { Unknown, Online, Offline, Unpaired };

    static constexpr const char *kDefaultAddress = "http://127.0.0.1:7837";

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

signals:
    void pairingFinished(bool ok, const QString &message);
    void guildsReady(const QVector<moodify::DiscordBotClient::Guild> &guilds);
    void guildsFailed(const QString &message);
    void reachabilityChanged(moodify::DiscordBotClient::Reachability reachability);
    // One-line outcome of a command, for the status bar.
    void statusMessage(const QString &message);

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
