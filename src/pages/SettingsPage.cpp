#include "SettingsPage.h"

#include "Backend.h"
#include "DiscordRichPresence.h"
#include "UpdateChecker.h"
#include "LyricaClient.h"
#include "PlayerController.h"
#include "SecureTokenStore.h"
#include "UserProfile.h"
#include "SpotifyClient.h"
#include "Theme.h"
#include "ToggleSwitch.h"
#include "YouTubeClient.h"

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QVBoxLayout>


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
    // diverge for absent keys — toggle-on-but-actually-off).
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

SettingsPage::SettingsPage(QWidget *parent)
    : QWidget(parent)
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
    columnWidget->setMaximumWidth(760);
    columnWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_column = new QVBoxLayout(columnWidget);
    m_column->setContentsMargins(12, 24, 12, 40);
    m_column->setSpacing(0);

    auto *title = new QLabel(QStringLiteral("Settings"), columnWidget);
    title->setFont(Theme::font(32, QFont::Black));
    m_column->addWidget(title);
    m_column->addSpacing(14);

    m_search = new QLineEdit(columnWidget);
    m_search->setPlaceholderText(QStringLiteral("Search settings"));
    m_search->setClearButtonEnabled(true);
    m_search->addAction(Theme::icon(QStringLiteral("search"), Theme::muted(), 16),
                        QLineEdit::LeadingPosition);
    m_column->addWidget(m_search);
    connect(m_search, &QLineEdit::textChanged, this, &SettingsPage::filterRows);

    addSection(QStringLiteral("Account"));
    auto *accountControl = new QWidget(columnWidget);
    auto *accountLayout = new QHBoxLayout(accountControl);
    accountLayout->setContentsMargins(0, 0, 0, 0);
    accountLayout->setSpacing(10);
    auto *accountName = new QLabel(accountControl);
    accountName->setObjectName(QStringLiteral("SmallMuted"));
    const auto refreshAccount = [accountName] {
        UserProfile *profile = UserProfile::instance();
        const QString source = !profile->spotifyName().isEmpty()
            ? QStringLiteral("Spotify profile")
            : QStringLiteral("Local profile");
        accountName->setText(QStringLiteral("%1 • %2")
                                 .arg(profile->displayName(), source));
    };
    refreshAccount();
    connect(UserProfile::instance(), &UserProfile::profileChanged, this, refreshAccount);
    auto *manage = new QPushButton(QStringLiteral("Edit profile"), accountControl);
    manage->setObjectName(QStringLiteral("OutlinePill"));
    manage->setCursor(Qt::PointingHandCursor);
    connect(manage, &QPushButton::clicked, this,
            [this] { emit openProfileRequested(); });
    accountLayout->addWidget(accountName);
    accountLayout->addWidget(manage);
    addRow(QStringLiteral("Account"),
           QStringLiteral("Your Moodify profile — name, photo and bio are stored on this device"),
           accountControl, QStringLiteral("profile account name edit local spotify"));

    SpotifyClient *spotify = Backend::instance()->spotify();
    auto *spotifyControl = new QWidget(columnWidget);
    auto *spotifyLayout = new QHBoxLayout(spotifyControl);
    spotifyLayout->setContentsMargins(0, 0, 0, 0);
    spotifyLayout->setSpacing(10);
    auto *spotifyStatus = new QLabel(spotifyControl);
    spotifyStatus->setObjectName(QStringLiteral("SmallMuted"));
    auto *spotifyButton = new QPushButton(spotifyControl);
    spotifyButton->setObjectName(QStringLiteral("OutlinePill"));
    spotifyButton->setCursor(Qt::PointingHandCursor);
    spotifyLayout->addWidget(spotifyStatus);
    spotifyLayout->addWidget(spotifyButton);
    const auto refreshSpotify = [spotify, spotifyStatus, spotifyButton] {
        const bool connected = spotify->isAuthenticated();
        spotifyStatus->setText(connected ? QStringLiteral("Connected")
                                         : spotify->hasClientId()
                                               ? QStringLiteral("Not connected")
                                               : QStringLiteral("No Client ID"));
        spotifyButton->setText(connected ? QStringLiteral("Disconnect")
                                         : QStringLiteral("Connect"));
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
            clientId = QInputDialog::getText(
                this, QStringLiteral("Spotify Client ID"),
                QStringLiteral("Paste your Spotify app Client ID.\nRedirect URI: "
                               "http://127.0.0.1:8888/callback"),
                QLineEdit::Normal, QString(), &ok);
            if (!ok || clientId.trimmed().isEmpty())
                return;
            spotify->setClientId(clientId.trimmed());
        }
        spotify->beginAuth();
    });
    connect(spotify, &SpotifyClient::authenticated, this, refreshSpotify);
    connect(spotify, &SpotifyClient::authFailed, this,
            [spotifyStatus](const QString &error) { spotifyStatus->setText(error.left(80)); });
    addRow(QStringLiteral("Spotify account"),
           QStringLiteral("Sign in to load your playlists, liked songs and search results"),
           spotifyControl, QStringLiteral("spotify connect login oauth client id token"));


    YouTubeClient *youtube = Backend::instance()->youtube();
    auto *youtubeControl = new QWidget(columnWidget);
    auto *youtubeLayout = new QHBoxLayout(youtubeControl);
    youtubeLayout->setContentsMargins(0, 0, 0, 0);
    youtubeLayout->setSpacing(10);
    auto *youtubeStatus = new QLabel(youtubeControl);
    youtubeStatus->setObjectName(QStringLiteral("SmallMuted"));
    auto *youtubeButton = new QPushButton(youtubeControl);
    youtubeButton->setObjectName(QStringLiteral("OutlinePill"));
    youtubeButton->setCursor(Qt::PointingHandCursor);
    youtubeLayout->addWidget(youtubeStatus);
    youtubeLayout->addWidget(youtubeButton);
    const auto refreshYouTube = [youtube, youtubeStatus, youtubeButton] {
        const bool connected = youtube->isAuthenticated();
        youtubeStatus->setText(connected ? QStringLiteral("Connected")
                                         : youtube->hasCredentials()
                                               ? QStringLiteral("Not connected")
                                               : QStringLiteral("No credentials"));
        youtubeButton->setText(connected ? QStringLiteral("Disconnect")
                                         : QStringLiteral("Connect"));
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
            const QString clientId = QInputDialog::getText(
                this, QStringLiteral("Google OAuth"),
                QStringLiteral("Paste your Google OAuth Desktop app Client ID:"),
                QLineEdit::Normal, QString(), &ok);
            if (!ok || clientId.trimmed().isEmpty())
                return;
            const QString secret = QInputDialog::getText(
                this, QStringLiteral("Google OAuth"),
                QStringLiteral("Paste the Client Secret:"), QLineEdit::Password,
                QString(), &ok);
            if (!ok)
                return;
            youtube->setCredentials(clientId.trimmed(), secret.trimmed());
        }
        youtube->beginAuth();
    });
    connect(youtube, &YouTubeClient::authenticated, this, refreshYouTube);
    connect(youtube, &YouTubeClient::authFailed, this,
            [youtubeStatus](const QString &error) { youtubeStatus->setText(error.left(80)); });
    addRow(QStringLiteral("YouTube account"),
           QStringLiteral("Sign in to use your YouTube liked videos and subscriptions"),
           youtubeControl, QStringLiteral("youtube google oauth connect account login"));

    addSection(QStringLiteral("Audio quality"));
    auto *streaming = new QComboBox(columnWidget);
    streaming->addItems({QStringLiteral("Automatic"), QStringLiteral("Low"),
                         QStringLiteral("Normal"), QStringLiteral("High"),
                         QStringLiteral("Very High")});
    streaming->setCurrentIndex(4);
    streaming->setFixedWidth(190);
    bindCombo(streaming, QStringLiteral("moodify/settings/streamingQuality"));
    addRow(QStringLiteral("Streaming quality"),
           QStringLiteral("Higher quality uses more data"), streaming,
           QStringLiteral("bitrate download bandwidth"));

    auto *normalizeToggle = new ToggleSwitch(columnWidget);
    normalizeToggle->setChecked(true);
    bindToggle(normalizeToggle, QStringLiteral("moodify/settings/normalizeVolume"));
    addRow(QStringLiteral("Normalize volume"),
           QStringLiteral("Keep every song at a similar loudness"), normalizeToggle,
           QStringLiteral("loudness level ebu r128"));

    auto *volumeLevel = new QComboBox(columnWidget);
    volumeLevel->addItems({QStringLiteral("Quiet"), QStringLiteral("Normal"),
                           QStringLiteral("Loud")});
    volumeLevel->setCurrentIndex(1);
    volumeLevel->setFixedWidth(190);
    bindCombo(volumeLevel, QStringLiteral("moodify/settings/volumeLevel"));
    addRow(QStringLiteral("Volume level"), QStringLiteral("Adjust the target loudness"),
           volumeLevel, QStringLiteral("quiet normal loud"));

    // Normalize/volume-level are live: apply to the player as soon as
    // they change (bind* above persists first — connects run in order).
    // The level only matters while normalization is on.
    volumeLevel->setEnabled(normalizeToggle->isChecked());
    const auto applyAudio = [] { PlayerController::instance()->applyAudioSettings(); };
    connect(normalizeToggle, &ToggleSwitch::toggled, this,
            [volumeLevel, applyAudio](bool on) {
                volumeLevel->setEnabled(on);
                applyAudio();
            });
    connect(volumeLevel, &QComboBox::currentIndexChanged, this,
            [applyAudio](int) { applyAudio(); });

    auto *equalizerButton = new QPushButton(QStringLiteral("Open Equalizer"), columnWidget);
    equalizerButton->setObjectName(QStringLiteral("OutlinePill"));
    equalizerButton->setCursor(Qt::PointingHandCursor);
    connect(equalizerButton, &QPushButton::clicked, this,
            [this] { emit openEqualizerRequested(); });
    addRow(QStringLiteral("Equalizer"),
           QStringLiteral("10-band equalizer — drag the dots, with presets and a live spectrum"), equalizerButton,
           QStringLiteral("equalizer eq bass treble frequency spectrum"));

    addSection(QStringLiteral("Playback"));
    auto *crossfadeControl = new QWidget(columnWidget);
    auto *crossfadeLayout = new QHBoxLayout(crossfadeControl);
    crossfadeLayout->setContentsMargins(0, 0, 0, 0);
    crossfadeLayout->setSpacing(10);
    auto *crossfadeToggle = new ToggleSwitch(crossfadeControl);
    auto *crossfadeSlider = new QSlider(Qt::Horizontal, crossfadeControl);
    crossfadeSlider->setRange(0, 12);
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
    // enabled-state don't know about yet — sync both explicitly.
    crossfadeValue->setText(QStringLiteral("%1s").arg(crossfadeSlider->value()));
    crossfadeSlider->setEnabled(crossfadeToggle->isChecked());
    crossfadeValue->setEnabled(crossfadeToggle->isChecked());
    connect(crossfadeToggle, &ToggleSwitch::toggled, this,
            [](bool) { PlayerController::instance()->applyAudioSettings(); });
    connect(crossfadeSlider, &QSlider::valueChanged, this,
            [](int) { PlayerController::instance()->applyAudioSettings(); });
    addRow(QStringLiteral("Crossfade songs"),
           QStringLiteral("Blend the end of one song into the next"), crossfadeControl,
           QStringLiteral("fade overlap seconds"));

    auto *automixToggle = addToggleRow(
        QStringLiteral("Automix"),
        QStringLiteral("Extend your queue with similar songs and blend transitions smoothly"),
        false, QStringLiteral("mix transition seamless queue extend"),
        QStringLiteral("moodify/settings/automix"));
    connect(automixToggle, &ToggleSwitch::toggled, this,
            [](bool) { PlayerController::instance()->applyAudioSettings(); });
    addToggleRow(QStringLiteral("Autoplay similar content"),
                 QStringLiteral("When your queue ends, keep playing more songs of the same genre as the last song"), true,
                 QStringLiteral("radio continue recommendations"),
                 QStringLiteral("moodify/settings/autoplay"));
    addToggleRow(QStringLiteral("Minimize to tray"),
                 QStringLiteral("Minimizing Moodify sends it to the system tray instead of the taskbar; playback keeps running in the background"), true,
                 QStringLiteral("minimize tray taskbar background"),
                 QStringLiteral("moodify/tray/minimize"));

    addSection(QStringLiteral("Developer"));
    auto *developerToggle = addToggleRow(
        QStringLiteral("Developer mode"),
        QStringLiteral("Show advanced settings such as local server URLs, API keys and client IDs"),
        false,
        QStringLiteral("developer mode advanced dev api key client id server url lyrica jamendo discord"),
        QStringLiteral("moodify/settings/developerMode"));
    m_developerMode = developerToggle->isChecked();
    connect(developerToggle, &ToggleSwitch::toggled, this, [this](bool on) {
        m_developerMode = on;
        filterRows(m_search->text());
    });

    addSection(QStringLiteral("Lyrics (Lyrica)"), true);
    addToggleRow(QStringLiteral("Use Lyrica server"),
                 QStringLiteral("Synced lyrics from your local Lyrica server, with the built-in providers as fallback"), true,
                 QStringLiteral("lyrica lyrics server synced local"),
                 QStringLiteral("moodify/lyrica/enabled"), true);

    auto *lyricaUrlEdit = new QLineEdit(columnWidget);
    lyricaUrlEdit->setFixedWidth(270);
    lyricaUrlEdit->setPlaceholderText(QStringLiteral("http://127.0.0.1:9999"));
    lyricaUrlEdit->setText(QSettings().value(QStringLiteral("moodify/lyrica/baseUrl"),
                                             QStringLiteral("http://127.0.0.1:9999"))
                                .toString());
    connect(lyricaUrlEdit, &QLineEdit::editingFinished, this, [lyricaUrlEdit] {
        const QString url = lyricaUrlEdit->text().trimmed();
        QSettings().setValue(QStringLiteral("moodify/lyrica/baseUrl"), url);
        Backend::instance()->lyrica()->setBaseUrl(url);
    });
    addRow(QStringLiteral("Lyrica server URL"),
           QStringLiteral("Base URL of the local Lyrica API server"), lyricaUrlEdit,
           QStringLiteral("lyrica url server address"), true);

    auto *lyricaKeyEdit = new QLineEdit(columnWidget);
    lyricaKeyEdit->setFixedWidth(270);
    lyricaKeyEdit->setEchoMode(QLineEdit::Password);
    lyricaKeyEdit->setPlaceholderText(QStringLiteral("Optional API key"));
    lyricaKeyEdit->setText(
        SecureTokenStore::readSecret(QStringLiteral("moodify/lyrica/apiKey")));
    connect(lyricaKeyEdit, &QLineEdit::editingFinished, this, [lyricaKeyEdit] {
        const QString key = lyricaKeyEdit->text().trimmed();
        SecureTokenStore::writeSecret(QStringLiteral("moodify/lyrica/apiKey"), key);
        Backend::instance()->lyrica()->setApiKey(key);
    });
    addRow(QStringLiteral("Lyrica API key"),
           QStringLiteral("Only needed if your Lyrica server requires one"), lyricaKeyEdit,
           QStringLiteral("lyrica api key token"), true);

    addSection(QStringLiteral("Jamendo (free catalog)"), true);
    auto *jamendoIdEdit = new QLineEdit(columnWidget);
    jamendoIdEdit->setFixedWidth(270);
    jamendoIdEdit->setPlaceholderText(QStringLiteral("Jamendo Client ID"));
    jamendoIdEdit->setText(
        QSettings().value(QStringLiteral("moodify/jamendo/clientId"), QString()).toString());
    connect(jamendoIdEdit, &QLineEdit::editingFinished, this, [jamendoIdEdit] {
        QSettings().setValue(QStringLiteral("moodify/jamendo/clientId"),
                             jamendoIdEdit->text().trimmed());
    });
    addRow(QStringLiteral("Jamendo Client ID"),
           QStringLiteral("Free developer key from jamendo.com — enables Jamendo search results"),
           jamendoIdEdit, QStringLiteral("jamendo client id api key free catalog"), true);

    addSection(QStringLiteral("Discord Rich Presence"));
    auto *discordToggle = new ToggleSwitch(columnWidget);
    discordToggle->setChecked(
        QSettings().value(QStringLiteral("discord/enabled"), true).toBool());
    bindToggle(discordToggle, QStringLiteral("discord/enabled"));
    connect(discordToggle, &ToggleSwitch::toggled, this, [](bool on) {
        Backend::instance()->discord()->setEnabled(on);
    });
    addRow(QStringLiteral("Show music in Discord"),
           QStringLiteral("Display the song you're listening to on your Discord profile"),
           discordToggle, QStringLiteral("discord rpc rich presence"));

    auto *discordIdEdit = new QLineEdit(columnWidget);
    discordIdEdit->setFixedWidth(270);
    discordIdEdit->setPlaceholderText(QStringLiteral("Discord Application ID"));
    {
        QString discordId =
            QSettings().value(QStringLiteral("discord/applicationId"), QString()).toString();
        if (discordId.trimmed().isEmpty())
            discordId = QString::fromLatin1(DiscordRichPresence::kDefaultApplicationId);
        discordIdEdit->setText(discordId);
    }
    connect(discordIdEdit, &QLineEdit::editingFinished, this, [discordIdEdit] {
        const QString id = discordIdEdit->text().trimmed();
        QSettings().setValue(QStringLiteral("discord/applicationId"), id);
        Backend::instance()->discord()->setApplicationId(id);
    });
    addRow(QStringLiteral("Discord Application ID"),
           QStringLiteral("Create an app at discord.com/developers and paste its ID here"),
           discordIdEdit, QStringLiteral("discord application id client"), true);

    addSection(QStringLiteral("Updates"));
    addToggleRow(QStringLiteral("Check for updates automatically"),
                 QStringLiteral("Look for new Moodify releases on GitHub when the app starts"),
                 true, QStringLiteral("auto update check startup github releases"),
                 QStringLiteral("moodify/autoUpdateCheck"));
    {
        auto *updateControl = new QWidget(columnWidget);
        auto *updateLayout = new QVBoxLayout(updateControl);
        updateLayout->setContentsMargins(0, 0, 0, 0);
        updateLayout->setSpacing(6);
        auto *checkButton = new QPushButton(QStringLiteral("Check now"), updateControl);
        auto *updateStatus = new QLabel(
            QStringLiteral("Moodify %1").arg(UpdateChecker::currentVersion()), updateControl);
        updateStatus->setObjectName(QStringLiteral("MutedLabel"));
        updateLayout->addWidget(checkButton);
        updateLayout->addWidget(updateStatus);

        UpdateChecker *updater = Backend::instance()->updateChecker();
        connect(checkButton, &QPushButton::clicked, this, [updater] {
            updater->checkForUpdates();
        });
        connect(updater, &UpdateChecker::checkStarted, this,
                [checkButton, updateStatus] {
                    checkButton->setEnabled(false);
                    updateStatus->setText(QStringLiteral("Checking for updates…"));
                });
        connect(updater, &UpdateChecker::upToDate, this,
                [checkButton, updateStatus](const QString &currentVersion) {
                    checkButton->setEnabled(true);
                    updateStatus->setText(
                        QStringLiteral("You're up to date (v%1)").arg(currentVersion));
                });
        connect(updater, &UpdateChecker::updateAvailable, this,
                [checkButton, updateStatus](const QString &version, const QUrl &,
                                            qint64) {
                    checkButton->setEnabled(true);
                    updateStatus->setText(
                        QStringLiteral("Moodify %1 is available").arg(version));
                });
        connect(updater, &UpdateChecker::checkFailed, this,
                [checkButton, updateStatus](const QString &error) {
                    checkButton->setEnabled(true);
                    updateStatus->setText(QStringLiteral("Couldn't check: %1").arg(error));
                });

        addRow(QStringLiteral("App updates"),
               QStringLiteral("Check GitHub Releases for a newer Moodify build"),
               updateControl, QStringLiteral("update upgrade version github release"));
    }

    addSection(QStringLiteral("Display"));
    addToggleRow(QStringLiteral("Show the now-playing panel when you click play"),
                 QStringLiteral("Open the right-hand panel automatically"), false,
                 QStringLiteral("sidebar panel open"),
                 QStringLiteral("moodify/settings/nowPlayingOnPlay"));
    auto *announcementsToggle = addToggleRow(
        QStringLiteral("Show announcements about new releases"),
        QStringLiteral("New releases, chart hits and app updates in the bell menu"), true,
        QStringLiteral("notifications news bell releases updates"),
        QStringLiteral("moodify/settings/announcements"));
    connect(announcementsToggle, &ToggleSwitch::toggled, this,
            [this](bool) { emit settingsChanged(); });
    addToggleRow(QStringLiteral("Show notification pop-ups"),
                 QStringLiteral("Windows pop-up when a new release, chart hit or update arrives"),
                 true, QStringLiteral("windows toast popup desktop notifications popups"),
                 QStringLiteral("moodify/notifications/popups"));
    addToggleRow(QStringLiteral("Silent notifications"),
                 QStringLiteral("Notification pop-ups appear without a sound (no ping)"), true,
                 QStringLiteral("sound ping silent mute notifications popups"),
                 QStringLiteral("moodify/notifications/silent"));

    // Apply the initial (empty-search, persisted developer-mode) visibility.
    filterRows(m_search->text());

    m_column->addStretch(1);
    outer->addWidget(columnWidget, 1);
    outer->addStretch(1);
    scroll->setWidget(content);
    root->addWidget(scroll);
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
    label->setFont(Theme::font(20, QFont::Bold));
    headerLayout->addWidget(label);
    m_column->addWidget(header);
    if (developerOnly) {
        header->setVisible(m_developerMode);
        m_developerSections.append(header);
    }
}

void SettingsPage::addRow(const QString &title, const QString &subtitle, QWidget *control,
                          const QString &extraKeywords, bool developerOnly)
{
    auto *row = new QFrame(m_column->parentWidget());
    row->setObjectName(QStringLiteral("SettingRow"));
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 14, 0, 14);
    layout->setSpacing(20);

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
    layout->addLayout(text, 1);
    if (control) {
        control->setParent(row);
        layout->addWidget(control, 0, Qt::AlignVCenter);
    }

    m_column->addWidget(row);
    if (developerOnly)
        row->setVisible(m_developerMode);
    m_rows.append({row, (title + QLatin1Char(' ') + subtitle + QLatin1Char(' ')
                         + extraKeywords).toLower(), developerOnly});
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

void SettingsPage::filterRows(const QString &text)
{
    const QString query = text.trimmed().toLower();
    for (QWidget *section : m_developerSections)
        section->setVisible(m_developerMode);
    for (const Row &row : m_rows) {
        const bool matchesSearch = query.isEmpty() || row.keywords.contains(query);
        row.widget->setVisible(matchesSearch && (!row.developerOnly || m_developerMode));
    }
}
