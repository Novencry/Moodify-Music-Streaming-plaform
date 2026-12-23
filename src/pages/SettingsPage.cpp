#include "SettingsPage.h"
#include "AppContext.h"

#include "AiClient.h"
#include "Backend.h"
#include "DiagnosticsReporter.h"
#include "DiscordRemote.h"
#include "DiscordBotClient.h"
#include "DiscordRichPresence.h"
#include "LocalFileImporter.h"
#include "LocalLibrary.h"
#include "BackupService.h"
#include "DownloadManager.h"
#include "ModalDialog.h"
#include "ScrobbleClient.h"
#include "ShortcutSettings.h"
#include "UpdateChecker.h"
#include "LyricaClient.h"
#include "Player.h"
#include "PlayerController.h"
#include "SecureTokenStore.h"
#include "UserProfile.h"
#include "SpotifyClient.h"
#include "SpotifyDownloader.h"
#include "Theme.h"
#include "ToggleSwitch.h"
#include "YtDlp.h"
#include "YouTubeClient.h"

#ifdef MOODIFY_ARCH_MODULES
#include "ArchModuleManager.h"
#endif

#include <QTimer>
#include <QScrollBar>
#include <QPropertyAnimation>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QKeySequenceEdit>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QStandardPaths>
#include <QTextStream>
#include <QVBoxLayout>

#include <memory>

#include <functional>


using namespace moodify;
namespace {


void bindCombo(QComboBox *combo, const QString &key)
{
    QSettings settings;
    const int index = settings.value(key, combo->currentIndex()).toInt();
    if (index >= 0 && index < combo->count())
        combo->setCurrentIndex(index);
    QObject::connect(combo, &QComboBox::currentIndexChanged, combo,
                     [key](int value) { QSettings().setValue(key, value); });
}

void bindToggle(ToggleSwitch *toggle, const QString &key)
{
    QSettings settings;
    // Persist the default on first sight: the toggle's initial state
    // IS the intended default, and writing it makes the stored
    // setting match what consumers read (their own defaults can only
    // diverge for absent keys, toggle-on-but-actually-off).
    if (!settings.contains(key))
        settings.setValue(key, toggle->isChecked());
    toggle->setChecked(settings.value(key, toggle->isChecked()).toBool());
    QObject::connect(toggle, &ToggleSwitch::toggled, toggle,
                     [key](bool value) { QSettings().setValue(key, value); });
}

void bindSlider(QSlider *slider, const QString &key)
{
    QSettings settings;
    slider->setValue(settings.value(key, slider->value()).toInt());
    QObject::connect(slider, &QSlider::valueChanged, slider,
                     [key](int value) { QSettings().setValue(key, value); });
}

}

