#include "DiscordBotClient.h"

#include "SecureTokenStore.h"
#include "SpotifyTrackResolver.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QUrlQuery>

namespace moodify {
namespace {
const QString kAddressKey = QStringLiteral("moodify/discordBot/address");
const QString kTokenKey = QStringLiteral("moodify/discordBot/pairingToken");
const QString kGuildKey = QStringLiteral("moodify/discordBot/guildId");
const QString kChannelKey = QStringLiteral("moodify/discordBot/channelId");
const QString kChannelNameKey = QStringLiteral("moodify/discordBot/channelName");
constexpr int kTimeoutMs = 20000;
// /join waits for the voice connection and /play may search YouTube and
// wait for the first audio bytes (bot worst case: 30 s search + 2 x 25 s).
constexpr int kSlowTimeoutMs = 90000;

bool isYouTubeId(const QString &id)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9_-]{11}$"));
    return pattern.match(id).hasMatch();
}
} // namespace

DiscordBotClient::DiscordBotClient(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_net(network)
{
    const QSettings settings;
    const QString stored = settings.value(kAddressKey).toString();
    m_address = isValidAddress(stored) ? stored : QString::fromLatin1(kDefaultAddress);
    m_token = SecureTokenStore::readSecret(kTokenKey);
    m_lastTarget = {settings.value(kGuildKey).toString(), settings.value(kChannelKey).toString(),
                    settings.value(kChannelNameKey).toString()};
}

bool DiscordBotClient::isEnabled()
{
    return QSettings().value(QLatin1String(kDeveloperModeKey), false).toBool();
}

bool DiscordBotClient::isValidAddress(const QString &address)
{
    const QUrl url(address.trimmed(), QUrl::StrictMode);
    return url.isValid() && !url.host().isEmpty()
           && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"))
           && url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment();
}

bool DiscordBotClient::setAddress(const QString &address)
{
    QString trimmed = address.trimmed();
    while (trimmed.endsWith(QLatin1Char('/')))
        trimmed.chop(1);
    if (!isValidAddress(trimmed))
        return false;
    if (trimmed != m_address) {
        m_address = trimmed;
        QSettings().setValue(kAddressKey, m_address);
    }
    return true;
}

QNetworkRequest DiscordBotClient::buildRequest(const QUrl &base, const QString &path, const QString &token)
{
    QUrl url = base;
    QString basePath = url.path();
    while (basePath.endsWith(QLatin1Char('/')))
        basePath.chop(1);
    const int queryStart = path.indexOf(QLatin1Char('?'));
    url.setPath(basePath + (queryStart < 0 ? path : path.left(queryStart)));
    if (queryStart >= 0)
        url.setQuery(QUrlQuery(path.mid(queryStart + 1)));

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    if (!token.isEmpty())
        request.setRawHeader("Authorization", "Bearer " + token.toUtf8());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    const bool slow = path.startsWith(QLatin1String("/join")) || path.startsWith(QLatin1String("/play"))
                      || path.startsWith(QLatin1String("/me/play"));
    request.setTransferTimeout(slow ? kSlowTimeoutMs : kTimeoutMs);
    return request;
}

QJsonObject DiscordBotClient::trackPayload(const Track &track, const QString &spotifyMatchVideoId)
{
    QJsonObject payload;
    QString videoId;
    if (track.source == TrackSource::YouTube && isYouTubeId(track.id))
        videoId = track.id;
    else if (track.source == TrackSource::Spotify && isYouTubeId(spotifyMatchVideoId))
        videoId = spotifyMatchVideoId;
    if (!videoId.isEmpty())
        payload.insert(QStringLiteral("youtubeId"), videoId);
    if (!track.title.isEmpty())
        payload.insert(QStringLiteral("title"), track.title.left(200));
    if (!track.artist.isEmpty())
        payload.insert(QStringLiteral("artist"), track.artist.left(200));
    if (track.durationSec > 0)
        payload.insert(QStringLiteral("durationSec"), track.durationSec);
    return payload;
}

QVector<DiscordBotClient::Guild> DiscordBotClient::parseGuilds(const QJsonObject &reply)
{
    QVector<Guild> guilds;
    for (const QJsonValue &guildValue : reply.value(QStringLiteral("guilds")).toArray()) {
        const QJsonObject object = guildValue.toObject();
        Guild guild{object.value(QStringLiteral("id")).toString(),
                    object.value(QStringLiteral("name")).toString(),
                    object.value(QStringLiteral("allowed")).toBool(true), {}, {}};
        if (guild.id.isEmpty())
            continue;
        const auto readChannels = [&object](const QString &key, QVector<VoiceChannel> &into) {
            for (const QJsonValue &channelValue : object.value(key).toArray()) {
                const QJsonObject channel = channelValue.toObject();
                const QString id = channel.value(QStringLiteral("id")).toString();
                if (!id.isEmpty())
                    into.append({id, channel.value(QStringLiteral("name")).toString()});
            }
        };
        readChannels(QStringLiteral("voiceChannels"), guild.voiceChannels);
        readChannels(QStringLiteral("textChannels"), guild.textChannels);
        guilds.append(guild);
    }
    return guilds;
}

DiscordBotClient::Reachability DiscordBotClient::reachabilityFor(int httpStatus)
{
    if (httpStatus >= 200 && httpStatus < 300)
        return Reachability::Online;
    if (httpStatus == 401)
        return Reachability::Unpaired;
    if (httpStatus == 0 || httpStatus >= 500)
        return Reachability::Offline;
    // Any other answer (400, 403, 409...) still came from a running bot.
    return Reachability::Online;
}

void DiscordBotClient::setReachability(Reachability reachability)
{
    if (reachability == m_reachability)
        return;
    m_reachability = reachability;
    emit reachabilityChanged(reachability);
}

void DiscordBotClient::checkStatus()
{
    if (!isEnabled())
        return;
    if (!isPaired()) {
        setReachability(Reachability::Unpaired);
        return;
    }
    get(QStringLiteral("/status"), [](const QJsonObject &) {}, [](const QString &) {});
}

void DiscordBotClient::finish(QNetworkReply *reply, const Handler &onOk, const ErrorHandler &onError)
{
    reply->deleteLater();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QJsonObject body = QJsonDocument::fromJson(reply->readAll()).object();
    const QString path = reply->url().path();
    const bool isPairRequest = path.endsWith(QLatin1String("/pair"));
    const bool isUnpairRequest = path.endsWith(QLatin1String("/unpair"));
    const bool timedOut = status == 0
                          && (reply->error() == QNetworkReply::OperationCanceledError
                              || reply->error() == QNetworkReply::TimeoutError);
    if (!isUnpairRequest && !timedOut && !(isPairRequest && status == 401))
        setReachability(reachabilityFor(status));

    if (reply->error() == QNetworkReply::NoError && status >= 200 && status < 300) {
        onOk(body);
        return;
    }

    QString message = body.value(QStringLiteral("error")).toString();
    if (status == 401 && !isPairRequest) {
        clearToken();
        message = tr("The Discord bot no longer accepts this app. Pair again in Settings.");
    } else if (message.isEmpty() && timedOut) {
        message = tr("The Discord bot did not answer in time. It may still be working on it.");
    } else if (message.isEmpty()) {
        message = status == 0 ? tr("Discord bot offline: nothing answered at %1.").arg(m_address)
                              : tr("The Discord bot answered with HTTP %1.").arg(status);
    }
    if (onError)
        onError(message);
    else
        emit statusMessage(message);
}

void DiscordBotClient::post(const QString &path, const QJsonObject &body, Handler onOk, ErrorHandler onError)
{
    if (!m_net)
        return;
    QNetworkReply *reply = m_net->post(buildRequest(QUrl(m_address), path, m_token),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, onOk = std::move(onOk), onError = std::move(onError)] {
                finish(reply, onOk, onError);
            });
}

