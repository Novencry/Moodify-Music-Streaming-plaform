#pragma once

#include <QObject>
#include <QString>
#include <QVector>



class QNetworkAccessManager;
namespace moodify {
class YtDlp;
class Player;
class SpotifyClient;
class SpotifyDownloader;
class YouTubeClient;
class ArchModuleManager;
class LyricsClient;
class LyricaClient;
class MetadataClient;
class PodcastClient;
class RecommendationClient;
class AlbumClient;
class CountryChartClient;
class DeezerAlbumClient;
class DiagnosticsReporter;
class DiscordRichPresence;
class DownloadManager;
class JamendoClient;
class RadioBrowserClient;
class UpdateChecker;
class NotificationService;
class ScrobbleClient;
class DiscordBotClient;
class DiscordRemote;
class BotInstaller;
class AiClient;
class TogetherSession;


struct RemotePlaylist {
    QString id;
    QString name;
    QString owner;
    int trackCount = 0;
    QString imageUrl;
};




class Backend : public QObject
{
    Q_OBJECT
public:
    static Backend *instance();

    YtDlp *ytdlp() const { return m_ytdlp; }
    // Lazily constructed on first use (creating the QMediaPlayer-backed
    // Player costs ~90 ms): startup must not pay it before first paint.
    Player *player();
    // The Player if it has been created already, else nullptr. For
    // peek-only call sites that must not force creation at startup.
    Player *existingPlayer() const { return m_player; }
    SpotifyClient *spotify() const { return m_spotify; }
    SpotifyDownloader *downloader() const { return m_downloader; }
    YouTubeClient *youtube() const { return m_youtube; }
    LyricsClient *lyrics() const { return m_lyrics; }
    // .arch JS modules manager; nullptr in builds without Qt Qml.
    ArchModuleManager *archModules() const { return m_archModules; }
    MetadataClient *metadata() const { return m_metadata; }
    LyricaClient *lyrica() const { return m_lyrica; }
    // Lazily constructed (with its settings setup) on first use, so
    // startup doesn't pay for RPC setup before the first frame.
    DiscordRichPresence *discord();
    // Offline-download queue over the audio cache (lazy, like discord()).
    DownloadManager *downloads();
    // RSS podcast subscriptions (lazy, like discord()).
    PodcastClient *podcasts();
    // Crash reporting (lazy, like discord()).
    DiagnosticsReporter *diagnostics();
    // Keyless recommendation feeds (Deezer radio / iTunes search) for
    // Discover Weekly (lazy, like discord()).
    RecommendationClient *recommendations();
    CountryChartClient *countryChart() const { return m_countryChart; }
    AlbumClient *albumClient() const { return m_albumClient; }
    DeezerAlbumClient *deezerAlbumClient() const { return m_deezerAlbumClient; }
    JamendoClient *jamendo() const { return m_jamendo; }
    // Live radio stations (radio-browser.info, keyless).
    RadioBrowserClient *radioBrowser() const { return m_radioBrowser; }
    UpdateChecker *updateChecker() const { return m_updateChecker; }
    NotificationService *notifications() const { return m_notifications; }
    ScrobbleClient *scrobbler() const { return m_scrobbler; }
    // Self-hosted voice bot (bot/); only commands, never audio.
    DiscordBotClient *discordBot() const { return m_discordBot; }
    // Moodify as the bot's remote for one play (starts it on demand).
    DiscordRemote *discordRemote() const { return m_discordRemote; }
    // Installs the embedded bot on demand (Settings > Install bot).
    BotInstaller *botInstaller() const { return m_botInstaller; }
    // Groq cloud AI (DJ lines, mix reranking; lazy
    // configuration from QSettings/SecureTokenStore in its ctor).
    AiClient *ai() const { return m_ai; }
    // Together listening sessions (lazy, like discord()).
    TogetherSession *together();
    QNetworkAccessManager *network() const { return m_network; }

signals:
    // A Discord user asked to join the listening session; the main
    // window asks the host and answers through discord()->replyJoinRequest().
    void discordJoinRequested(const QString &userId, const QString &username);

private:
    explicit Backend(QObject *parent = nullptr);

    QNetworkAccessManager *m_network = nullptr;
    YtDlp *m_ytdlp = nullptr;
    Player *m_player = nullptr;
    SpotifyClient *m_spotify = nullptr;
    SpotifyDownloader *m_downloader = nullptr;
    YouTubeClient *m_youtube = nullptr;
    LyricsClient *m_lyrics = nullptr;
    ArchModuleManager *m_archModules = nullptr;
    MetadataClient *m_metadata = nullptr;
    LyricaClient *m_lyrica = nullptr;
    DiscordRichPresence *m_discord = nullptr;
    DownloadManager *m_downloads = nullptr;
    PodcastClient *m_podcasts = nullptr;
    DiagnosticsReporter *m_diagnostics = nullptr;
    RecommendationClient *m_recommendations = nullptr;
    CountryChartClient *m_countryChart = nullptr;
    AlbumClient *m_albumClient = nullptr;
    DeezerAlbumClient *m_deezerAlbumClient = nullptr;
    JamendoClient *m_jamendo = nullptr;
    RadioBrowserClient *m_radioBrowser = nullptr;
    UpdateChecker *m_updateChecker = nullptr;
    NotificationService *m_notifications = nullptr;
    ScrobbleClient *m_scrobbler = nullptr;
    DiscordBotClient *m_discordBot = nullptr;
    DiscordRemote *m_discordRemote = nullptr;
    BotInstaller *m_botInstaller = nullptr;
    AiClient *m_ai = nullptr;
    TogetherSession *m_together = nullptr;
};

} // namespace moodify