SettingsPage::SettingsPage(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);

    auto *scroll = new QScrollArea(this);
    Theme::installSmoothScrolling(scroll);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget(scroll);
    auto *outer = new QHBoxLayout(content);
    outer->setContentsMargins(24, 0, 24, 0);
    outer->setSpacing(0);
    outer->addStretch(1);

    auto *columnWidget = new QWidget(content);
    columnWidget->setMaximumWidth(800);
    columnWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_column = new QVBoxLayout(columnWidget);
    m_column->setContentsMargins(16, 24, 16, 32);
    m_column->setSpacing(0);

    auto *title = new QLabel(tr("Settings"), columnWidget);
    title->setObjectName(QStringLiteral("PageTitle"));
    title->setFont(Theme::font(32, QFont::Black));
    m_column->addWidget(title);
    m_column->addSpacing(14);

    m_search = new QLineEdit(columnWidget);
    m_search->setObjectName(QStringLiteral("SettingsSearch"));
    m_search->setPlaceholderText(tr("Search settings"));
    m_search->setClearButtonEnabled(true);
    m_search->addAction(Theme::icon(QStringLiteral("search"), Theme::muted(), 16),
                        QLineEdit::LeadingPosition);
    m_column->addWidget(m_search);
    connect(m_search, &QLineEdit::textChanged, this, &SettingsPage::filterRows);

    m_noResults = new QLabel(tr("No settings match your search."), columnWidget);
    m_noResults->setObjectName(QStringLiteral("MutedLabel"));
    m_noResults->setFont(Theme::font(13));
    m_noResults->hide();
    m_column->addSpacing(8);
    m_column->addWidget(m_noResults);

    addSection(tr("Account"));
    auto *accountControl = new QWidget(columnWidget);
    auto *accountLayout = new QHBoxLayout(accountControl);
    accountLayout->setContentsMargins(0, 0, 0, 0);
    accountLayout->setSpacing(10);
    auto *accountName = new QLabel(accountControl);
    accountName->setObjectName(QStringLiteral("SmallMuted"));
    const auto refreshAccount = [this, accountName] {
        UserProfile *profile = &m_context.userProfile;
        const QString source = !profile->spotifyName().isEmpty()
            ? tr("Spotify profile")
            : tr("Local profile");
        accountName->setText(QStringLiteral("%1 • %2")
                                 .arg(profile->displayName(), source));
    };
    refreshAccount();
    connect(&m_context.userProfile, &UserProfile::profileChanged, this, refreshAccount);
    auto *manage = new QPushButton(tr("Edit profile"), accountControl);
    manage->setObjectName(QStringLiteral("OutlinePill"));
    manage->setCursor(Qt::PointingHandCursor);
    connect(manage, &QPushButton::clicked, this,
            [this] { emit openProfileRequested(); });
    accountLayout->addWidget(accountName);
    accountLayout->addWidget(manage);
    addRow(tr("Account"),
           tr("Your Moodify name, photo and bio, stored on this device"),
           accountControl, QStringLiteral("profile account name edit local spotify"));

    SpotifyClient *spotify = m_context.backend.spotify();
    auto *spotifyControl = new QWidget(columnWidget);
    auto *spotifyLayout = new QHBoxLayout(spotifyControl);
    spotifyLayout->setContentsMargins(0, 0, 0, 0);
    spotifyLayout->setSpacing(10);
    auto *spotifyStatus = new QLabel(spotifyControl);
    spotifyStatus->setObjectName(QStringLiteral("SmallMuted"));
    auto *spotifyButton = new QPushButton(spotifyControl);
    spotifyButton->setObjectName(QStringLiteral("OutlinePill"));
    spotifyButton->setCursor(Qt::PointingHandCursor);
    auto *spotifyReset = new QPushButton(tr("Reset"), spotifyControl);
    spotifyReset->setObjectName(QStringLiteral("OutlinePill"));
    spotifyReset->setCursor(Qt::PointingHandCursor);
    spotifyLayout->addWidget(spotifyStatus);
    spotifyLayout->addWidget(spotifyButton);
    spotifyLayout->addWidget(spotifyReset);
    const auto refreshSpotify = [spotify, spotifyStatus, spotifyButton, spotifyReset] {
        const bool connected = spotify->isAuthenticated();
        spotifyStatus->setText(connected ? tr("Connected")
                                         : spotify->hasClientId()
                                               ? tr("Not connected")
                                               : tr("No Client ID"));
        spotifyButton->setText(connected ? tr("Disconnect")
                                         : tr("Connect"));
        spotifyReset->setEnabled(spotify->hasClientId() || connected);
    };
    refreshSpotify();
    connect(spotifyButton, &QPushButton::clicked, this, [this, spotify, refreshSpotify] {
        if (spotify->isAuthenticated()) {
            spotify->disconnectSpotify();
            refreshSpotify();
            return;
        }
        QString clientId = spotify->clientId();
        if (clientId.isEmpty()) {
            bool ok = false;
            clientId = ModalDialog::getText(
                this, tr("Spotify Client ID"),
                tr("Paste your Spotify app Client ID.\nRedirect URI: "
                   "http://127.0.0.1:8888/callback"),
                QString(), tr("Connect"), &ok);
            if (!ok || clientId.trimmed().isEmpty())
                return;
            spotify->setClientId(clientId.trimmed());
        }
        spotify->beginAuth();
    });
    connect(spotifyReset, &QPushButton::clicked, this, [this, spotify, refreshSpotify] {
        if (!ModalDialog::confirm(
                this, tr("Reset Spotify credentials"),
                tr("Clear the saved Spotify Client ID and sign this device out? "
                   "You will paste the Client ID again on the next Connect."),
                tr("Reset credentials")))
            return;
        spotify->clearCredentials();
        refreshSpotify();
    });
    connect(spotify, &SpotifyClient::authenticated, this, refreshSpotify);
    connect(spotify, &SpotifyClient::authFailed, this,
            [spotifyStatus](const QString &error) { spotifyStatus->setText(error.left(80)); });
    addRow(tr("Spotify account"),
           tr("Sign in to load your playlists, liked songs and search results"),
           spotifyControl, QStringLiteral("spotify connect login oauth client id token"));


    YouTubeClient *youtube = m_context.backend.youtube();
    auto *youtubeControl = new QWidget(columnWidget);
    auto *youtubeLayout = new QHBoxLayout(youtubeControl);
    youtubeLayout->setContentsMargins(0, 0, 0, 0);
    youtubeLayout->setSpacing(10);
    auto *youtubeStatus = new QLabel(youtubeControl);
    youtubeStatus->setObjectName(QStringLiteral("SmallMuted"));
    auto *youtubeButton = new QPushButton(youtubeControl);
    youtubeButton->setObjectName(QStringLiteral("OutlinePill"));
    youtubeButton->setCursor(Qt::PointingHandCursor);
    auto *youtubeReset = new QPushButton(tr("Reset"), youtubeControl);
    youtubeReset->setObjectName(QStringLiteral("OutlinePill"));
    youtubeReset->setCursor(Qt::PointingHandCursor);
    youtubeLayout->addWidget(youtubeStatus);
    youtubeLayout->addWidget(youtubeButton);
    youtubeLayout->addWidget(youtubeReset);
    const auto refreshYouTube = [youtube, youtubeStatus, youtubeButton, youtubeReset] {
        const bool connected = youtube->isAuthenticated();
        youtubeStatus->setText(connected ? tr("Connected")
                                         : youtube->hasCredentials()
                                               ? tr("Not connected")
                                               : tr("No credentials"));
        youtubeButton->setText(connected ? tr("Disconnect")
                                         : tr("Connect"));
        youtubeReset->setEnabled(youtube->hasCredentials() || connected);
    };
    refreshYouTube();
    connect(youtubeButton, &QPushButton::clicked, this, [this, youtube, refreshYouTube] {
        if (youtube->isAuthenticated()) {
            youtube->disconnectYouTube();
            refreshYouTube();
            return;
        }
        if (!youtube->hasCredentials()) {
            bool ok = false;
            const QString clientId = ModalDialog::getText(
                this, tr("Google OAuth"),
                tr("Paste your Google OAuth Desktop app Client ID:"),
                QString(), tr("Continue"), &ok);
            if (!ok || clientId.trimmed().isEmpty())
                return;
            const QString secret = ModalDialog::getText(
                this, tr("Google OAuth"),
                tr("Paste the Client Secret:"), QString(), tr("Connect"), &ok,
                /*password=*/true);
            if (!ok)
                return;
            youtube->setCredentials(clientId.trimmed(), secret.trimmed());
        }
        youtube->beginAuth();
    });
    connect(youtubeReset, &QPushButton::clicked, this, [this, youtube, refreshYouTube] {
        if (!ModalDialog::confirm(
                this, tr("Reset YouTube credentials"),
                tr("Clear the saved Google Client ID and secret and sign this "
                   "device out? You will paste them again on the next Connect."),
                tr("Reset credentials")))
            return;
        youtube->clearCredentials();
        refreshYouTube();
    });
    connect(youtube, &YouTubeClient::authenticated, this, refreshYouTube);
    connect(youtube, &YouTubeClient::authFailed, this,
            [youtubeStatus](const QString &error) { youtubeStatus->setText(error.left(80)); });
    addRow(tr("YouTube account"),
           tr("Sign in to use your YouTube liked videos and subscriptions"),
           youtubeControl, QStringLiteral("youtube google oauth connect account login"));

    addSection(tr("Audio quality"));
    auto *streaming = new QComboBox(columnWidget);
    streaming->addItems({tr("Automatic"), tr("Low"),
                         tr("Normal"), tr("High"),
                         tr("Very High")});
    streaming->setCurrentIndex(4);
    streaming->setFixedWidth(190);
    bindCombo(streaming, QStringLiteral("moodify/settings/streamingQuality"));
    addRow(tr("Streaming quality"),
           tr("Higher quality uses more data"), streaming,
           QStringLiteral("bitrate download bandwidth"));

    auto *normalizeToggle = new ToggleSwitch(columnWidget);
    normalizeToggle->setChecked(true);
    bindToggle(normalizeToggle, QStringLiteral("moodify/settings/normalizeVolume"));
    addRow(tr("Normalize volume"),
           tr("Keep every song at a similar loudness"), normalizeToggle,
           QStringLiteral("loudness level ebu r128"));

    auto *volumeLevel = new QComboBox(columnWidget);
    volumeLevel->addItems({tr("Quiet"), tr("Normal"),
                           tr("Loud")});
    volumeLevel->setCurrentIndex(1);
    volumeLevel->setFixedWidth(190);
    bindCombo(volumeLevel, QStringLiteral("moodify/settings/volumeLevel"));
    addRow(tr("Volume level"), tr("Adjust the target loudness"),
           volumeLevel, QStringLiteral("quiet normal loud"));

    // Normalize/volume-level are live: apply to the player as soon as
    // they change (bind* above persists first, connects run in order).
    // The level only matters while normalization is on.
    // Loudness normalization runs in the ffmpeg DSP pipeline; without
    // ffmpeg the player ignores it, so the controls are disabled
    // instead of saving a setting that cannot take effect.
    const bool dspAvailable = !Player::ffmpegExecutable().isEmpty();
    if (!dspAvailable) {
        const QString reason = tr("Needs ffmpeg, which was not found on this PC");
        normalizeToggle->setEnabled(false);
        normalizeToggle->setToolTip(reason);
        volumeLevel->setToolTip(reason);
    }
    volumeLevel->setEnabled(dspAvailable && normalizeToggle->isChecked());
    const auto applyAudio = [this] { m_context.playerController.applyAudioSettings(); };
    connect(normalizeToggle, &ToggleSwitch::toggled, this,
            [volumeLevel, applyAudio](bool on) {
                volumeLevel->setEnabled(on);
                applyAudio();
            });
    connect(volumeLevel, &QComboBox::currentIndexChanged, this,
            [applyAudio](int) { applyAudio(); });

    auto *equalizerButton = new QPushButton(tr("Open Equalizer"), columnWidget);
    equalizerButton->setObjectName(QStringLiteral("OutlinePill"));
    equalizerButton->setCursor(Qt::PointingHandCursor);
    connect(equalizerButton, &QPushButton::clicked, this,
            [this] { emit openEqualizerRequested(); });
    addRow(tr("Equalizer"),
           tr("10 bands you drag, with presets and a live spectrum"), equalizerButton,
           QStringLiteral("equalizer eq bass treble frequency spectrum"));

    addSection(tr("Playback"));
    auto *crossfadeControl = new QWidget(columnWidget);
    auto *crossfadeLayout = new QHBoxLayout(crossfadeControl);
    crossfadeLayout->setContentsMargins(0, 0, 0, 0);
    crossfadeLayout->setSpacing(10);
    auto *crossfadeToggle = new ToggleSwitch(crossfadeControl);
    crossfadeToggle->setAccessibleName(tr("Crossfade songs"));
    auto *crossfadeSlider = new QSlider(Qt::Horizontal, crossfadeControl);
    crossfadeSlider->setRange(1, 12);
    crossfadeSlider->setValue(4);
    crossfadeSlider->setFixedWidth(150);
    crossfadeSlider->setEnabled(false);
    auto *crossfadeValue = new QLabel(QStringLiteral("4s"), crossfadeControl);
    crossfadeValue->setObjectName(QStringLiteral("SmallMuted"));
    crossfadeValue->setFixedWidth(28);
    crossfadeValue->setEnabled(false);
    crossfadeLayout->addWidget(crossfadeToggle);
    crossfadeLayout->addWidget(crossfadeSlider);
    crossfadeLayout->addWidget(crossfadeValue);
    connect(crossfadeToggle, &ToggleSwitch::toggled, crossfadeSlider, &QWidget::setEnabled);
    connect(crossfadeToggle, &ToggleSwitch::toggled, crossfadeValue, &QWidget::setEnabled);
    connect(crossfadeSlider, &QSlider::valueChanged, crossfadeValue, [crossfadeValue](int value) {
        crossfadeValue->setText(QStringLiteral("%1s").arg(value));
    });
    bindToggle(crossfadeToggle, QStringLiteral("moodify/settings/crossfade"));
    bindSlider(crossfadeSlider, QStringLiteral("moodify/settings/crossfadeSeconds"));
    // bindSlider may have restored a persisted value the label/slider
    // enabled-state don't know about yet, sync both explicitly.
    crossfadeValue->setText(QStringLiteral("%1s").arg(crossfadeSlider->value()));
    crossfadeSlider->setEnabled(crossfadeToggle->isChecked());
    crossfadeValue->setEnabled(crossfadeToggle->isChecked());
    connect(crossfadeToggle, &ToggleSwitch::toggled, this,
            [this](bool) { m_context.playerController.applyAudioSettings(); });
    connect(crossfadeSlider, &QSlider::valueChanged, this,
            [this](int) { m_context.playerController.applyAudioSettings(); });
    addRow(tr("Crossfade songs"),
           tr("Blend the end of one song into the next"), crossfadeControl,
           QStringLiteral("fade overlap seconds"));

    // Stream-first playback (Android-method hybrid): resolve a direct
    // stream URL and start playing immediately; any failure falls back
    // to the resumable download automatically.
    addToggleRow(tr("Stream songs first"),
                 tr("Start playback from a stream instead of downloading the whole song first; falls back to downloading automatically"),
                 true, QStringLiteral("stream progressive buffering instant play"),
                 QStringLiteral("moodify/settings/streamFirst"));
    addToggleRow(tr("Cache streamed songs in the background"),
                 tr("While a streamed song plays, download it into the cache so the next play is instant and available offline"),
                 true, QStringLiteral("opportunistic cache background download offline"),
                 QStringLiteral("moodify/settings/opportunisticCache"));
    addToggleRow(tr("Skip silence at the start of songs"),
                 tr("Songs downloaded from YouTube start at the first sound, skipping up to 3 s of dead air. "
                    "Quiet intros and your own files are never touched"),
                 true, QStringLiteral("silence gap trim intro start skip dead air"),
                 QStringLiteral("moodify/settings/trimLeadingSilence"));

    auto *automixToggle = addToggleRow(
        tr("Automix"),
        tr("Extend your queue with similar songs and blend every change for at least 8 seconds, even with Crossfade off"),
        false, QStringLiteral("mix transition seamless queue extend"),
        QStringLiteral("moodify/settings/automix"));
    connect(automixToggle, &ToggleSwitch::toggled, this,
            [this](bool) { m_context.playerController.applyAudioSettings(); });
    addToggleRow(tr("Autoplay similar content"),
                 tr("When your queue ends, keep playing more songs of the same genre as the last song"), true,
                 QStringLiteral("radio continue recommendations"),
                 QStringLiteral("moodify/settings/autoplay"));
    auto *djToggle = addToggleRow(
        tr("DJ announcements"),
        tr("A short intro line for each song, read aloud where speech is available"),
        false, QStringLiteral("dj narration announce voice speech intro"),
        QStringLiteral("moodify/settings/djAnnouncements"));
    // Turning this off must also stop an active DJ session (MainWindow
    // re-reads the setting on settingsChanged).
    connect(djToggle, &ToggleSwitch::toggled, this,
            [this](bool) { emit settingsChanged(); });
    addToggleRow(tr("Minimize to tray"),
                 tr("Minimizing Moodify sends it to the system tray instead of the taskbar; playback keeps running in the background"), true,
                 QStringLiteral("minimize tray taskbar background"),
                 QStringLiteral("moodify/tray/minimize"));

    // Sleep timer: index-persisted combo; the minute values map 1:1
    // onto PlayerController::setSleepTimerMinutes.
    {
        static const int kSleepMinutes[] = {0, 15, 30, 45, 60, 90};
        auto *sleepTimer = new QComboBox(columnWidget);
        sleepTimer->addItems({tr("Off"), tr("15 minutes"),
                              tr("30 minutes"), tr("45 minutes"),
                              tr("60 minutes"), tr("90 minutes")});
        sleepTimer->setFixedWidth(190);
        bindCombo(sleepTimer, QStringLiteral("moodify/settings/sleepTimer"));
        connect(sleepTimer, &QComboBox::currentIndexChanged, this,
                [this](int index) {
                    m_context.playerController.setSleepTimerMinutes(
                        kSleepMinutes[qBound(0, index, 5)]);
                });
        // It counts down once, then is off again.
        connect(&m_context.playerController, &PlayerController::sleepTimerChanged, sleepTimer,
                [sleepTimer](int minutes) {
                    if (minutes == 0)
                        sleepTimer->setCurrentIndex(0);
                });
        addRow(tr("Sleep timer"),
               tr("Pause playback automatically after this long"),
               sleepTimer, QStringLiteral("sleep timer pause stop minutes bedtime"));
    }

    // Local music folder import: scans (recursively) for audio files
    // and files them into the "Local Files" playlist. Filenames of the
    // form "Artist - Title.ext" become artist/title automatically.
    {
        auto *localControl = new QWidget(columnWidget);
        auto *localLayout = new QVBoxLayout(localControl);
        localLayout->setContentsMargins(0, 0, 0, 0);
        localLayout->setSpacing(6);
        auto *importButton = new QPushButton(tr("Import folder…"), localControl);
        importButton->setObjectName(QStringLiteral("OutlinePill"));
        importButton->setCursor(Qt::PointingHandCursor);
        auto *importStatus = new QLabel(localControl);
        importStatus->setObjectName(QStringLiteral("MutedLabel"));
        localLayout->addWidget(importButton);
        localLayout->addWidget(importStatus);
        connect(importButton, &QPushButton::clicked, this,
                [this, importButton, importStatus] {
                    const QString folder = QFileDialog::getExistingDirectory(
                        this, tr("Import local music folder"),
                        QStandardPaths::writableLocation(QStandardPaths::MusicLocation));
                    if (folder.isEmpty())
                        return;
                    importButton->setEnabled(false);
                    importStatus->setText(tr("Scanning…"));
                    importStatus->repaint(); // the import below blocks
                    const QVector<Track> tracks = LocalFileImporter::importFolder(folder);
                    LocalLibrary *library = &m_context.localLibrary;
                    int playlistId = -1;
                    for (const LocalPlaylist &playlist : library->playlists()) {
                        if (playlist.name == QStringLiteral("Local Files")) {
                            playlistId = playlist.id;
                            break;
                        }
                    }
                    if (playlistId < 0)
                        playlistId = library->createPlaylist(QStringLiteral("Local Files"));
                    int added = 0;
                    for (const Track &track : tracks) {
                        if (playlistId >= 0 && library->addTrack(playlistId, track))
                            ++added;
                    }
                    importButton->setEnabled(true);
                    importStatus->setText(
                        tracks.isEmpty()
                            ? tr("No audio files found in that folder")
                            : tr("%1 songs imported into “Local Files”")
                                  .arg(added));
                });
        addRow(tr("Local music"),
               tr("Import a folder of audio files into your library (MP3, FLAC, WAV, M4A, OGG…)"),
               localControl, QStringLiteral("local files folder import mp3 flac scan library"));
    }

    // On-disk download cache management.
    {
        auto *cacheControl = new QWidget(columnWidget);
        auto *cacheLayout = new QVBoxLayout(cacheControl);
        cacheLayout->setContentsMargins(0, 0, 0, 0);
        cacheLayout->setSpacing(6);
        auto *cacheSize = new QLabel(cacheControl);
        cacheSize->setObjectName(QStringLiteral("MutedLabel"));
        auto *clearButton = new QPushButton(tr("Clear cache"), cacheControl);
        clearButton->setObjectName(QStringLiteral("OutlinePill"));
        clearButton->setCursor(Qt::PointingHandCursor);
        auto *removeDownloadsButton = new QPushButton(tr("Remove all downloads"), cacheControl);
        removeDownloadsButton->setObjectName(QStringLiteral("OutlinePill"));
        removeDownloadsButton->setCursor(Qt::PointingHandCursor);
        cacheLayout->addWidget(cacheSize);
        cacheLayout->addWidget(clearButton);
        cacheLayout->addWidget(removeDownloadsButton);
        const auto refreshCacheSize = [cacheSize] {
            const qint64 bytes = YtDlp::cacheSizeBytes();
            cacheSize->setText(
                bytes <= 0
                    ? tr("Download cache is empty")
                    : tr("Download cache uses %1 MB")
                          .arg(QString::number(bytes / (1024.0 * 1024.0), 'f', 1)));
        };
        refreshCacheSize();
        m_refreshers.append(refreshCacheSize);
        connect(clearButton, &QPushButton::clicked, this,
                [this, refreshCacheSize] {
                    if (!ModalDialog::confirm(
                            this, tr("Clear download cache"),
                            tr("Delete the songs and videos Moodify saved while you listened? "
                               "Your downloads are kept. Cleared songs are fetched again "
                               "the next time they play."),
                            tr("Clear cache")))
                        return;
                    const int removed = YtDlp::clearCache();
                    refreshCacheSize();
                    emit PlayerController::instance()->noticeShown(
                        tr("Cache cleared. Files deleted: %1.").arg(removed));
                });
        connect(removeDownloadsButton, &QPushButton::clicked, this,
                [this, refreshCacheSize] {
                    if (!ModalDialog::confirm(
                            this, tr("Remove all downloads"),
                            tr("Delete every explicitly downloaded track (files and records)? "
                               "The Downloaded library view will be empty."),
                            tr("Remove downloads")))
                        return;
                    m_context.backend.downloads()->removeAllDownloads();
                    refreshCacheSize();
                });
        addRow(tr("Download cache"),
               tr("Songs and videos Moodify downloaded for playback"),
               cacheControl, QStringLiteral("cache downloads storage disk space clear delete"));
    }
    auto *offlineToggle = addToggleRow(
        tr("Offline only"),
        tr("Only play tracks with a local file or an explicit download"),
        false, QStringLiteral("offline downloaded downloads airplane mode"),
        QStringLiteral("moodify/offlineOnly"));
    connect(offlineToggle, &ToggleSwitch::toggled, this,
            [this](bool) { emit settingsChanged(); });

    // Direct download folder (Download as mp3 / Download playlist).
    {
        auto *control = new QWidget(columnWidget);
        auto *layout = new QVBoxLayout(control);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);
        auto *pathLabel = new QLabel(control);
        pathLabel->setObjectName(QStringLiteral("MutedLabel"));
        pathLabel->setWordWrap(true);
        auto *rowButtons = new QHBoxLayout();
        rowButtons->setContentsMargins(0, 0, 0, 0);
        rowButtons->setSpacing(6);
        auto *chooseButton = new QPushButton(tr("Choose folder…"), control);
        chooseButton->setObjectName(QStringLiteral("OutlinePill"));
        chooseButton->setCursor(Qt::PointingHandCursor);
        auto *resetButton = new QPushButton(tr("Reset"), control);
        resetButton->setObjectName(QStringLiteral("OutlinePill"));
        resetButton->setCursor(Qt::PointingHandCursor);
        rowButtons->addWidget(chooseButton);
        rowButtons->addWidget(resetButton);
        rowButtons->addStretch(1);
        layout->addWidget(pathLabel);
        layout->addLayout(rowButtons);
        const auto refresh = [pathLabel] {
            pathLabel->setText(SpotifyDownloader::targetDir());
        };
        refresh();
        connect(chooseButton, &QPushButton::clicked, this, [this, refresh] {
            const QString folder = QFileDialog::getExistingDirectory(
                this, tr("Choose download folder"), SpotifyDownloader::targetDir());
            if (folder.isEmpty())
                return;
            SpotifyDownloader::setTargetDir(folder);
            refresh();
        });
        connect(resetButton, &QPushButton::clicked, this, [refresh] {
            SpotifyDownloader::setTargetDir(QString());
            refresh();
        });
        addRow(tr("Download folder"),
               tr("Where \"Download as mp3\" and \"Download playlist\" save Spotify songs"),
               control,
               QStringLiteral("download folder spotify mp3 save location music path"));
    }

    addSection(tr("Developer"));
    const int developerSection = int(m_sections.size()) - 1;
    auto *minimalToggle = new ToggleSwitch(columnWidget);
    minimalToggle->setChecked(Theme::minimal());
    connect(minimalToggle, &ToggleSwitch::toggled, this, [this](bool on) {
        Theme::setMinimal(on);
        emit minimalThemeChanged();
    });
    auto *developerToggle = addToggleRow(
        tr("Developer mode"),
        tr("Show the Discord bot and advanced settings such as local server URLs, API keys and client IDs"),
        false,
        QStringLiteral("developer mode advanced dev api key client id server url lyrica jamendo discord voice bot"),
        QString::fromLatin1(moodify::DiscordBotClient::kDeveloperModeKey));
    m_developerMode = developerToggle->isChecked();
    addRow(tr("Minimal theme"),
           tr("A flat, quiet look: black window, dark panels, white buttons, and green only for what is on"),
           minimalToggle, QStringLiteral("minimal theme flat clean simple look design"), true);
    connect(developerToggle, &ToggleSwitch::toggled, this,
            [this, scroll, developerToggle, minimalToggle](bool on) {
        if (!on)
            minimalToggle->setChecked(false);
        m_developerMode = on;
        filterRows(m_search->text());
        if (on) {
            m_context.backend.discordBot()->checkStatus();
            // Once the new rows are laid out, bring them into view.
            QTimer::singleShot(0, developerToggle, [scroll, developerToggle] {
                QScrollBar *bar = scroll->verticalScrollBar();
                auto *glide = new QPropertyAnimation(bar, "value", bar);
                glide->setDuration(260);
                glide->setEasingCurve(Theme::easeOutQuint());
                glide->setEndValue(qMin(bar->maximum(),
                                        developerToggle->mapTo(scroll->widget(), QPoint()).y() - 80));
                glide->start(QAbstractAnimation::DeleteWhenStopped);
            });
        } else if (auto *remote = m_context.backend.discordRemote())
            remote->shutDown();
    });

    addSection(tr("Lyrics (Lyrica)"), true);
    auto *lyricaToggle = addToggleRow(tr("Use Lyrica server"),
                 tr("Synced lyrics from your local Lyrica server, with the built-in providers as fallback"), true,
                 QStringLiteral("lyrica lyrics server synced local"),
                 QStringLiteral("moodify/lyrica/enabled"), true);

    auto *lyricaUrlEdit = new QLineEdit(columnWidget);
    lyricaUrlEdit->setFixedWidth(270);
    lyricaUrlEdit->setPlaceholderText(QStringLiteral("http://127.0.0.1:9999"));
    lyricaUrlEdit->setText(QSettings().value(QStringLiteral("moodify/lyrica/baseUrl"),
                                             QStringLiteral("http://127.0.0.1:9999"))
                                .toString());
    connect(lyricaUrlEdit, &QLineEdit::editingFinished, this, [this, lyricaUrlEdit] {
        const QString url = lyricaUrlEdit->text().trimmed();
        QSettings().setValue(QStringLiteral("moodify/lyrica/baseUrl"), url);
        m_context.backend.lyrica()->setBaseUrl(url);
    });
    addRow(tr("Lyrica server URL"),
           tr("Base URL of the local Lyrica API server"), lyricaUrlEdit,
           QStringLiteral("lyrica url server address"), true);

    auto *lyricaKeyEdit = new QLineEdit(columnWidget);
    lyricaKeyEdit->setFixedWidth(270);
    lyricaKeyEdit->setEchoMode(QLineEdit::Password);
    lyricaKeyEdit->setPlaceholderText(tr("Optional API key"));
    lyricaKeyEdit->setText(
        SecureTokenStore::readSecret(QStringLiteral("moodify/lyrica/apiKey")));
    connect(lyricaKeyEdit, &QLineEdit::editingFinished, this, [this, lyricaKeyEdit] {
        const QString key = lyricaKeyEdit->text().trimmed();
        SecureTokenStore::writeSecret(QStringLiteral("moodify/lyrica/apiKey"), key);
        m_context.backend.lyrica()->setApiKey(key);
    });
    addRow(tr("Lyrica API key"),
           tr("Only needed if your Lyrica server requires one"), lyricaKeyEdit,
           QStringLiteral("lyrica api key token"), true);

    auto *translateToggle = addToggleRow(
        tr("Translate lyrics"),
        tr("Ask the Lyrica server to translate lyrics into the language below (timing stays synced)"),
        false, QStringLiteral("lyrica translate language translation"),
        QStringLiteral("moodify/lyrica/translate"), true);
    connect(translateToggle, &ToggleSwitch::toggled, this, [this](bool on) {
        m_context.backend.lyrica()->setTranslate(on);
    });

    auto *lyricaLanguage = new QComboBox(columnWidget);
    lyricaLanguage->addItems({QStringLiteral("English"), QStringLiteral("Filipino"),
                              QStringLiteral("Español"), QStringLiteral("Bahasa Indonesia"),
                              QStringLiteral("日本語"), QStringLiteral("한국어"),
                              QStringLiteral("中文")});
    static const QStringList kLyricaLanguages = {
        QStringLiteral("en"), QStringLiteral("fil"), QStringLiteral("es"),
        QStringLiteral("id"), QStringLiteral("ja"),  QStringLiteral("ko"),
        QStringLiteral("zh")};
    lyricaLanguage->setFixedWidth(190);
    {
        const QString saved = QSettings()
                                  .value(QStringLiteral("moodify/lyrica/language"),
                                         QStringLiteral("en"))
                                  .toString();
        const int idx = kLyricaLanguages.indexOf(saved);
        lyricaLanguage->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    connect(lyricaLanguage, &QComboBox::currentIndexChanged, this,
            [this](int index) {
                const QString code = kLyricaLanguages.value(
                    qBound(0, index, kLyricaLanguages.size() - 1), QStringLiteral("en"));
                QSettings().setValue(QStringLiteral("moodify/lyrica/language"), code);
                m_context.backend.lyrica()->setTargetLanguage(code);
            });
    addRow(tr("Lyrics translation language"),
           tr("Target language for translated lyrics"),
           lyricaLanguage, QStringLiteral("lyrica translate language target"), true);

    auto *romanizeToggle = addToggleRow(
        tr("Romanize lyrics"),
        tr("Write Japanese/Korean/Chinese lyrics in Latin letters (romaji/hangul latinization)"),
        false, QStringLiteral("lyrica romanize romaji transliterate"),
        QStringLiteral("moodify/lyrica/romanize"), true);
    connect(romanizeToggle, &ToggleSwitch::toggled, this, [this](bool on) {
        m_context.backend.lyrica()->setRomanize(on);
    });

    // All of this is asked of the Lyrica server, so it needs the server on.
    const auto refreshLyrica = [lyricaToggle, lyricaUrlEdit, lyricaKeyEdit, translateToggle, lyricaLanguage,
                                romanizeToggle] {
        const bool on = lyricaToggle->isChecked();
        for (QWidget *control : std::initializer_list<QWidget *>{lyricaUrlEdit, lyricaKeyEdit, translateToggle,
                                                                 romanizeToggle})
            control->setEnabled(on);
        lyricaLanguage->setEnabled(on && translateToggle->isChecked());
    };
    refreshLyrica();
    connect(lyricaToggle, &ToggleSwitch::toggled, this, refreshLyrica);
    connect(translateToggle, &ToggleSwitch::toggled, this, refreshLyrica);
    m_refreshers.append([this, translateToggle] { // the Lyrics page has the same switch
        translateToggle->setChecked(m_context.backend.lyrica()->translate());
    });

#ifdef MOODIFY_ARCH_MODULES
    // .arch JS modules (Android parity): folder/JS providers for
    // lyrics (consulted before the built-in provider race), search,
    // metadata, canvas and stream URLs. Import copies a .js or .arch
    // file into the modules folder; reload rescans it.
    addSection(tr("JS modules (.arch)"), true);
    if (auto *arch = m_context.backend.archModules()) {
        auto *archStatus = new QLabel(columnWidget);
        archStatus->setWordWrap(true);
        const auto refreshArchStatus = [arch, archStatus, this] {
            const auto modules = arch->modules();
            if (modules.isEmpty()) {
                archStatus->setText(tr("No modules installed. Import a .js module, or drop a module "
                                       "folder into %1")
                                        .arg(ArchModuleManager::modulesDir()));
                return;
            }
            QStringList lines;
            for (const auto &module : modules) {
                lines.append(tr("%1 (%2): %3")
                                 .arg(module.name,
                                      module.version,
                                      module.loaded ? tr("loaded") : module.loadError));
            }
            archStatus->setText(lines.join(QLatin1Char('\n')));
        };
        connect(arch, &ArchModuleManager::modulesChanged, this, refreshArchStatus);
        refreshArchStatus();
        addRow(tr("Installed modules"),
               tr("JS providers consulted for lyrics before the built-in providers"),
               archStatus, QStringLiteral("arch modules js plugins providers lyrics"), true);

        auto *archButtons = new QWidget(columnWidget);
        auto *archButtonsLayout = new QHBoxLayout(archButtons);
        archButtonsLayout->setContentsMargins(0, 0, 0, 0);
        auto *archImport = new QPushButton(tr("Import module…"), archButtons);
        auto *archReload = new QPushButton(tr("Reload modules"), archButtons);
        archButtonsLayout->addWidget(archImport);
        archButtonsLayout->addWidget(archReload);
        connect(archReload, &QPushButton::clicked, this, [arch] { arch->reloadModules(); });
        connect(archImport, &QPushButton::clicked, this, [arch, archStatus, this] {
            const QString path = QFileDialog::getOpenFileName(
                this, tr("Import JS module"), QString(),
                tr("JS modules (*.js *.arch);;All files (*)"));
            if (path.isEmpty())
                return;
            QString error;
            if (!arch->importModuleFile(path, &error))
                archStatus->setText(tr("Import failed: %1").arg(error));
        });
        addRow(tr("Manage modules"),
               tr("Import a .js/.arch module file or rescan the modules folder"),
               archButtons, QStringLiteral("arch modules import reload js plugins"), true);
    }
#endif

    addSection(tr("Jamendo (free catalog)"), true);
    auto *jamendoIdEdit = new QLineEdit(columnWidget);
    jamendoIdEdit->setFixedWidth(270);
    jamendoIdEdit->setPlaceholderText(tr("Jamendo Client ID"));
    jamendoIdEdit->setText(
        QSettings().value(QStringLiteral("moodify/jamendo/clientId"), QString()).toString());
    connect(jamendoIdEdit, &QLineEdit::editingFinished, this, [jamendoIdEdit] {
        QSettings().setValue(QStringLiteral("moodify/jamendo/clientId"),
                             jamendoIdEdit->text().trimmed());
    });
    addRow(tr("Jamendo Client ID"),
           tr("Free developer key from jamendo.com. Adds Jamendo songs to search"),
           jamendoIdEdit, QStringLiteral("jamendo client id api key free catalog"), true);

    // Cloud AI (Groq free tier): DJ intro lines and Discover Weekly
    // reranking. Cloud-only; there is no local-model endpoint. Every
    // feature keeps its local logic as fallback. Release builds may
    // ship a shared baked-in key (toggle defaults on then); a personal
    // key entered below always overrides it.
    addSection(tr("Cloud AI (Groq free tier)"), true);
    auto *aiToggle = addToggleRow(
        tr("Use Groq cloud AI"),
        tr("Enhance DJ set intros and Discover Weekly with a free-tier "
           "Groq model (shared release key or your own API key; local logic remains the fallback)"),
        AiClient::hasBakedApiKey(),
        QStringLiteral("groq cloud ai artificial intelligence free tier api key gpt-oss"),
        QStringLiteral("moodify/ai/enabled"), true);
    connect(aiToggle, &ToggleSwitch::toggled, this,
            [this](bool) {
                m_context.backend.ai()->reloadConfig();
                emit settingsChanged();
            });

    auto *aiModelEdit = new QLineEdit(columnWidget);
    aiModelEdit->setFixedWidth(270);
    aiModelEdit->setPlaceholderText(AiClient::defaultModel());
    aiModelEdit->setText(QSettings().value(QStringLiteral("moodify/ai/model"),
                                           AiClient::defaultModel())
                             .toString());
    connect(aiModelEdit, &QLineEdit::editingFinished, this,
            [this, aiModelEdit] {
                QSettings().setValue(QStringLiteral("moodify/ai/model"),
                                     aiModelEdit->text().trimmed());
                m_context.backend.ai()->reloadConfig();
            });
    addRow(tr("Groq model"),
           tr("Free-tier model id on api.groq.com (change it if Groq retires the default)"),
           aiModelEdit, QStringLiteral("groq model gpt-oss free tier"), true);

    auto *aiKeyEdit = new QLineEdit(columnWidget);
    aiKeyEdit->setFixedWidth(270);
    aiKeyEdit->setEchoMode(QLineEdit::Password);
    aiKeyEdit->setPlaceholderText(tr("Groq API key"));
    aiKeyEdit->setText(SecureTokenStore::readSecret(QStringLiteral("moodify/ai/apiKey")));
    connect(aiKeyEdit, &QLineEdit::editingFinished, this,
            [this, aiKeyEdit] {
                SecureTokenStore::writeSecret(QStringLiteral("moodify/ai/apiKey"),
                                              aiKeyEdit->text().trimmed());
                m_context.backend.ai()->reloadConfig();
            });
    addRow(tr("Groq API key"),
           tr("Free key from console.groq.com, stored encrypted by Windows"),
           aiKeyEdit, QStringLiteral("groq api key token free tier"), true);

    addSection(tr("Discord Rich Presence"));
    auto *discordToggle = new ToggleSwitch(columnWidget);
    discordToggle->setChecked(
        QSettings().value(QStringLiteral("discord/enabled"), true).toBool());
    bindToggle(discordToggle, QStringLiteral("discord/enabled"));
    connect(discordToggle, &ToggleSwitch::toggled, this, [this](bool on) {
        m_context.backend.discord()->setEnabled(on);
    });
    addRow(tr("Show music in Discord"),
           tr("Display the song you're listening to on your Discord profile"),
           discordToggle, QStringLiteral("discord rpc rich presence"));

    auto *discordIdEdit = new QLineEdit(columnWidget);
    discordIdEdit->setFixedWidth(270);
    discordIdEdit->setPlaceholderText(tr("Discord Application ID"));
    {
        QString discordId =
            QSettings().value(QStringLiteral("discord/applicationId"), QString()).toString();
        if (!DiscordRichPresence::isValidApplicationId(discordId.trimmed()))
            discordId = QString::fromLatin1(DiscordRichPresence::kDefaultApplicationId);
        discordIdEdit->setText(discordId);
    }
    connect(discordIdEdit, &QLineEdit::editingFinished, this, [this, discordIdEdit] {
        const QString id = discordIdEdit->text().trimmed();
        DiscordRichPresence *discord = m_context.backend.discord();
        if (!discord->setApplicationId(id)) {
            discordIdEdit->setText(discord->applicationId());
            return;
        }
        QSettings().setValue(QStringLiteral("discord/applicationId"), id);
    });
    addRow(tr("Discord Application ID"),
           tr("Create an app at discord.com/developers and paste its ID here"),
           discordIdEdit, QStringLiteral("discord application id client"), true);

    // Same Discord sign-in (authorization URL) as the Android app's
    // Discord settings: opens discord.com/oauth2/authorize in the
    // browser and stores the session. Presence itself still goes
    // over the desktop Discord IPC pipe (toggle above).
    DiscordRichPresence *discord = m_context.backend.discord();
    auto *discordControl = new QWidget(columnWidget);
    auto *discordLayout = new QHBoxLayout(discordControl);
    discordLayout->setContentsMargins(0, 0, 0, 0);
    discordLayout->setSpacing(10);
    auto *discordStatus = new QLabel(discordControl);
    discordStatus->setObjectName(QStringLiteral("SmallMuted"));
    discordStatus->setTextFormat(Qt::PlainText);
    auto *discordButton = new QPushButton(discordControl);
    discordButton->setObjectName(QStringLiteral("OutlinePill"));
    discordButton->setCursor(Qt::PointingHandCursor);
    discordLayout->addWidget(discordStatus);
    discordLayout->addWidget(discordButton);
    const auto refreshDiscord = [discord, discordStatus, discordButton] {
        const bool connected = discord->isSignedIn();
        discordStatus->setText(connected
                                   ? (discord->accountName().isEmpty()
                                          ? tr("Connected")
                                          : tr("Connected as %1").arg(discord->accountName()))
                                   : tr("Not connected"));
        discordButton->setText(connected ? tr("Disconnect") : tr("Connect"));
    };
    refreshDiscord();
    connect(discordButton, &QPushButton::clicked, this, [this, discord, refreshDiscord] {
        if (discord->isSignedIn()) {
            discord->disconnectDiscord();
            refreshDiscord();
            return;
        }
        discord->beginAuth();
    });
    connect(discord, &DiscordRichPresence::authenticated, this, refreshDiscord);
    connect(discord, &DiscordRichPresence::signedOut, this, refreshDiscord);
    connect(discord, &DiscordRichPresence::authFailed, this,
            [discordStatus](const QString &error) { discordStatus->setText(error.left(80)); });
    addRow(tr("Discord account"),
           tr("Sign in with Discord (opens the Discord authorization page in your browser)"),
           discordControl, QStringLiteral("discord connect login oauth sign in account authorization url"));
    addDiscordBotSection(columnWidget);

    addSection(tr("Scrobbling (ListenBrainz)"), true);
    auto *scrobbleToggle = addToggleRow(
        tr("Scrobble to ListenBrainz"),
        tr("Report fully-played songs (30 s or more) to your ListenBrainz account"),
        false, QStringLiteral("scrobble listenbrainz last.fm history plays"),
        QStringLiteral("moodify/scrobble/enabled"), true);
    connect(scrobbleToggle, &ToggleSwitch::toggled, this, [this](bool on) {
        m_context.backend.scrobbler()->setEnabled(on);
    });
    {
        auto *scrobbleControl = new QWidget(columnWidget);
        auto *scrobbleLayout = new QVBoxLayout(scrobbleControl);
        scrobbleLayout->setContentsMargins(0, 0, 0, 0);
        scrobbleLayout->setSpacing(6);
        auto *scrobbleTokenEdit = new QLineEdit(scrobbleControl);
        scrobbleTokenEdit->setFixedWidth(270);
        scrobbleTokenEdit->setEchoMode(QLineEdit::Password);
        scrobbleTokenEdit->setPlaceholderText(tr("ListenBrainz user token"));
        scrobbleTokenEdit->setText(SecureTokenStore::readSecret(
            QStringLiteral("moodify/scrobble/listenbrainzToken")));
        auto *scrobbleStatus = new QLabel(scrobbleControl);
        scrobbleStatus->setObjectName(QStringLiteral("MutedLabel"));
        scrobbleLayout->addWidget(scrobbleTokenEdit);
        scrobbleLayout->addWidget(scrobbleStatus);
        ScrobbleClient *scrobbler = m_context.backend.scrobbler();
        connect(scrobbleTokenEdit, &QLineEdit::editingFinished, this,
                [scrobbleTokenEdit, scrobbleStatus, scrobbler] {
                    scrobbleStatus->clear();
                    scrobbler->setToken(scrobbleTokenEdit->text().trimmed());
                    scrobbler->validateToken();
                });
        connect(scrobbler, &ScrobbleClient::tokenCheckFailed, scrobbleStatus,
                [scrobbleStatus] { scrobbleStatus->setText(tr("Couldn't reach ListenBrainz to check the token.")); });
        connect(scrobbler, &ScrobbleClient::tokenValid, scrobbleStatus,
                [scrobbleStatus](bool valid, const QString &userName) {
                    scrobbleStatus->setText(
                        valid ? tr("Connected as %1").arg(userName)
                              : tr("Token not accepted. Paste a fresh one from listenbrainz.org/profile"));
                });
        addRow(tr("ListenBrainz token"),
               tr("User token from your listenbrainz.org profile page (stored encrypted, like your other keys)"),
               scrobbleControl, QStringLiteral("listenbrainz token scrobble user token"), true);
    }

    {
        auto *diagnosticsButton = new QPushButton(tr("Export diagnostics…"), columnWidget);
        diagnosticsButton->setObjectName(QStringLiteral("OutlinePill"));
        diagnosticsButton->setCursor(Qt::PointingHandCursor);
        connect(diagnosticsButton, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getSaveFileName(
                this, tr("Export diagnostics"),
                QStringLiteral("Moodify-diagnostics.txt"),
                tr("Text files (*.txt)"));
            if (path.isEmpty())
                return;
            QFile out(path);
            if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) {
                ModalDialog::inform(this, tr("Export failed"),
                                    tr("Could not write to that file."));
                return;
            }
            QTextStream stream(&out);
            stream << "Moodify diagnostics\n"
                   << "Exported: " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n"
                   << "Version: " << MOODIFY_VERSION << "\n"
                   << "Qt: " << qVersion() << "\n"
                   << "Download cache: " << YtDlp::cacheSizeBytes() / (1024 * 1024) << " MB\n"
                   << "yt-dlp executable: " << YtDlp::executable() << "\n\n"
                   << "----- log tail -----\n";
            const QString logPath =
                QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                + QStringLiteral("/MusicPlayer.log");
            QFile log(logPath);
            if (log.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const QByteArray all = log.readAll();
                stream << QString::fromUtf8(
                    all.size() > 65536 ? all.right(65536) : all);
            } else {
                stream << "(log file not readable at " << logPath << ")\n";
            }
            out.close();
            emit PlayerController::instance()->noticeShown(
                tr("Diagnostics saved to %1").arg(QDir::toNativeSeparators(path)));
        });
        addRow(tr("Diagnostics"),
               tr("Save version info and the recent log tail to a text file for bug reports"),
               diagnosticsButton, QStringLiteral("diagnostics log bug report export support"), true);
    }

    addSection(tr("Updates"));
    addToggleRow(tr("Check for updates automatically"),
                 tr("Look for new Moodify releases on GitHub when the app starts"),
                 true, QStringLiteral("auto update check startup github releases"),
                 QStringLiteral("moodify/autoUpdateCheck"));
    {
        auto *updateControl = new QWidget(columnWidget);
        auto *updateLayout = new QVBoxLayout(updateControl);
        updateLayout->setContentsMargins(0, 0, 0, 0);
        updateLayout->setSpacing(6);
        auto *checkButton = new QPushButton(tr("Check now"), updateControl);
        auto *updateStatus = new QLabel(
            QStringLiteral("Moodify %1").arg(UpdateChecker::currentVersion()), updateControl);
        updateStatus->setObjectName(QStringLiteral("MutedLabel"));
        updateLayout->addWidget(checkButton);
        updateLayout->addWidget(updateStatus);

        UpdateChecker *updater = m_context.backend.updateChecker();
        connect(checkButton, &QPushButton::clicked, this, [updater] {
            updater->checkForUpdates(true);
        });
        connect(updater, &UpdateChecker::checkStarted, this,
                [checkButton, updateStatus] {
                    checkButton->setEnabled(false);
                    updateStatus->setText(tr("Checking for updates…"));
                });
        connect(updater, &UpdateChecker::upToDate, this,
                [checkButton, updateStatus](const QString &currentVersion) {
                    checkButton->setEnabled(true);
                    updateStatus->setText(
                        tr("You're up to date (v%1)").arg(currentVersion));
                });
        connect(updater, &UpdateChecker::updateAvailable, this,
                [checkButton, updateStatus](const QString &version, const QUrl &,
                                            qint64) {
                    checkButton->setEnabled(true);
                    updateStatus->setText(
                        tr("Moodify %1 is available").arg(version));
                });
        connect(updater, &UpdateChecker::checkFailed, this,
                [checkButton, updateStatus](const QString &error) {
                    checkButton->setEnabled(true);
                    updateStatus->setText(tr("Couldn't check: %1").arg(error));
                });

        addRow(tr("App updates"),
               tr("Check GitHub Releases for a newer Moodify build"),
               updateControl, QStringLiteral("update upgrade version github release"));
    }

    addSection(tr("Display"));
    {
        // UI language: "" = follow Windows. Applied live: the translator
        // is swapped immediately and the main window recreates itself
        // (see MainWindow) so every widget's strings retranslate,
        // playback state lives in singletons and is unaffected.
        static const QStringList kUiLanguages = {
            QString(), QStringLiteral("en"), QStringLiteral("fil"),
            QStringLiteral("ceb"), QStringLiteral("es"), QStringLiteral("id"),
            QStringLiteral("ja"), QStringLiteral("ko")};
        auto *languageCombo = new QComboBox(columnWidget);
        languageCombo->addItems({tr("System default"), QStringLiteral("English"),
                                 QStringLiteral("Filipino"), QStringLiteral("Bisaya"),
                                 QStringLiteral("Español"),
                                 QStringLiteral("Bahasa Indonesia"), QStringLiteral("日本語"),
                                 QStringLiteral("한국어")});
        languageCombo->setFixedWidth(190);
        {
            const QString saved = QSettings()
                                      .value(QStringLiteral("moodify/language"))
                                      .toString();
            const int idx = kUiLanguages.indexOf(saved);
            languageCombo->setCurrentIndex(idx >= 0 ? idx : 0);
        }
        connect(languageCombo, &QComboBox::currentIndexChanged, this,
                [this](int index) {
                    const QString code = kUiLanguages.value(
                        qBound(0, index, kUiLanguages.size() - 1));
                    QSettings().setValue(QStringLiteral("moodify/language"), code);
                    Theme::loadUiLanguage(code);
                    emit languageChanged();
                });
        addRow(tr("Language"),
               tr("The language of Moodify's menus and pages"),
               languageCombo, QStringLiteral("language locale translation filipino bisaya cebuano spanish indonesian japanese korean"));
    }
    {
        auto *themeCombo = new QComboBox(columnWidget);
        themeCombo->addItems({tr("Dynamic (follows artwork)"), tr("Dark"), tr("Light"),
                              tr("High contrast")});
        themeCombo->setFixedWidth(190);
        themeCombo->setCurrentIndex(int(Theme::themeMode()));
        connect(themeCombo, &QComboBox::currentIndexChanged, this, [this](int index) {
            Theme::setThemeMode(static_cast<Theme::ThemeMode>(index));
            emit themeModeChanged();
        });
        m_refreshers.append([themeCombo] { // the title bar switches it too
            const QSignalBlocker blocker(themeCombo);
            themeCombo->setCurrentIndex(int(Theme::themeMode()));
        });
        addRow(tr("Theme"),
               tr("High contrast uses opaque black surfaces with white text"),
               themeCombo, QStringLiteral("theme dark light high contrast accessibility"));
        themeCombo->setEnabled(!Theme::minimal());
        connect(this, &SettingsPage::minimalThemeChanged, themeCombo,
                [themeCombo] { themeCombo->setEnabled(!Theme::minimal()); });
    }
    {
        static const QVector<qreal> kFontScales = {1.0, 1.1, 1.25, 1.5, 0.85};
        auto *fontCombo = new QComboBox(columnWidget);
        fontCombo->addItems({tr("100% (default)"), tr("110%"), tr("125%"), tr("150%"), tr("85%")});
        fontCombo->setFixedWidth(190);
        const qreal savedScale =
            QSettings().value(QStringLiteral("moodify/fontScale"), 1.0).toDouble();
        int savedIndex = 0;
        for (int i = 0; i < kFontScales.size(); ++i) {
            if (qAbs(kFontScales.at(i) - savedScale) < 0.01)
                savedIndex = i;
        }
        fontCombo->setCurrentIndex(savedIndex);
        connect(fontCombo, &QComboBox::currentIndexChanged, this,
                [this](int index) {
                    const qreal scale = kFontScales.value(index, 1.0);
                    QSettings().setValue(QStringLiteral("moodify/fontScale"), scale);
                    Theme::setFontScale(scale);
                    qApp->setFont(Theme::font(13));
                    qApp->setStyleSheet(Theme::styleSheet()); // its sizes follow the scale
                    emit fontScaleChanged();
                });
        addRow(tr("Font size"),
               tr("Makes all of Moodify's text larger or smaller"),
               fontCombo, QStringLiteral("font size larger text zoom accessibility scale"));
    }
    addToggleRow(tr("Show the now-playing panel when you click play"),
                 tr("Open the right-hand panel automatically"), false,
                 QStringLiteral("sidebar panel open"),
                 QStringLiteral("moodify/settings/nowPlayingOnPlay"));
    auto *announcementsToggle = addToggleRow(
        tr("Show announcements about new releases"),
        tr("New releases, chart hits and app updates in the bell menu"), true,
        QStringLiteral("notifications news bell releases updates"),
        QStringLiteral("moodify/settings/announcements"));
    connect(announcementsToggle, &ToggleSwitch::toggled, this,
            [this](bool) { emit settingsChanged(); });
    auto *popupsToggle = addToggleRow(tr("Show notification pop-ups"),
                 tr("Windows pop-up when a new release, chart hit or update arrives"),
                 true, QStringLiteral("windows toast popup desktop notifications popups"),
                 QStringLiteral("moodify/notifications/popups"));
    auto *silentToggle = addToggleRow(tr("Silent notifications"),
                 tr("Notification pop-ups appear without a sound (no ping)"), true,
                 QStringLiteral("sound ping silent mute notifications popups"),
                 QStringLiteral("moodify/notifications/silent"));
    const auto refreshPopups = [announcementsToggle, popupsToggle, silentToggle] {
        popupsToggle->setEnabled(announcementsToggle->isChecked());
        silentToggle->setEnabled(announcementsToggle->isChecked() && popupsToggle->isChecked());
    };
    refreshPopups();
    connect(announcementsToggle, &ToggleSwitch::toggled, this, refreshPopups);
    connect(popupsToggle, &ToggleSwitch::toggled, this, refreshPopups);

    addSection(tr("Backup & restore"));
    {
        auto *backupControl = new QWidget(columnWidget);
        auto *backupLayout = new QHBoxLayout(backupControl);
        backupLayout->setContentsMargins(0, 0, 0, 0);
        backupLayout->setSpacing(8);
        auto *exportButton = new QPushButton(tr("Export backup…"), backupControl);
        exportButton->setObjectName(QStringLiteral("OutlinePill"));
        exportButton->setCursor(Qt::PointingHandCursor);
        auto *restoreButton = new QPushButton(tr("Restore backup…"), backupControl);
        restoreButton->setObjectName(QStringLiteral("OutlinePill"));
        restoreButton->setCursor(Qt::PointingHandCursor);
        backupLayout->addWidget(exportButton);
        backupLayout->addWidget(restoreButton);
        backupLayout->addStretch(1);
        connect(exportButton, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getSaveFileName(
                this, tr("Export backup"), QStringLiteral("moodify-backup.zip"),
                tr("Moodify backup (*.zip)"));
            if (path.isEmpty())
                return;
            const BackupResult result =
                BackupService::exportTo(path, m_context.localLibrary, m_context.userProfile);
            if (result.ok)
                emit PlayerController::instance()->noticeShown(
                    tr("Backup saved to %1").arg(QDir::toNativeSeparators(path)));
            else
                ModalDialog::inform(this, tr("Backup failed"), result.error);
        });
        connect(restoreButton, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getOpenFileName(
                this, tr("Restore backup"), QString(), tr("Moodify backup (*.zip)"));
            if (path.isEmpty())
                return;
            const BackupResult result = BackupService::stageRestore(path);
            ModalDialog::inform(
                this, result.ok ? tr("Backup verified") : tr("Restore failed"),
                result.ok ? tr("Restart Moodify to finish restoring this backup.")
                          : result.error);
        });
        addRow(tr("Library backup"),
               tr("One .zip with your library, playlists, likes, taste feedback, "
                  "settings and listening history. Restore it on any PC"),
               backupControl, QStringLiteral("backup restore export import zip migrate sync"));
    }
    {
        const bool canSend = moodify::DiagnosticsReporter::hasEndpoint();
        auto *crashToggle = addToggleRow(tr("Send crash reports"),
                     canSend ? tr("After a crash, send a report on the next launch")
                             : tr("This build has no address to send reports to, so nothing leaves this PC"), true,
                     QStringLiteral("diagnostics telemetry crash report data send privacy"),
                     QString(moodify::DiagnosticsReporter::kSendCrashReportsKey));
        crashToggle->setEnabled(canSend);
        auto *diagLabel = new QLabel(
            tr("Reports are only sent after Moodify crashed in the previous session. "
               "A report contains the app version, your OS and device facts, aggregate "
               "library counts, an anonymous install id, and the last lines of the app "
               "log, which can include song titles and searches. File paths are "
               "redacted."),
            columnWidget);
        diagLabel->setWordWrap(true);
        diagLabel->setObjectName(QStringLiteral("MutedLabel"));
        addRow(tr("Crash report contents"), QString(), diagLabel,
               QStringLiteral("diagnostics telemetry crash performance data send privacy"));
    }

    addSection(tr("Keyboard shortcuts"));
    const auto shortcutEdits = std::make_shared<QVector<QKeySequenceEdit *>>();
    for (const ShortcutAction &action : shortcutActions()) {
        auto *rowWidget = new QWidget(columnWidget);
        auto *rowLayout = new QHBoxLayout(rowWidget);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(8);
        auto *edit = new QKeySequenceEdit(rowWidget);
        edit->setMaximumSequenceLength(1); // one key press runs an action
        edit->setKeySequence(shortcutSequenceFor(action.id));
        shortcutEdits->append(edit);
        edit->setFixedWidth(180);
        auto *resetButton = new QPushButton(tr("Reset"), rowWidget);
        resetButton->setObjectName(QStringLiteral("OutlinePill"));
        resetButton->setCursor(Qt::PointingHandCursor);
        rowLayout->addWidget(edit);
        rowLayout->addWidget(resetButton);
        rowLayout->addStretch(1);
        connect(edit, &QKeySequenceEdit::keySequenceChanged, this,
                [edit, shortcutEdits, id = action.id](const QKeySequence &sequence) {
                    setShortcutSequence(id, sequence);
                    if (sequence.isEmpty())
                        return;
                    // The keys move here from the action that had them.
                    for (QKeySequenceEdit *other : std::as_const(*shortcutEdits)) {
                        if (other != edit && other->keySequence() == sequence)
                            other->clear();
                    }
                });
        connect(resetButton, &QPushButton::clicked, edit, [edit, action] {
            edit->setKeySequence(action.defaultSequence);
        });
        addRow(action.title, QString(), rowWidget,
               QStringLiteral("keyboard shortcut keys %1").arg(action.id));
    }

    moveDeveloperSettingsLast(developerSection);

    // Apply the initial (empty-search, persisted developer-mode) visibility.
    filterRows(m_search->text());

    m_column->addStretch(1);
    outer->addWidget(columnWidget, 1);
    outer->addStretch(1);
    scroll->setWidget(content);
    root->addWidget(scroll);
}

