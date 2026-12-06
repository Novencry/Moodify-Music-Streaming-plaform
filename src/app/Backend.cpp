#include "Backend.h"

#include "AlbumClient.h"
#include "CountryChartClient.h"
#include "DeezerAlbumClient.h"
#include "DiscordRichPresence.h"
#include "JamendoClient.h"
#include "LyricsClient.h"
#include "LyricaClient.h"
#include "MetadataClient.h"
#include "Player.h"
#include "SpotifyClient.h"
#include "YtDlp.h"
#include "YouTubeClient.h"

#include <QCoreApplication>
#include <QNetworkAccessManager>
#include <QSettings>



namespace moodify {
Backend *Backend::instance()
{
    static Backend *backend = new Backend(QCoreApplication::instance());
    return backend;
}

Backend::Backend(QObject *parent)
    : QObject(parent)
{
    m_network = new QNetworkAccessManager(this);
    m_ytdlp = new YtDlp(this);
    m_player = new Player(this);
    m_spotify = new SpotifyClient(this);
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
            settings.value(QStringLiteral("moodify/lyrica/apiKey"), QString()).toString());
    }
    m_countryChart = new CountryChartClient(m_network, this);
    m_albumClient = new AlbumClient(m_network, this);
    m_deezerAlbumClient = new DeezerAlbumClient(m_network, this);
    m_jamendo = new JamendoClient(m_network, this);

    m_discord = new DiscordRichPresence(this);
    {
        QSettings settings;
        m_discord->setApplicationId(
            settings.value(QStringLiteral("discord/applicationId")).toString());
        bool enabled = settings.value(QStringLiteral("discord/enabled"), false).toBool();
        if (!settings.contains(QStringLiteral("moodify/discordSetupDone"))) {


            enabled = true;
            settings.setValue(QStringLiteral("discord/enabled"), true);
            settings.setValue(QStringLiteral("moodify/discordSetupDone"), true);
            qInfo() << "Discord RPC: setup enabled - add your Application ID in Settings "
                       "to show what's playing";
        }
        m_discord->setEnabled(enabled);
    }
}

} // namespace moodify