void DiscordBotClient::get(const QString &path, Handler onOk, ErrorHandler onError)
{
    if (!m_net)
        return;
    QNetworkReply *reply = m_net->get(buildRequest(QUrl(m_address), path, m_token));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, onOk = std::move(onOk), onError = std::move(onError)] {
                finish(reply, onOk, onError);
            });
}

void DiscordBotClient::pair(const QString &code)
{
    const QString previousToken = m_token;
    m_token.clear();
    post(
        QStringLiteral("/pair"), {{QStringLiteral("code"), code.trimmed()}},
        [this](const QJsonObject &body) {
            const QString token = body.value(QStringLiteral("token")).toString();
            if (token.isEmpty()) {
                emit pairingFinished(false, tr("The bot did not return a pairing token."));
                return;
            }
            m_token = token;
            SecureTokenStore::writeSecret(kTokenKey, m_token);
            emit pairingFinished(true, tr("Paired with the Discord bot."));
        },
        [this, previousToken](const QString &message) {
            if (m_token.isEmpty())
                m_token = previousToken;
            emit pairingFinished(false, message);
        });
}

void DiscordBotClient::unpair()
{
    if (isPaired())
        post(QStringLiteral("/unpair"), {}, [](const QJsonObject &) {}, [](const QString &) {});
    clearToken();
    setLastTarget({});
}

void DiscordBotClient::clearToken()
{
    m_token.clear();
    SecureTokenStore::removeSecret(kTokenKey);
    setReachability(Reachability::Unpaired);
}