void SettingsPage::refresh()
{
    for (const auto &refresher : std::as_const(m_refreshers))
        refresher();
}

void SettingsPage::addSection(const QString &title, bool developerOnly)
{
    // The header and its spacing are a single widget so that a
    // developer-only section can be hidden/shown as a whole,
    // without leaving stray gaps in the column.
    auto *header = new QWidget(m_column->parentWidget());
    auto *headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(0, 22, 0, 4);
    headerLayout->setSpacing(0);
    auto *label = new QLabel(title, header);
    // Android section titles take the (dynamic) primary color.
    label->setObjectName(QStringLiteral("SettingSectionTitle"));
    label->setFont(Theme::font(20, QFont::Bold));
    headerLayout->addWidget(label);
    m_column->addWidget(header);
    if (developerOnly)
        header->setVisible(m_developerMode);
    m_sections.append({header, title, developerOnly});
}

void SettingsPage::addRow(const QString &title, const QString &subtitle, QWidget *control,
                          const QString &extraKeywords, bool developerOnly)
{
    auto *row = new QFrame(m_column->parentWidget());
    row->setObjectName(QStringLiteral("SettingRow"));
    // A control this wide, or a wrapping paragraph (whose size hint is
    // only a few words wide), would squeeze the text beside it, so it
    // goes under the text instead.
    constexpr int kSideBySideMaxControlWidth = 300;
    const auto *paragraph = qobject_cast<const QLabel *>(control);
    const bool stacked = control
                         && (control->sizeHint().width() > kSideBySideMaxControlWidth
                             || (paragraph && paragraph->wordWrap()));
    QBoxLayout *layout = stacked ? static_cast<QBoxLayout *>(new QVBoxLayout(row))
                                 : static_cast<QBoxLayout *>(new QHBoxLayout(row));
    // Android preference rows pad their group content at h20/v16 (at
    // phone scale); h16/v14 keeps the same breathing room at PC density.
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(stacked ? 10 : 20);

    auto *text = new QVBoxLayout;
    text->setSpacing(2);
    auto *titleLabel = new QLabel(title, row);
    titleLabel->setFont(Theme::font(14, QFont::DemiBold));
    text->addWidget(titleLabel);
    if (!subtitle.isEmpty()) {
        auto *subtitleLabel = new QLabel(subtitle, row);
        subtitleLabel->setObjectName(QStringLiteral("MutedLabel"));
        subtitleLabel->setFont(Theme::font(12));
        subtitleLabel->setWordWrap(true);
        text->addWidget(subtitleLabel);
    }
    layout->addLayout(text, stacked ? 0 : 1);
    if (control) {
        control->setParent(row);
        if (control->accessibleName().isEmpty())
            control->setAccessibleName(title);
        if (paragraph && stacked)
            layout->addWidget(control); // full width, so its wrapped height is right
        else
            layout->addWidget(control, 0, stacked ? Qt::AlignLeft : Qt::AlignVCenter);
    }

    m_column->addWidget(row);
    if (developerOnly)
        row->setVisible(m_developerMode);
    m_rows.append({row, (title + QLatin1Char(' ') + subtitle + QLatin1Char(' ')
                         + extraKeywords).toLower(), developerOnly,
                   int(m_sections.size()) - 1});
}

