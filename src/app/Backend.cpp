#include "Backend.h"

#ifdef MOODIFY_ARCH_MODULES
#include "ArchModuleManager.h"
#endif

#include "AiClient.h"
#include "AlbumClient.h"
#include "CountryChartClient.h"
#include "DeezerAlbumClient.h"
#include "DiscordRichPresence.h"
#include "DiagnosticsReporter.h"
#include "DownloadManager.h"
#include "LocalLibrary.h"
#include "JamendoClient.h"
#include "LyricsClient.h"
#include "LyricaClient.h"
#include "MetadataClient.h"
#include "NotificationService.h"
#include "PodcastClient.h"
#include "RadioBrowserClient.h"
#include "RecommendationClient.h"
#include "Player.h"
#include "DiscordBotClient.h"
#include "DiscordRemote.h"
#include "BotInstaller.h"
#include "ScrobbleClient.h"
#include "SecureTokenStore.h"
#include "TogetherSession.h"
#include "SpotifyClient.h"
#include "SpotifyDownloader.h"
#include "UpdateChecker.h"
#include "YtDlp.h"
#include "YouTubeClient.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QSettings>
#include <QStandardPaths>



namespace moodify {
Backend *Backend::instance()
{
    static Backend *backend = new Backend(QCoreApplication::instance());
    return backend;
}

Backend::Backend(QObject *parent)
    : QObject(parent)
{
    QElapsedTimer backendTimer;
    backendTimer.start();
    const bool backendTiming = qEnvironmentVariableIsSet("MOODIFY_PROFILE_TIMING");
    const auto markBackend = [&backendTimer, backendTiming](const char *phase) {
        if (backendTiming)
            qInfo() << "[startup][Backend]" << phase << backendTimer.elapsed() << "ms";
    };
    m_network = new QNetworkAccessManager(this);
    // HTTP disk cache for the shared-NAM metadata/lyrics clients
    // (Spotify/YouTube/artwork keep their own managers, uncached).
    auto *diskCache = new QNetworkDiskCache(this);
    diskCache->setCacheDirectory(
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/network"));
    diskCache->setMaximumCacheSize(50 * 1024 * 1024);
    m_network->setCache(diskCache);
    markBackend("network + disk cache");
    m_ytdlp = new YtDlp(this);
    markBackend("YtDlp");
    markBackend("Player (lazy)");
    m_spotify = new SpotifyClient(this);
    m_downloader = new SpotifyDownloader(this);
    m_youtube = new YouTubeClient(this);
    m_lyrics = new LyricsClient(m_network, this);
    m_metadata = new MetadataClient(m_network, this);
    m_lyrica = new LyricaClient(m_network, this);
    {
        const QSettings settings;
        m_lyrica->setBaseUrl(settings.value(QStringLiteral("moodify/lyrica/baseUrl"),
                                            QStringLiteral("http://127.0.0.1:9999"))
                                 .toString());
        m_lyrica->setApiKey(
            SecureTokenStore::readSecret(QStringLiteral("moodify/lyrica/apiKey")));
        m_lyrica->setTranslate(
            settings.value(QStringLiteral("moodify/lyrica/translate"), false).toBool());
        m_lyrica->setRomanize(
            settings.value(QStringLiteral("moodify/lyrica/romanize"), false).toBool());
        m_lyrica->setTargetLanguage(
            settings.value(QStringLiteral("moodify/lyrica/language"),
                           QStringLiteral("en"))
                .toString());
    }
    markBackend("spotify/youtube/lyrics/metadata/lyrica + lyrica settings");
    m_countryChart = new CountryChartClient(m_network, this);
    m_albumClient = new AlbumClient(m_network, this);
    m_deezerAlbumClient = new DeezerAlbumClient(m_network, this);
    m_jamendo = new JamendoClient(m_network, this);
    m_radioBrowser = new RadioBrowserClient(m_network, this);
    m_updateChecker = new UpdateChecker(m_network, this);
    m_notifications = new NotificationService(m_network, this);
    m_scrobbler = new ScrobbleClient(m_network, this);
    m_discordBot = new DiscordBotClient(m_network, this);
    m_discordBot->checkStatus();
    m_discordRemote = new DiscordRemote(m_discordBot, this);
    m_botInstaller = new BotInstaller(this);
    m_ai = new AiClient(m_network, this);
    markBackend("remaining clients");
#ifdef MOODIFY_ARCH_MODULES
    // Custom .arch JS modules (Android parity): LyricsClient's
    // fetch() consults this before the provider waterfall. Kept as a
    // Backend member so Settings can list/import/reload modules.
    m_archModules = new ArchModuleManager(m_network, this);
    m_lyrics->setArchModuleManager(m_archModules);
#endif
}

Player *Backend::player()
{
    if (!m_player)
        m_player = new Player(this);
    return m_player;
}

DownloadManager *Backend::downloads()
{
    if (!m_downloads)
        m_downloads = new DownloadManager(LocalLibrary::instance(), this);
    return m_downloads;
}

PodcastClient *Backend::podcasts()
{
    if (!m_podcasts)
        m_podcasts = new PodcastClient(LocalLibrary::instance(), this);
    return m_podcasts;
}

DiagnosticsReporter *Backend::diagnostics()
{
    if (!m_diagnostics)
        m_diagnostics = new DiagnosticsReporter(m_network, LocalLibrary::instance(), this);
    return m_diagnostics;
}

RecommendationClient *Backend::recommendations()
{
    if (!m_recommendations)
        m_recommendations = new RecommendationClient(m_network, this);
    return m_recommendations;
}

DiscordRichPresence *Backend::discord()
{
    if (!m_discord) {
        m_discord = new DiscordRichPresence(this);
        QSettings settings;
        m_discord->setApplicationId(
            settings.value(QStringLiteral("discord/applicationId")).toString());
        // Default true to match the Settings toggle's default
        // (bindToggle): with setupDone already present but the enabled
        // key absent, false here showed toggle-on/actually-off.
        bool enabled = settings.value(QStringLiteral("discord/enabled"), true).toBool();
        if (!settings.contains(QStringLiteral("moodify/discordSetupDone"))) {
            enabled = true;
            settings.setValue(QStringLiteral("discord/enabled"), true);
            settings.setValue(QStringLiteral("moodify/discordSetupDone"), true);
            qInfo() << "Discord RPC: setup enabled - add your Application ID in Settings "
                       "to show what's playing";
        }
        m_discord->setEnabled(enabled);
        connect(m_discord, &DiscordRichPresence::joinRequested, this,
                &Backend::discordJoinRequested);
    }
    return m_discord;
}

TogetherSession *Backend::together()
{
    if (!m_together) {
        m_together = new TogetherSession(m_network, this);
        // Discord Listen Along: advertise the active room's code in
        // the presence (secrets.join) and route join clicks back into
        // Together. The secret is "moodify-together:<join code>".
        connect(m_together, &TogetherSession::stateChanged, this, [this] {
            const QString secret = m_together->isActive() && !m_together->sessionCode().isEmpty()
                ? QStringLiteral("moodify-together:") + m_together->sessionCode()
                : QString();
            const int partySize = qMax(1, m_together->participants().size());
            discord()->setJoinSecret(secret, m_together->sessionId(), partySize);
        });
        connect(discord(), &DiscordRichPresence::joinSecretReceived, this,
                [this](const QString &secret) {
                    QString code = secret;
                    const QString prefix = QStringLiteral("moodify-together:");
                    if (code.startsWith(prefix))
                        code = code.mid(prefix.size());
                    code = code.trimmed().toUpper();
                    if (code.isEmpty() || code == m_together->sessionCode())
                        return;
                    qInfo() << "Discord RPC: joining a Together room via Listen Along";
                    m_together->joinWithCode(code);
                });
    }
    return m_together;
}

} // namespace moodify