void DiscordBotClient::setLastTarget(const Target &target)
{
    m_lastTarget = target;
    QSettings settings;
    settings.setValue(kGuildKey, target.guildId);
    settings.setValue(kChannelKey, target.channelId);
    settings.setValue(kChannelNameKey, target.channelName);
}

void DiscordBotClient::fetchGuilds()
{
    get(QStringLiteral("/guilds"),
        [this](const QJsonObject &body) { emit guildsReady(parseGuilds(body)); },
        [this](const QString &message) { emit guildsFailed(message); });
}

void DiscordBotClient::playIn(const Target &target, const Track &track)
{
    if (!target.isValid() || !isPaired())
        return;
    setLastTarget(target);

    QString spotifyMatch;
    if (track.source == TrackSource::Spotify)
        spotifyMatch = SpotifyTrackResolver::cachedMatch(track.id, track.durationSec).videoId;
    const QJsonObject trackJson = trackPayload(track, spotifyMatch);
    const QString title = track.title;

    emit statusMessage(tr("Sending \"%1\" to Discord...").arg(title));
    post(QStringLiteral("/join"),
         {{QStringLiteral("guildId"), target.guildId}, {QStringLiteral("channelId"), target.channelId}},
         [this, target, trackJson, title](const QJsonObject &) {
             post(QStringLiteral("/play"),
                  {{QStringLiteral("guildId"), target.guildId}, {QStringLiteral("track"), trackJson}},
                  [this, target, title](const QJsonObject &) {
                      emit statusMessage(target.channelName.isEmpty()
                                             ? tr("Playing \"%1\" in Discord").arg(title)
                                             : tr("Playing \"%1\" in %2").arg(title, target.channelName));
                  });
         });
}

void DiscordBotClient::sendGuildCommand(const QString &command, const QString &doneMessage)
{
    if (!m_lastTarget.isValid() || !isPaired())
        return;
    post(QLatin1Char('/') + command, {{QStringLiteral("guildId"), m_lastTarget.guildId}},
         [this, doneMessage](const QJsonObject &) { emit statusMessage(doneMessage); });
}

void DiscordBotClient::checkStatus(std::function<void(bool online)> done)
{
    if (!isPaired()) {
        setReachability(Reachability::Unpaired);
        done(false);
        return;
    }
    get(QStringLiteral("/status"), [done](const QJsonObject &) { done(true); },
        [done](const QString &) { done(false); });
}

namespace {
const QString kAnnounceKey = QStringLiteral("moodify/discordBot/announceChannels");
const QString kAnnounceColorKey = QStringLiteral("moodify/discordBot/announceColor");
constexpr QRgb kDefaultAnnounceColor = 0xf4c2c2; // baby pink
const QRegularExpression &discordId()
{
    static const QRegularExpression pattern(QStringLiteral("^\\d{17,20}$"));
    return pattern;
}
} // namespace

QJsonObject DiscordBotClient::announceChannels()
{
    QJsonObject channels;
    const QVariantMap saved = QSettings().value(kAnnounceKey).toMap();
    for (auto it = saved.cbegin(); it != saved.cend(); ++it) {
        const QString channelId = it.value().toString();
        if (discordId().match(it.key()).hasMatch() && discordId().match(channelId).hasMatch())
            channels.insert(it.key(), channelId);
    }
    return channels;
}

QString DiscordBotClient::announceChannel(const QString &guildId)
{
    return announceChannels().value(guildId).toString();
}

void DiscordBotClient::setAnnounceChannel(const QString &guildId, const QString &channelId)
{
    if (!discordId().match(guildId).hasMatch())
        return;
    QSettings settings;
    QVariantMap saved = settings.value(kAnnounceKey).toMap();
    if (discordId().match(channelId).hasMatch())
        saved.insert(guildId, channelId);
    else
        saved.remove(guildId);
    settings.setValue(kAnnounceKey, saved);
}

QColor DiscordBotClient::announceColor()
{
    const QColor saved(QSettings().value(kAnnounceColorKey).toString());
    return saved.isValid() ? saved : QColor::fromRgb(kDefaultAnnounceColor);
}

void DiscordBotClient::setAnnounceColor(const QColor &color)
{
    if (color.isValid())
        QSettings().setValue(kAnnounceColorKey, color.name(QColor::HexRgb));
}