ToggleSwitch *SettingsPage::addToggleRow(const QString &title, const QString &subtitle,
                                          bool checked, const QString &extraKeywords,
                                          const QString &settingsKey, bool developerOnly)
{
    auto *toggle = new ToggleSwitch(m_column->parentWidget());
    toggle->setChecked(checked);
    if (!settingsKey.isEmpty())
        bindToggle(toggle, settingsKey);
    addRow(title, subtitle, toggle, extraKeywords, developerOnly);
    return toggle;
}

void SettingsPage::moveDeveloperSettingsLast(int developerSection)
{
    // The toggle ends the normal settings; what it unlocks follows it: first
    // single rows of normal sections, then the developer-only sections.
    const auto moveSection = [this](int index) {
        m_column->removeWidget(m_sections.at(index).header);
        m_column->addWidget(m_sections.at(index).header);
        for (const Row &row : std::as_const(m_rows)) {
            if (row.section == index) {
                m_column->removeWidget(row.widget);
                m_column->addWidget(row.widget);
            }
        }
    };
    moveSection(developerSection);
    for (Row &row : m_rows) {
        if (!row.developerOnly || row.section < 0 || m_sections.at(row.section).developerOnly)
            continue;
        row.section = developerSection;
        m_column->removeWidget(row.widget);
        m_column->addWidget(row.widget);
    }
    for (int i = 0; i < m_sections.size(); ++i) {
        if (m_sections.at(i).developerOnly)
            moveSection(i);
    }
}

void SettingsPage::filterRows(const QString &text)
{
    const QString query = text.trimmed().toLower();
    QVector<bool> sectionHasRow(m_sections.size(), false);
    bool anyRow = false;
    for (const Row &row : std::as_const(m_rows)) {
        const bool sectionMatches = !query.isEmpty() && row.section >= 0
            && m_sections.at(row.section).title.toLower().contains(query);
        const bool matchesSearch = query.isEmpty() || sectionMatches
            || row.keywords.contains(query);
        const bool visible = matchesSearch && (!row.developerOnly || m_developerMode);
        row.widget->setVisible(visible);
        if (visible) {
            anyRow = true;
            if (row.section >= 0)
                sectionHasRow[row.section] = true;
        }
    }
    for (int i = 0; i < m_sections.size(); ++i) {
        const Section &section = m_sections.at(i);
        section.header->setVisible((!section.developerOnly || m_developerMode)
                                   && (query.isEmpty() || sectionHasRow.at(i)));
    }
    m_noResults->setVisible(!query.isEmpty() && !anyRow);
}