QJsonObject DiscordBotClient::mePlayPayload(const QVector<Track> &tracks, int startIndex,
                                            const QJsonObject &announceChannels, const QColor &announceColor,
                                            bool shuffle)
{
    QJsonArray list;
    for (const Track &track : tracks) {
        if (list.size() >= kMaxPlayTracks)
            break;
        QString spotifyMatch;
        if (track.source == TrackSource::Spotify)
            spotifyMatch = SpotifyTrackResolver::cachedMatch(track.id, track.durationSec).videoId;
        list.append(trackPayload(track, spotifyMatch));
    }
    QJsonObject payload{{QStringLiteral("tracks"), list},
                        {QStringLiteral("startIndex"), qBound(0, startIndex, qMax(0, int(list.size()) - 1))}};
    if (!announceChannels.isEmpty())
        payload.insert(QStringLiteral("announceChannels"), announceChannels);
    if (announceColor.isValid())
        payload.insert(QStringLiteral("announceColor"), int(announceColor.rgb() & 0xffffff));
    if (shuffle)
        payload.insert(QStringLiteral("shuffle"), true);
    return payload;
}

DiscordBotClient::MeState DiscordBotClient::parseMeState(const QJsonObject &reply)
{
    MeState state;
    state.active = reply.value(QStringLiteral("active")).toBool();
    state.paused = reply.value(QStringLiteral("paused")).toBool();
    state.guildName = reply.value(QStringLiteral("guildName")).toString();
    state.channelName = reply.value(QStringLiteral("channelName")).toString();
    state.index = reply.value(QStringLiteral("index")).toInt(-1);
    // Bots before 0.3 play in list order and send no trackIndex.
    state.trackIndex = reply.value(QStringLiteral("trackIndex")).toInt(state.index);
    state.total = reply.value(QStringLiteral("total")).toInt();
    state.shuffle = reply.value(QStringLiteral("shuffle")).toBool();
    state.positionMs = qMax(0, reply.value(QStringLiteral("positionMs")).toInt());
    state.durationMs = qMax(0, reply.value(QStringLiteral("durationMs")).toInt());
    const QJsonObject track = reply.value(QStringLiteral("track")).toObject();
    state.trackTitle = track.value(QStringLiteral("title")).toString();
    state.trackArtist = track.value(QStringLiteral("artist")).toString();
    return state;
}

void DiscordBotClient::playForMe(const QVector<Track> &tracks, int startIndex, bool shuffle)
{
    if (tracks.isEmpty() || !isPaired())
        return;
    post(QStringLiteral("/me/play"), mePlayPayload(tracks, startIndex, announceChannels(), announceColor(), shuffle),
         [this](const QJsonObject &body) {
             emit mePlayStarted();
             emit meStateChanged(parseMeState(body));
         },
         [this](const QString &message) { emit mePlayFailed(message); });
}

void DiscordBotClient::sendMeCommand(const QString &command)
{
    static const QStringList allowed = {QStringLiteral("pause"), QStringLiteral("resume"),
                                        QStringLiteral("skip"), QStringLiteral("previous"),
                                        QStringLiteral("stop")};
    if (!allowed.contains(command) || !isPaired())
        return;
    post(QStringLiteral("/me/") + command, {},
         [this](const QJsonObject &body) { emit meStateChanged(parseMeState(body)); },
         [this](const QString &message) { emit statusMessage(message); });
}

void DiscordBotClient::setMeShuffle(bool on)
{
    if (!isPaired())
        return;
    post(QStringLiteral("/me/shuffle"), {{QStringLiteral("on"), on}},
         [this](const QJsonObject &body) { emit meStateChanged(parseMeState(body)); },
         [this](const QString &message) { emit statusMessage(message); });
}

void DiscordBotClient::meJump(int trackIndex)
{
    if (!isPaired() || trackIndex < 0)
        return;
    post(QStringLiteral("/me/jump"), {{QStringLiteral("trackIndex"), trackIndex}},
         [this](const QJsonObject &body) { emit meStateChanged(parseMeState(body)); },
         [this](const QString &message) { emit statusMessage(message); });
}

void DiscordBotClient::fetchMeState()
{
    if (!isPaired())
        return;
    get(QStringLiteral("/me/state"),
        [this](const QJsonObject &body) { emit meStateChanged(parseMeState(body)); },
        // An unreachable bot has ended its play (it exits when done).
        [this](const QString &) { emit meStateChanged(MeState{}); });
}

void DiscordBotClient::pause() { sendGuildCommand(QStringLiteral("pause"), tr("Discord bot paused")); }
void DiscordBotClient::resume() { sendGuildCommand(QStringLiteral("resume"), tr("Discord bot resumed")); }
void DiscordBotClient::skip() { sendGuildCommand(QStringLiteral("skip"), tr("Discord bot skipped")); }
void DiscordBotClient::leave() { sendGuildCommand(QStringLiteral("leave"), tr("Discord bot left the voice channel")); }

} // namespace moodify
