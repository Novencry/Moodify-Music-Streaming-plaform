#include "MainWindow.h"

#include "AlbumClient.h"
#include "ArtistPage.h"
#include "ArtworkCache.h"
#include "Backend.h"
#include "IntroSplash.h"
#include "UpdateChecker.h"
#include "UpdateDialog.h"
#include "CountryChartClient.h"
#include "CountryChartsManager.h"
#include "LocalLibrary.h"
#include "DeezerAlbumClient.h"
#include "DiscordRichPresence.h"
#include "EqualizerPage.h"
#include "FullscreenPlayer.h"
#include "MiniPlayer.h"
#include "HomePage.h"
#include "LibrarySidebar.h"
#include "LyricsPage.h"
#include "Navigation.h"
#include "NowPlayingPanel.h"
#include "Player.h"
#include "PlayerBar.h"
#include "PlayerController.h"
#include "PlaylistPage.h"
#include "ProfilePage.h"
#include "SampleData.h"
#include "SavedLibrary.h"
#include "SearchPage.h"
#include "SettingsPage.h"
#include "SpotifyClient.h"
#include "SpotifyDownloader.h"
#include "Theme.h"
#include "TitleBar.h"
#include "TrackRegistry.h"
#include "MediaControls.h"
#include "ModalDialog.h"
#include "NotificationService.h"
#include "WindowsToastNotifier.h"
#include "UserProfile.h"
#include "YouTubeClient.h"
#include "YtDlp.h"

#include <QFile>
#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCursor>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QLineEdit>
#include <QPropertyAnimation>
#include <QLinearGradient>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QWindow>
#include <QResizeEvent>
#include <QScreen>
#include <QSet>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QIcon>
#include <QSystemTrayIcon>
#include <QVBoxLayout>
#include <QImage>
#include <QMetaObject>
#include <QThreadPool>
#include <algorithm>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#include <windowsx.h>
#endif


using namespace moodify;

namespace {
// The three-column layout needs this much width; below it the window
// switches to the compact layout, which fits down to kCompactMinWidth.
constexpr int kWideLayoutWidth = 1080;
constexpr int kCompactMinWidth = 640;
constexpr int kMinHeight = 680;
} // namespace

MainWindow::~MainWindow()
{
    // Parentless top-level (see toggleMiniPlayer): not a QObject
    // child, so it is not auto-deleted with this window.
    delete m_miniPlayer;
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    // Liked Songs starts empty (no demo/placeholder liked tracks); real
    // liked songs arrive via Spotify sync or in-session likes.

    // Before any track exists the window paints the dark idle backdrop:
    // pick the dark panels first so nothing builds against the light ones.
    if (!PlayerController::instance()->hasTrack())
        Theme::applyIdleTheme();

    m_backdropTimer = new QTimer(this);
    m_backdropTimer->setSingleShot(true);
    m_backdropTimer->setInterval(120);
    connect(m_backdropTimer, &QTimer::timeout, this, [this] { regenerateBackdrop(); });

    // Fires 120 ms after the last resize event of a drag: restores the
    // per-frame work that resizeEvent() pauses while dragging.
    m_resizeSettleTimer = new QTimer(this);
    m_resizeSettleTimer->setSingleShot(true);
    m_resizeSettleTimer->setInterval(120);
    connect(m_resizeSettleTimer, &QTimer::timeout, this, [this] {
        m_resizing = false;
        if (m_playerBar && m_playerBar->graphicsEffect())
            m_playerBar->graphicsEffect()->setEnabled(true);
        updateBackdrop();
    });


    m_backdropFade = new QVariantAnimation(this);
    m_backdropFade->setDuration(420);
    m_backdropFade->setEasingCurve(Theme::easeOutQuint());
    connect(m_backdropFade, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_backdropFadeProgress = value.toReal();
                update();
            });
    connect(m_backdropFade, &QVariantAnimation::finished, this, [this] {
        m_backdropFadeProgress = 1.0;
        m_backdropOld = QPixmap();
        update();
    });
    setupUi();
    setupPages();
    setupTray();
    // Windows 11 media controls (SMTC flyout / lock screen / media
    // keys) publish transport for the current track; the tray icon
    // itself only keeps the simple Show/Close menu (see setupTray()).
    m_mediaControls = new moodify::MediaControls(this);
    // Windows toast pop-ups for new bell notifications (cover art +
    // song name; silent per Settings). Gated in connectSignals().
    m_toastNotifier = new moodify::WindowsToastNotifier(this);
    connectSignals();

    // Country Top 50 (free iTunes chart feed, no API key) in the global
    // search bar dropdown, topped by the persistent search history.
    // SearchPage owns/persists the history; keep the completer in sync.
    m_countryCharts = new moodify::CountryChartsManager(this);
    m_countryCharts->setCountry(
        QSettings().value(QStringLiteral("moodify/lastfm/country"),
                          QStringLiteral("philippines"))
            .toString());
    m_countryCharts->attachToSearchBar(m_titleBar->searchEdit());
    m_countryCharts->setSearchHistory(m_searchPage->searchHistory());
    connect(m_searchPage, &SearchPage::historyChanged, this,
            [this](const QStringList &history) {
                if (m_countryCharts)
                    m_countryCharts->setSearchHistory(history);
            });

    connect(m_countryCharts, &moodify::CountryChartsManager::trackSelected, this,
            [this](const QString &title, const QString &artist) {
                const QString query = artist.isEmpty()
                    ? title
                    : title + QStringLiteral(" - ") + artist;
                m_searchPage->recordSearch(query);
                m_titleBar->searchEdit()->setText(query);
                m_titleBar->searchEdit()->setFocus();
            });
    connect(m_countryCharts, &moodify::CountryChartsManager::chartsUpdated, this,
            [this](const QList<moodify::ChartTrack> &tracks) {
                m_homePage->setChartTracks(tracks, m_countryCharts->country());
                m_sidebar->setChartTracks(tracks);
            });
    m_sidebar->setSavedAlbums(SavedLibrary::instance()->albums());
    m_sidebar->setSavedArtists(SavedLibrary::instance()->artists());
    m_sidebar->setSavedPlaylists(SavedLibrary::instance()->playlists());
    refreshRecentlyPlayed();
    navigateTo(m_homePage);
    restoreSpotifySession();
    restoreUiState();
    updateBackdrop();

    // First-launch intro splash (candle loader), shown once.
    if (IntroSplash::shouldShow()) {
        QTimer::singleShot(250, this, [this] { IntroSplash::showIfFirst(this); });
    }
}

void MainWindow::setupUi()
{
    setWindowTitle(QStringLiteral("Moodify"));
    setWindowFlag(Qt::FramelessWindowHint);
    setMinimumSize(kCompactMinWidth, kMinHeight);
    resize(1440, 900);
    enableNativeSnap();






    qApp->installNativeEventFilter(this);
    qApp->installEventFilter(this);

    auto *central = new QWidget(this);
    central->setObjectName(QStringLiteral("RootWindow"));
    setCentralWidget(central);

    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    m_titleBar = new TitleBar(central);
    root->addWidget(m_titleBar);

    m_splitter = new QSplitter(Qt::Horizontal, central);
    m_splitter->setHandleWidth(8);
    m_splitter->setChildrenCollapsible(false);

    m_sidebar = new LibrarySidebar(m_splitter);

    auto *centerCard = new QFrame(m_splitter);
    m_centerCard = centerCard;
    centerCard->setObjectName(QStringLiteral("ContentCard"));
    centerCard->setAttribute(Qt::WA_StyledBackground);
    // (sanded-glass background comes from the app stylesheet)
    auto *centerLayout = new QVBoxLayout(centerCard);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    m_stack = new QStackedWidget(centerCard);
    Theme::roundClip(m_stack, Theme::kContentCardRadius - Theme::kContentCardBorder);
    centerLayout->addWidget(m_stack);


    m_pageFade = new QGraphicsOpacityEffect(m_stack);
    m_pageFade->setOpacity(1.0);
    // A permanently *enabled* graphics effect forces the whole content
    // area through an offscreen render every frame (very visible as
    // resize-drag jank). Keep it installed but disabled while idle, and
    // enable it only for the 170 ms transition (see updateNavButtons).
    // (Repeatedly installing/uninstalling the effect crashes in QtWidgets.)
    m_pageFade->setEnabled(false);
    m_pageFadeAnimation = new QPropertyAnimation(m_pageFade, "opacity", this);
    m_pageFadeAnimation->setDuration(240);
    m_pageFadeAnimation->setEasingCurve(Theme::easeOutQuint());
    connect(m_pageFadeAnimation, &QPropertyAnimation::finished, this, [this] {
        m_pageFade->setEnabled(false);
    });
    // No position slide: m_stack is managed by centerLayout, which
    // reasserts the layout geometry on activation (resize/show), so an
    // animated "pos" fought the layout — the stack jumped back to its
    // home spot mid-animation or snapped on the next layout pass, and
    // the cached home pos captured before first layout was stale. The
    // fade alone (fast-start quint settle) reads smoother and never
    // fights the layout.

    m_rightPanel = new NowPlayingPanel(m_splitter);
    m_rightPanelWideMax = m_rightPanel->maximumWidth();

    m_splitter->addWidget(m_sidebar);
    m_splitter->addWidget(centerCard);
    m_splitter->addWidget(m_rightPanel);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setStretchFactor(2, 0);
    m_splitter->setSizes({280, 900, 340});
    root->addWidget(m_splitter, 1);

    m_playerBar = new PlayerBar(central);
    // Floating pill: inset from the panel edges so the blurred backdrop
    // frames it (reference style), layout otherwise unchanged.
    auto *playerRow = new QHBoxLayout;
    playerRow->setContentsMargins(10, 0, 10, 2);
    playerRow->setSpacing(0);
    playerRow->addWidget(m_playerBar);
    root->addLayout(playerRow);
}

void MainWindow::setupPages()
{
    m_homePage = new HomePage(this);
    m_searchPage = new SearchPage(this);
    // Settings/Profile/Lyrics are created lazily by ensure*Page() on
    // first visit (navigateTo adds them to the stack then).

    for (QWidget *page : {static_cast<QWidget *>(m_homePage), static_cast<QWidget *>(m_searchPage)})
        m_stack->addWidget(page);
}

LyricsPage *MainWindow::ensureLyricsPage()
{
    if (!m_lyricsPage) {
        m_lyricsPage = new LyricsPage(this);
        connect(m_lyricsPage, &LyricsPage::closeRequested, this, &MainWindow::closeLyrics);
    }
    return m_lyricsPage;
}

ProfilePage *MainWindow::ensureProfilePage()
{
    if (!m_profilePage) {
        m_profilePage = new ProfilePage(this);
        if (!m_spotifyPlaylists.isEmpty())
            m_profilePage->setSpotifyPlaylists(m_spotifyPlaylists);
    }
    return m_profilePage;
}

SettingsPage *MainWindow::ensureSettingsPage()
{
    if (!m_settingsPage) {
        m_settingsPage = new SettingsPage(this);
        connect(m_settingsPage, &SettingsPage::openEqualizerRequested, this,
                &MainWindow::openEqualizer);
        connect(m_settingsPage, &SettingsPage::openProfileRequested, this,
                [this] { openProfile(); });
        connect(m_settingsPage, &SettingsPage::settingsChanged, this, [this] {
            applyAnnouncementsEnabled();
        });
    }
    return m_settingsPage;
}

EqualizerPage *MainWindow::ensureEqualizerPage()
{
    if (!m_eqPage) {
        m_eqPage = new EqualizerPage(this);
        connect(m_eqPage, &EqualizerPage::equalizerChanged, this,
                [this](bool enabled, double preampDb,
                       const std::array<double, Player::kBandCount> &gains) {
                    Backend::instance()->player()->setEqualizer(enabled, preampDb, gains);
                    m_playerBar->setEqualizerActive(enabled);
                });
        connect(Backend::instance()->player(), &Player::audioMetrics, this,
                [this](qreal, qreal, const QVector<qreal> &bands) {
                    if (m_eqPage)
                        m_eqPage->setAudioBands(bands);
                });
    }
    return m_eqPage;
}

void MainWindow::connectSignals()
{
    connect(m_titleBar, &TitleBar::themeModeChanged, this, [] {
        // Cycling back to Dynamic re-derives dark/accent from the
        // current artwork (or the idle backdrop); Dark/Light were applied
        // by setThemeMode.
        if (Theme::themeMode() != Theme::ThemeMode::Dynamic)
            return;
        if (PlayerController::instance()->hasTrack())
            Theme::applyTrackTheme(PlayerController::instance()->currentTrack());
        else
            Theme::applyIdleTheme();
    });

    // Auto-update: check GitHub Releases shortly after startup (opt-out
    // in Settings), confirm via UpdateDialog, download the installer,
    // then — only after playback and the bundled ffmpeg/yt-dlp helpers
    // are stopped — launch it and quit. Launching setup while those
    // helpers still run was the source of NSIS's "Error opening file
    // for writing: …\ffmpeg.exe" on update installs; the installer
    // itself now also closes a running Moodify (see Moodify.nsi) as a
    // safety net for manual setup runs.
    UpdateChecker *updater = Backend::instance()->updateChecker();
    connect(updater, &UpdateChecker::updateAvailable, this,
            [this, updater](const QString &version, const QUrl &downloadUrl,
                            qint64 installerBytes) {
                // Announcements off = no modal popup; the version is
                // still recorded as a bell notification (its own
                // connect below) and resurfaces when re-enabled.
                if (!QSettings().value(QStringLiteral("moodify/settings/announcements"), true).toBool())
                    return;
                // A manual "Check now" from Settings can re-fire this
                // while a prompt is already up: refresh it, don't stack
                // a second download flow on top.
                if (UpdateDialog *existing = findChild<UpdateDialog *>()) {
                    existing->showAvailable(version, UpdateChecker::currentVersion(),
                                            installerBytes);
                    return;
                }

                auto *dialog = new UpdateDialog(this);
                dialog->setAttribute(Qt::WA_DeleteOnClose);
                dialog->setProperty("downloadCancelled", false);
                connect(dialog, &UpdateDialog::downloadRequested, this,
                        [dialog, updater, downloadUrl] {
                            dialog->setProperty("downloadCancelled", false);
                            dialog->showDownloading();
                            updater->downloadUpdate(downloadUrl);
                        });
                connect(dialog, &UpdateDialog::downloadCancelRequested, this,
                        [dialog, updater] {
                            dialog->setProperty("downloadCancelled", true);
                            updater->cancelDownload();
                            dialog->close();
                        });
                connect(dialog, &UpdateDialog::installRequested, this,
                        [this, dialog] {
                            dialog->showInstalling();
                            // Kill the DSP ffmpeg child and any yt-dlp
                            // download *before* setup starts extracting,
                            // so it can overwrite ffmpeg.exe/yt-dlp.exe.
                            Backend::instance()->player()->stop();
                            Backend::instance()->ytdlp()->stopAllProcesses();
                            const QPointer<UpdateDialog> guard(dialog);
                            // TerminateProcess is async: give the helpers
                            // a beat to actually exit (releasing their
                            // image locks) before launching the installer.
                            QTimer::singleShot(400, this, [this, guard] {
                                if (!guard)
                                    return;
                                const QString filePath =
                                    guard->property("updateFilePath").toString();
                                if (QProcess::startDetached(filePath)) {
                                    guard->close();
                                    qApp->quit();
                                } else {
                                    guard->showFailed(tr("Could not start the "
                                                         "installer at %1.")
                                                          .arg(filePath));
                                }
                            });
                        });
                connect(updater, &UpdateChecker::downloadProgress, dialog,
                        [dialog](qint64 received, qint64 total) {
                            dialog->setDownloadProgress(received, total);
                        });
                connect(updater, &UpdateChecker::downloadFinished, dialog,
                        [dialog, version](const QString &filePath) {
                            dialog->setProperty("updateFilePath", filePath);
                            dialog->showReadyToInstall(version);
                        });
                connect(updater, &UpdateChecker::downloadFailed, dialog,
                        [dialog](const QString &error) {
                            if (dialog->property("downloadCancelled").toBool())
                                return;
                            dialog->showFailed(error);
                        });
                dialog->showAvailable(version, UpdateChecker::currentVersion(),
                                      installerBytes);
            });
    QTimer::singleShot(4000, this, [updater] {
        if (QSettings().value(QStringLiteral("moodify/autoUpdateCheck"), true).toBool())
            updater->checkForUpdates();
    });
    connect(m_titleBar, &TitleBar::backClicked, this, &MainWindow::goBack);
    connect(m_titleBar, &TitleBar::forwardClicked, this, &MainWindow::goForward);
    connect(m_titleBar, &TitleBar::homeClicked, this, &MainWindow::openHome);
    connect(m_titleBar, &TitleBar::searchChanged, this, [this](const QString &text) {
        m_searchPage->setQuery(text);
        if (!text.trimmed().isEmpty())
            navigateTo(m_searchPage);
    });
    // Persist searches once the user submits (Enter) or leaves the bar,
    // rather than recording every keystroke.
    connect(m_titleBar->searchEdit(), &QLineEdit::editingFinished, this, [this] {
        m_searchPage->recordSearch(m_searchPage->query());
    });
    connect(m_titleBar, &TitleBar::profileActionRequested, this, [this](const QString &action) {
        if (action == QLatin1String("Profile"))
            openProfile();
        else if (action == QLatin1String("Settings") || action == QLatin1String("Account"))
            openSettings();
        else if (action == QLatin1String("Log out")) {
            SpotifyClient *spotify = Backend::instance()->spotify();
            YouTubeClient *youtube = Backend::instance()->youtube();
            const bool wasConnected = spotify->isAuthenticated() || youtube->isAuthenticated();
            if (spotify->isAuthenticated())
                spotify->disconnectSpotify();
            if (youtube->isAuthenticated())
                youtube->disconnectYouTube();
            m_spotifyPlaylists.clear();
            m_spotifyPlaylistNames.clear();
            m_sidebar->setSpotifyLibrary({});
            m_sidebar->setYouTubeLikedAvailable(false);
            if (m_profilePage)
                m_profilePage->setSpotifyPlaylists({});
            UserProfile::instance()->clearSpotifyName();
            QMessageBox::information(
                this, QStringLiteral("Log out"),
                wasConnected
                    ? QStringLiteral("Signed out of your connected accounts. "
                                     "Your local profile, playlists and listening history stay on this device.")
                    : QStringLiteral("You are using a local profile — there is no account to sign out of."));
        }
    });

    // Direct Spotify downloader: route its progress through the player
    // status bar so saving a playlist to mp3 is visible next to playback.
    if (auto *downloader = Backend::instance()->downloader()) {
        connect(downloader, &SpotifyDownloader::progress, this,
                [](int done, int total, const QString &status) {
                    if (total <= 0) {
                        emit PlayerController::instance()->statusChanged(status);
                        return;
                    }
                    emit PlayerController::instance()->statusChanged(
                        QStringLiteral("%1 (%2/%3)").arg(status).arg(done).arg(total));
                });
        connect(downloader, &SpotifyDownloader::batchFinished, this,
                [](int ok, int failed) {
                    const QString message = failed == 0
                        ? QStringLiteral("Downloaded %1 songs").arg(ok)
                        : QStringLiteral("Downloaded %1 songs (%2 failed)").arg(ok).arg(failed);
                    emit PlayerController::instance()->statusChanged(message);
                });
    }

    // Notifications: the service (public chart/release APIs + app
    // updates) feeds the title-bar bell; clicks navigate by category.
    NotificationService *notifications = Backend::instance()->notifications();
    connect(notifications, &NotificationService::notificationsChanged, this,
            [this](const QList<NotificationItem> &items) {
                m_titleBar->setNotifications(items);
            });
    m_titleBar->setNotifications(notifications->notifications());
    applyAnnouncementsEnabled();

    // Persistent profile identity → title-bar account button/popover.
    m_titleBar->setProfileName(UserProfile::instance()->displayName());
    connect(UserProfile::instance(), &UserProfile::profileChanged, this, [this] {
        m_titleBar->setProfileName(UserProfile::instance()->displayName());
    });
    connect(m_titleBar, &TitleBar::markAllNotificationsRead, notifications,
            &NotificationService::markAllRead);
    connect(m_titleBar, &TitleBar::notificationsOpened, notifications,
            &NotificationService::refresh);
    connect(updater, &UpdateChecker::updateAvailable, this,
            [notifications](const QString &version, const QUrl &, qint64) {
                notifications->addUpdateNotification(version);
            });
    connect(m_titleBar, &TitleBar::notificationActivated, this,
            [this](const NotificationItem &item) { activateNotificationItem(item); });
    // Windows toast pop-up for each newly arrived notification,
    // unless pop-ups/announcements are off in Settings or the user is
    // already looking at this window (the bell badge covers that).
    connect(notifications, &NotificationService::notificationAdded, this,
            [this](const NotificationItem &item) {
                if (!m_toastNotifier)
                    return;
                const QSettings settings;
                if (!settings.value(QStringLiteral("moodify/notifications/popups"), true).toBool())
                    return;
                if (!settings.value(QStringLiteral("moodify/settings/announcements"), true).toBool())
                    return;
                if (isVisible() && isActiveWindow())
                    return;
                m_toastNotifier->show(item);
            });

    connect(m_playerBar, &PlayerBar::nowPlayingToggled, this, [this] {
        if (m_rightPanel->isVisible()) {
            m_rightPanel->hide();
        } else {
            m_rightPanel->show();
            m_rightPanel->showNowPlayingView();
        }
    });
    connect(m_playerBar, &PlayerBar::queueToggled, this, [this] {
        m_rightPanel->show();
        m_rightPanel->showQueueView();
    });
    connect(m_playerBar, &PlayerBar::lyricsRequested, this, &MainWindow::openLyrics);
    connect(m_playerBar, &PlayerBar::fullscreenRequested, this, &MainWindow::toggleFullscreen);
    connect(m_playerBar, &PlayerBar::miniPlayerRequested, this, &MainWindow::toggleMiniPlayer);
    connect(m_playerBar, &PlayerBar::equalizerRequested, this, &MainWindow::openEqualizer);
    m_playerBar->setEqualizerActive(Backend::instance()->player()->eqEnabled());



    connect(PlayerController::instance(), &PlayerController::trackChanged, this,
            [this](const Track &) { regenerateBackdrop(); });
    connect(PlayerController::instance(), &PlayerController::trackSettled, this,
            [this](const Track &) { applyTrackTheme(); });
    // Settings → Display → "show the now-playing panel when you click
    // play": opening the right-hand panel on the transition into
    // Playing covers both the play button and track changes.
    connect(PlayerController::instance(), &PlayerController::playbackStateChanged, this,
            [this](bool playing) {
                if (playing
                    && QSettings().value(QStringLiteral("moodify/settings/nowPlayingOnPlay"), false).toBool()) {
                    m_rightPanel->show();
                    m_rightPanel->showNowPlayingView();
                }
            });
    connect(ArtworkCache::instance(), &ArtworkCache::artworkReady, this,
            [this](const QString &key) {
                PlayerController *player = PlayerController::instance();
                if (player->hasTrack() && ArtworkCache::keyFor(player->currentTrack()) == key) {
                    regenerateBackdrop();
                    applyTrackTheme();
                }
            });

    connect(m_sidebar, &LibrarySidebar::openPlaylistRequested, this, &MainWindow::openPlaylist);
    connect(m_sidebar, &LibrarySidebar::openLikedSongsRequested, this,
            &MainWindow::openLikedSongs);
    connect(m_sidebar, &LibrarySidebar::openSpotifyLikedSongsRequested, this,
            &MainWindow::openSpotifyLikedSongs);
    connect(m_sidebar, &LibrarySidebar::openArtistRequested, this, [this](int id) {
        if (const ArtistInfo *artist = SampleData::instance().artistById(id))
            openArtist(artist->name);
    });
    connect(m_sidebar, &LibrarySidebar::openAlbumRequested, this, [this](int id) {
        if (const AlbumInfo *album = SampleData::instance().albumById(id))
            openAlbum(album->title);
    });

    connect(m_searchPage, &SearchPage::searchRequested, this, [this](const QString &query) {
        m_searchPage->recordSearch(query);
        m_titleBar->searchEdit()->setText(query);
    });

    Navigation *navigation = Navigation::instance();
    connect(navigation, &Navigation::openArtistRequested, this, &MainWindow::openArtist);
    connect(navigation, &Navigation::openAlbumRequested, this, &MainWindow::openAlbum);
    connect(navigation, &Navigation::openPlaylistRequested, this, &MainWindow::openPlaylist);
    connect(navigation, &Navigation::openLyricsRequested, this, &MainWindow::openLyrics);
    connect(navigation, &Navigation::openProfileRequested, this, &MainWindow::openProfile);
    connect(navigation, &Navigation::openSettingsRequested, this, &MainWindow::openSettings);
    connect(navigation, &Navigation::openHomeRequested, this, &MainWindow::openHome);
    connect(navigation, &Navigation::openLocalPlaylistRequested, this,
            &MainWindow::openLocalPlaylist);
    connect(navigation, &Navigation::openSpotifyPlaylistRequested, this,
            &MainWindow::openSpotifyPlaylist);
    connect(navigation, &Navigation::openLikedSongsRequested, this,
            &MainWindow::openLikedSongs);
    connect(navigation, &Navigation::openSpotifyLikedSongsRequested, this,
            &MainWindow::openSpotifyLikedSongs);


    SpotifyClient *spotify = Backend::instance()->spotify();
    connect(m_sidebar, &LibrarySidebar::openSpotifyPlaylistRequested, this,
            &MainWindow::openSpotifyPlaylist);

    connect(SavedLibrary::instance(), &SavedLibrary::libraryChanged, this, [this] {
        m_sidebar->setSavedAlbums(SavedLibrary::instance()->albums());
        m_sidebar->setSavedArtists(SavedLibrary::instance()->artists());
        m_sidebar->setSavedPlaylists(SavedLibrary::instance()->playlists());
    });
    connect(m_sidebar, &LibrarySidebar::openSavedAlbumRequested, this,
            [this](const QString &title) { openAlbum(title); });
    connect(m_sidebar, &LibrarySidebar::openSavedArtistRequested, this,
            [this](const QString &name) { openArtist(name); });
    connect(m_sidebar, &LibrarySidebar::openSavedPlaylistRequested, this,
            [this](const QString &kind, const QString &id, const QString &title) {
                if (kind == QLatin1String("spotify")) {
                    openSpotifyPlaylist(id);
                } else if (kind == QLatin1String("youtube")) {
                    if (id == QLatin1String("liked"))
                        openYouTubeLiked();
                } else {
                    // Unknown kinds (the placeholder sample playlists were
                    // removed) have nothing to open.
                    Q_UNUSED(title);
                }
            });
    connect(m_sidebar, &LibrarySidebar::openLocalPlaylistRequested, this,
            &MainWindow::openLocalPlaylist);

    connect(spotify, &SpotifyClient::playlistsLoaded, this,
            [this](const QVector<SpotifyPlaylist> &playlists) {
                QVector<RemotePlaylist> remote;
                remote.reserve(playlists.size());
                m_spotifyPlaylistNames.clear();
                for (const SpotifyPlaylist &playlist : playlists) {
                    remote.append({playlist.id, playlist.name, playlist.owner,
                                   playlist.trackCount, playlist.imageUrl});
                    m_spotifyPlaylistNames.insert(playlist.id, playlist.name);
                }
                m_spotifyPlaylists = remote;
                m_sidebar->setSpotifyLibrary(remote);
                if (m_profilePage)
                    m_profilePage->setSpotifyPlaylists(remote);
                qInfo() << "Spotify playlists loaded:" << remote.size();
            });

    connect(spotify, &SpotifyClient::playlistTracksLoaded, this,
            [this](const QString &playlistId, const QVector<Track> &tracks) {
                if (playlistId != m_pendingSpotifyPlaylistId)
                    return;
                m_pendingSpotifyPlaylistId.clear();
                PlaylistInfo info;
                info.title = m_spotifyPlaylistNames.value(playlistId,
                                                          QStringLiteral("Spotify Playlist"));
                info.description = QStringLiteral("Loaded from your Spotify library.");
                info.creator = QStringLiteral("Spotify");
                info.isPublic = false;
                info.tracks = tracks;
                for (Track &track : info.tracks)
                    ensureDisplayData(track);
                // Dynamic header tint from the artwork (first track),
                // falling back to the live dynamic accent — not fixed green.
                info.color1 = !info.tracks.isEmpty() && info.tracks.first().color1.isValid()
                                  ? info.tracks.first().color1
                                  : Theme::accent();
                info.color2 = !info.tracks.isEmpty() && info.tracks.first().color2.isValid()
                                  ? info.tracks.first().color2
                                  : Theme::accent().darker(150);
                auto *page = new PlaylistPage(info, this);
                page->setLibraryKey(QStringLiteral("spotify"), playlistId, info.title);
                navigateTo(page);
            });

    connect(spotify, &SpotifyClient::savedTracksLoaded, this,
            [this](const QVector<Track> &tracks) {
                if (!m_pendingLikedSongsOpen)
                    return;
                m_pendingLikedSongsOpen = false;
                PlaylistInfo liked;
                liked.title = QStringLiteral("Spotify Liked Songs");
                liked.description = QStringLiteral("Your saved tracks from Spotify.");
                liked.creator = QStringLiteral("Spotify");
                liked.isPublic = false;
                liked.tracks = tracks;
                for (Track &track : liked.tracks)
                    ensureDisplayData(track);
                liked.color1 = !liked.tracks.isEmpty() && liked.tracks.first().color1.isValid()
                                   ? liked.tracks.first().color1
                                   : Theme::accent();
                liked.color2 = !liked.tracks.isEmpty() && liked.tracks.first().color2.isValid()
                                   ? liked.tracks.first().color2
                                   : Theme::accent().darker(150);
                navigateTo(new PlaylistPage(liked, this));
            });

    connect(spotify, &SpotifyClient::profileLoaded, this, [this](const SpotifyProfile &profile) {
        if (!profile.valid)
            return;
        qInfo() << "Spotify profile:" << profile.name << profile.country;
        // Persisted on the local profile (ProfilePage and the title
        // bar follow UserProfile::profileChanged).
        UserProfile::instance()->setSpotifyName(profile.name);
    });

    connect(spotify, &SpotifyClient::recentlyPlayedLoaded, this,
            [this](const QVector<Track> &tracks) {
                m_remoteRecentTracks = tracks;
                refreshRecentlyPlayed();
            });
    connect(PlayerController::instance(), &PlayerController::playHistoryChanged, this,
            [this](const QVector<Track> &) { refreshRecentlyPlayed(); });


    connect(spotify, &SpotifyClient::feedFailed, this,
            [](const QString &error) { qInfo() << "Spotify feed failed:" << error; });


    YouTubeClient *youtube = Backend::instance()->youtube();
    connect(m_sidebar, &LibrarySidebar::openYouTubeLikedRequested, this,
            &MainWindow::openYouTubeLiked);
    connect(youtube, &YouTubeClient::likedVideosLoaded, this, [this](const QVector<Track> &tracks) {
        if (!m_pendingYouTubeLikedOpen)
            return;
        m_pendingYouTubeLikedOpen = false;
        PlaylistInfo info;
        info.title = QStringLiteral("Liked Videos");
        info.description = QStringLiteral("Videos you liked on YouTube.");
        info.creator = QStringLiteral("YouTube");
        info.isPublic = false;
        info.color1 = QColor("#DC2626");
        info.color2 = QColor("#7F1D1D");
        info.tracks = tracks;
        for (Track &track : info.tracks)
            ensureDisplayData(track);
        auto *page = new PlaylistPage(info, this);
        page->setLibraryKey(QStringLiteral("youtube"), QStringLiteral("liked"), info.title);
        navigateTo(page);
    });
    connect(youtube, &YouTubeClient::authenticated, this, [this] {
        m_sidebar->setYouTubeLikedAvailable(true);
        Backend::instance()->youtube()->fetchLikedVideos(50);
    });
    // Spotify liked stays a separate sidebar entry from local likes:
    // it appears on sign-in and disappears on sign-out, while the local
    // Liked Songs entry is always there.
    connect(spotify, &SpotifyClient::authenticated, this, [this] {
        m_sidebar->setSpotifyLikedAvailable(true);
    });
    connect(spotify, &SpotifyClient::signedOut, this, [this] {
        m_sidebar->setSpotifyLikedAvailable(false);
    });


    // The home Top 50 row is fed by CountryChartsManager (see ctor);
    // CountryChartClient remains available via Backend for other uses.


    AlbumClient *albumClient = Backend::instance()->albumClient();
    connect(albumClient, &AlbumClient::albumTracksLoaded, this,
            [this](const QString &albumTitle, const QString &artist,
                   const QVector<Track> &tracks) {
                if (m_pendingAlbumStage != 3 || albumTitle != m_pendingAlbumTitle
                    || tracks.isEmpty())
                    return;
                applyFetchedAlbumTracks(albumTitle, artist, tracks);
            });
    connect(albumClient, &AlbumClient::albumFetchFailed, this,
            [this](const QString &albumTitle, const QString &error) {
                if (m_pendingAlbumStage != 3 || albumTitle != m_pendingAlbumTitle)
                    return;
                qInfo() << "Album fetch failed for" << albumTitle << ":" << error;
                clearPendingAlbum();
            });

    DeezerAlbumClient *deezerClient = Backend::instance()->deezerAlbumClient();
    connect(deezerClient, &DeezerAlbumClient::albumTracksLoaded, this,
            [this](const QString &albumTitle, const QString &artist,
                   const QVector<Track> &tracks) {
                if (m_pendingAlbumStage != 1 || albumTitle != m_pendingAlbumTitle
                    || tracks.isEmpty())
                    return;
                applyFetchedAlbumTracks(albumTitle, artist, tracks);
            });
    connect(deezerClient, &DeezerAlbumClient::albumFetchFailed, this,
            [this](const QString &albumTitle, const QString &error) {
                if (m_pendingAlbumStage != 1 || albumTitle != m_pendingAlbumTitle)
                    return;
                qInfo() << "Deezer album fetch failed for" << albumTitle << ":" << error;
                SpotifyClient *spotify = Backend::instance()->spotify();
                if (spotify && spotify->isAuthenticated()) {
                    m_pendingAlbumStage = 2;
                    spotify->fetchAlbumTracksBySearch(m_pendingAlbumTitle,
                                                      m_pendingAlbumArtist);
                } else {
                    m_pendingAlbumStage = 3;
                    Backend::instance()->albumClient()->fetchAlbumTracks(
                        m_pendingAlbumTitle, m_pendingAlbumArtist);
                }
            });

    SpotifyClient *spotifyClient = Backend::instance()->spotify();
    connect(spotifyClient, &SpotifyClient::albumTracksLoaded, this,
            [this](const QString &albumId, const QVector<Track> &tracks) {
                if (tracks.isEmpty()
                    || (m_pendingAlbumStage != 0 && m_pendingAlbumStage != 2))
                    return;
                const bool byId = !m_pendingAlbumId.isEmpty() && albumId == m_pendingAlbumId;
                const bool bySearch = m_pendingAlbumStage == 2
                    && (tracks.first().album.compare(m_pendingAlbumTitle,
                                                     Qt::CaseInsensitive) == 0
                        || tracks.first().album.contains(m_pendingAlbumTitle,
                                                         Qt::CaseInsensitive)
                        || m_pendingAlbumTitle.contains(tracks.first().album,
                                                        Qt::CaseInsensitive));
                if (!byId && !bySearch)
                    return;
                applyFetchedAlbumTracks(tracks.first().album, tracks.first().artist, tracks);
            });
    connect(spotifyClient, &SpotifyClient::albumTracksFailed, this,
            [this](const QString &albumId, const QString &error) {
                if (m_pendingAlbumStage == 0) {
                    if (!m_pendingAlbumId.isEmpty() && albumId != m_pendingAlbumId)
                        return;
                    qInfo() << "Spotify album fetch by ID failed for"
                            << m_pendingAlbumTitle << ":" << error;

                    m_pendingAlbumStage = 1;
                    m_pendingAlbumId.clear();
                    Backend::instance()->deezerAlbumClient()->fetchAlbumTracks(
                        m_pendingAlbumTitle, m_pendingAlbumArtist);
                } else if (m_pendingAlbumStage == 2) {
                    qInfo() << "Spotify album search failed for" << m_pendingAlbumTitle
                            << ":" << error;
                    m_pendingAlbumStage = 3;
                    Backend::instance()->albumClient()->fetchAlbumTracks(
                        m_pendingAlbumTitle, m_pendingAlbumArtist);
                }
            });


    PlayerController *discordPlayer = PlayerController::instance();
    const auto publishDiscordTrack = [this, discordPlayer] {
        if (!discordPlayer->hasTrack() || !discordPlayer->isPlaying())
            return;
        const Track &track = discordPlayer->currentTrack();
        QString artworkUrl = track.artworkUrl;
        if (!artworkUrl.startsWith(QStringLiteral("http"))
            && track.source == TrackSource::YouTube && !track.id.isEmpty())
            artworkUrl = QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg").arg(track.id);
        Backend::instance()->discord()->updateTrack(
            track.title, track.artist, track.album,
            QDateTime::currentSecsSinceEpoch() - discordPlayer->positionSeconds(), artworkUrl,
            track.durationSec);
    };
    connect(discordPlayer, &PlayerController::trackChanged, this,
            [publishDiscordTrack](const Track &) { publishDiscordTrack(); });
    connect(discordPlayer, &PlayerController::playbackStateChanged, this,
            [this, publishDiscordTrack](bool playing) {
                DiscordRichPresence *discord = Backend::instance()->discord();
                if (!playing)
                    discord->clear();
                else
                    publishDiscordTrack();
            });
    if (discordPlayer->hasTrack() && discordPlayer->isPlaying())
        publishDiscordTrack();
}

void MainWindow::restoreUiState()
{
    QSettings settings;
    const QByteArray geometry = settings.value(QStringLiteral("moodify/geometry")).toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);
    const QByteArray splitterState = settings.value(QStringLiteral("moodify/splitter")).toByteArray();
    if (!splitterState.isEmpty())
        m_splitter->restoreState(splitterState);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    Backend::instance()->discord()->clear();
    {
        QSettings settings;
        if (!isFullScreen())
            settings.setValue(QStringLiteral("moodify/geometry"), saveGeometry());
        if (!m_compact)
            settings.setValue(QStringLiteral("moodify/splitter"), m_splitter->saveState());
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::activateNotificationItem(const NotificationItem &item)
{
    Backend::instance()->notifications()->markRead(item.id);
    switch (item.category) {
    case NotificationCategory::NewRelease:
        if (!item.target.isEmpty())
            emit Navigation::instance()->openAlbumRequested(item.target);
        break;
    case NotificationCategory::TopChart: {
        const QString query = item.artist.isEmpty()
                                  ? item.target
                                  : item.artist + QLatin1Char(' ') + item.target;
        if (!query.isEmpty()) {
            m_searchPage->recordSearch(query);
            m_titleBar->searchEdit()->setText(query);
            m_titleBar->searchEdit()->setFocus();
        }
        break;
    }
    case NotificationCategory::AppUpdate:
        // Re-runs the check in connectSignals(), whose prompt offers
        // the download/install flow.
        Backend::instance()->updateChecker()->checkForUpdates();
        break;
    }
}

bool MainWindow::activateNotificationById(const QString &id)
{
    if (id.isEmpty())
        return false;
    for (const NotificationItem &item : Backend::instance()->notifications()->notifications()) {
        if (item.id == id) {
            activateNotificationItem(item);
            return true;
        }
    }
    return false;
}

void MainWindow::applyAnnouncementsEnabled()
{
    const bool enabled =
        QSettings().value(QStringLiteral("moodify/settings/announcements"), true).toBool();
    if (m_titleBar)
        m_titleBar->setNotificationsEnabled(enabled);
    if (enabled)
        Backend::instance()->notifications()->refresh();
}

bool MainWindow::minimizeToTrayEnabled() const
{
    return m_tray != nullptr
        && QSettings().value(QStringLiteral("moodify/tray/minimize"), true).toBool();
}

void MainWindow::restoreFromTray()
{
    m_minimizedToTray = false;
    if (isMinimized())
        setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    activateWindow();
    raise();
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange && !isFullScreen())
        enableNativeSnap();



    if (event->type() == QEvent::WindowStateChange && isMinimized()
        && minimizeToTrayEnabled() && !m_minimizedToTray) {
        m_minimizedToTray = true;
        hide();
        if (!QSettings().value(QStringLiteral("moodify/tray/minimizeNotified"), false).toBool()) {
            QSettings().setValue(QStringLiteral("moodify/tray/minimizeNotified"), true);
            m_tray->showMessage(QStringLiteral("Moodify is in the tray"),
                                QStringLiteral("Playback continues in the background. "
                                               "Click the tray icon to open Moodify."),
                                QSystemTrayIcon::Information, 4000);
        }
    }
}

void MainWindow::setupTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;


    QIcon trayIcon(QStringLiteral(":/icons/m.ico"));
    if (trayIcon.isNull()) {
        QPixmap iconPixmap(64, 64);
        iconPixmap.fill(Qt::transparent);
        QPainter painter(&iconPixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Theme::green());
        painter.drawEllipse(QRectF(0, 0, 64, 64));
        const QPixmap note = Theme::iconPixmap(QStringLiteral("music"), Qt::white, 34);
        painter.drawPixmap((64 - note.width()) / 2, (64 - note.height()) / 2, note);
        trayIcon = QIcon(iconPixmap);
    }

    m_tray = new QSystemTrayIcon(trayIcon, this);
    m_tray->setToolTip(QStringLiteral("Moodify"));

    // The tray stays minimal: playback control lives in the Windows
    // media controls (MediaControls / SMTC), so the menu only offers
    // showing the main window and closing the app. Single- or
    // double-clicking the tray icon also shows the main window.
    auto *menu = new QMenu(this);
    QAction *show = menu->addAction(QStringLiteral("Show Moodify"));
    QAction *close = menu->addAction(QStringLiteral("Close"));
    m_tray->setContextMenu(menu);
    connect(show, &QAction::triggered, this, [this] { restoreFromTray(); });
    connect(close, &QAction::triggered, qApp, &QApplication::quit);

    connect(m_tray, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason) {
                if (reason == QSystemTrayIcon::Trigger
                    || reason == QSystemTrayIcon::DoubleClick) {
                    restoreFromTray();
                }
            });
    m_tray->show();
    qInfo() << "Tray notifications available:" << m_tray->isVisible()
            << m_tray->supportsMessages();
}

void MainWindow::restoreSpotifySession()
{
    SpotifyClient *spotify = Backend::instance()->spotify();
    qInfo() << "Spotify authenticated:" << spotify->isAuthenticated()
            << "client id:" << !spotify->clientId().isEmpty();
    if (spotify->isAuthenticated()) {
        m_sidebar->setSpotifyLikedAvailable(true);
        spotify->fetchProfile();
        spotify->fetchPlaylists();
        spotify->fetchRecentlyPlayed(20);
    }

    YouTubeClient *youtube = Backend::instance()->youtube();
    if (youtube->isAuthenticated())
        m_sidebar->setYouTubeLikedAvailable(true);
}

void MainWindow::refreshRecentlyPlayed()
{
    if (!m_homePage)
        return;



    QVector<Track> merged = PlayerController::instance()->playHistory();
    QSet<QString> seen;
    for (const Track &track : std::as_const(merged))
        seen.insert(trackKey(track).toLower());
    for (const Track &track : std::as_const(m_remoteRecentTracks)) {
        const QString key = trackKey(track).toLower();
        if (!seen.contains(key)) {
            merged.append(track);
            seen.insert(key);
        }
    }
    m_homePage->setRecentTracks(merged);
}

void MainWindow::openSpotifyPlaylist(const QString &playlistId)
{
    m_pendingSpotifyPlaylistId = playlistId;
    Backend::instance()->spotify()->fetchPlaylistTracks(playlistId);
}

void MainWindow::openYouTubeLiked()
{
    m_pendingYouTubeLikedOpen = true;
    Backend::instance()->youtube()->fetchLikedVideos(50);
}

void MainWindow::cancelPendingNavigation()
{
    m_pendingAlbumNavigate = false;
    m_pendingLikedSongsOpen = false;
    m_pendingYouTubeLikedOpen = false;
    m_pendingSpotifyPlaylistId.clear();
}

void MainWindow::navigateTo(QWidget *page)
{
    if (!page)
        return;
    if (m_compact)
        m_rightPanel->hide();
    cancelPendingNavigation();
    if (page == m_currentPage)
        return;

    while (m_history.size() > m_historyIndex + 1)
        m_history.removeLast();
    // Don't append consecutive duplicates (re-opening the current section),
    // and cap the history: permanent pages are never pruned from it, so
    // without a cap it grew by one entry per navigation forever.
    if (m_history.isEmpty() || m_history.last() != page)
        m_history.append(page);
    m_historyIndex = m_history.size() - 1;
    while (m_history.size() > 50) {
        m_history.removeFirst();
        --m_historyIndex;
    }

    if (m_stack->indexOf(page) < 0)
        m_stack->addWidget(page);
    m_stack->setCurrentWidget(page);
    m_currentPage = page;
    pruneDynamicPages();
    updateNavButtons();
}

void MainWindow::pruneDynamicPages()
{


    const QSet<QWidget *> permanent{m_homePage, m_searchPage, m_settingsPage,
                                    m_profilePage, m_lyricsPage, m_eqPage};
    while (m_stack->count() > 8) {
        QWidget *victim = nullptr;
        for (int i = 0; i < m_stack->count(); ++i) {
            QWidget *candidate = m_stack->widget(i);
            if (!permanent.contains(candidate) && candidate != m_currentPage) {
                victim = candidate;
                break;
            }
        }
        if (!victim)
            break;
        m_stack->removeWidget(victim);
        const int historyIndex = m_history.indexOf(victim);
        if (historyIndex >= 0) {
            m_history.removeAt(historyIndex);
            if (historyIndex < m_historyIndex)
                --m_historyIndex;
        }
        victim->deleteLater();
    }
}

void MainWindow::goBack()
{
    if (m_historyIndex <= 0)
        return;
    --m_historyIndex;
    m_currentPage = m_history.at(m_historyIndex);
    m_stack->setCurrentWidget(m_currentPage);
    updateNavButtons();
}

void MainWindow::goForward()
{
    if (m_historyIndex < 0 || m_historyIndex >= m_history.size() - 1)
        return;
    ++m_historyIndex;
    m_currentPage = m_history.at(m_historyIndex);
    m_stack->setCurrentWidget(m_currentPage);
    updateNavButtons();
}

void MainWindow::updateNavButtons()
{
    m_titleBar->setBackEnabled(m_historyIndex > 0);
    m_titleBar->setForwardEnabled(m_historyIndex >= 0 && m_historyIndex < m_history.size() - 1);
    if (m_playerBar)
        m_playerBar->setLyricsActive(m_currentPage == m_lyricsPage);

    if (m_pageFadeAnimation) {
        m_pageFadeAnimation->stop();
        m_pageFade->setEnabled(true);
        m_pageFade->setOpacity(0.2);
        m_pageFadeAnimation->setStartValue(0.2);
        m_pageFadeAnimation->setEndValue(1.0);
        m_pageFadeAnimation->start();
    }
}

void MainWindow::openHome()
{
    navigateTo(m_homePage);
}

void MainWindow::openPlaylist(int playlistId)
{
    const PlaylistInfo *playlist = SampleData::instance().playlistById(playlistId);
    if (!playlist)
        return;
    navigateTo(new PlaylistPage(*playlist, this));
}

void MainWindow::openAlbum(const QString &albumTitle)
{





    const QVector<Track> tracks = TrackRegistry::instance()->tracksByAlbum(albumTitle);
    m_pendingAlbumTitle = albumTitle;
    m_pendingAlbumArtist = tracks.isEmpty() ? QString() : tracks.first().artist;
    m_pendingAlbumNavigate = tracks.isEmpty();


    QString spotifyAlbumId;
    for (const Track &track : tracks) {
        const QString &candidate = track.albumId;
        bool usable = candidate.size() == 22 && !candidate.startsWith(QStringLiteral("MPREb"));
        if (usable) {
            for (const QChar ch : candidate) {
                if (!ch.isLetterOrNumber()) {
                    usable = false;
                    break;
                }
            }
        }
        if (usable) {
            spotifyAlbumId = candidate;
            break;
        }
    }
    m_pendingAlbumId = spotifyAlbumId;
    if (!tracks.isEmpty()) {
        AlbumInfo album;
        album.title = albumTitle;
        album.artist = tracks.first().artist;
        album.year = tracks.first().year > 0 ? tracks.first().year : 0;
        album.color1 = tracks.first().color1.isValid() ? tracks.first().color1 : QColor("#1DB954");
        album.color2 = tracks.first().color2.isValid() ? tracks.first().color2 : QColor("#14532D");
        album.tracks = tracks;
        auto *page = new PlaylistPage(album, this);
        m_pendingAlbumPage = page;
        navigateTo(page);
    }
    beginAlbumFetch();
}

void MainWindow::beginAlbumFetch()
{
    SpotifyClient *spotify = Backend::instance()->spotify();
    if (spotify && spotify->isAuthenticated() && !m_pendingAlbumId.isEmpty()) {
        m_pendingAlbumStage = 0;
        spotify->fetchAlbumTracks(m_pendingAlbumId);
    } else {


        m_pendingAlbumStage = 1;
        m_pendingAlbumId.clear();
        Backend::instance()->deezerAlbumClient()->fetchAlbumTracks(m_pendingAlbumTitle,
                                                                   m_pendingAlbumArtist);
    }
}

void MainWindow::applyFetchedAlbumTracks(const QString &title, const QString &artist,
                                         const QVector<Track> &tracks)
{
    if (tracks.isEmpty())
        return;
    TrackRegistry::instance()->remember(tracks);
    if (!m_pendingAlbumPage.isNull()) {


        if (tracks.size() > m_pendingAlbumPage->trackCount()
            || tracks.size() == m_pendingAlbumPage->trackCount())
            m_pendingAlbumPage->setTracks(tracks);
    } else if (m_pendingAlbumNavigate) {
        AlbumInfo album;
        album.title = title;
        album.artist = artist;
        album.year = tracks.first().year > 0 ? tracks.first().year : 0;
        album.color1 = tracks.first().color1.isValid() ? tracks.first().color1
                                                       : QColor("#1DB954");
        album.color2 = tracks.first().color2.isValid() ? tracks.first().color2
                                                       : QColor("#14532D");
        album.tracks = tracks;
        navigateTo(new PlaylistPage(album, this));
    }
    qInfo() << "Album fetch applied:" << tracks.size() << "tracks for" << title
            << "(stage" << m_pendingAlbumStage << ")";
    clearPendingAlbum();
}

void MainWindow::clearPendingAlbum()
{
    m_pendingAlbumTitle.clear();
    m_pendingAlbumArtist.clear();
    m_pendingAlbumId.clear();
    m_pendingAlbumPage = nullptr;
    m_pendingAlbumNavigate = false;
    m_pendingAlbumStage = 99;
}

void MainWindow::openArtist(const QString &artistName)
{
    if (const ArtistInfo *artist = SampleData::instance().artistByName(artistName)) {
        navigateTo(new ArtistPage(*artist, {}, this));
        return;
    }


    const QVector<Track> tracks = TrackRegistry::instance()->tracksByArtist(artistName);
    if (tracks.isEmpty())
        return;
    ArtistInfo info;
    info.name = artistName;
    info.bio = QStringLiteral("Artist found in your search results.");
    info.monthlyListeners = 0;
    info.verified = false;
    info.color1 = tracks.first().color1.isValid() ? tracks.first().color1 : QColor("#1DB954");
    info.color2 = tracks.first().color2.isValid() ? tracks.first().color2 : QColor("#14532D");
    navigateTo(new ArtistPage(info, tracks, this));
}

void MainWindow::openLocalPlaylist(int playlistId)
{
    const QVector<LocalPlaylist> playlists = LocalLibrary::instance()->playlists();
    const LocalPlaylist *found = nullptr;
    for (const LocalPlaylist &playlist : playlists) {
        if (playlist.id == playlistId) {
            found = &playlist;
            break;
        }
    }
    if (!found)
        return;

    PlaylistInfo info;
    info.id = playlistId;
    info.title = found->name;
    info.creator = QStringLiteral("You");
    const uint seed = uint(qHash(found->name));
    info.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
    info.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
    info.tracks = LocalLibrary::instance()->tracks(playlistId);
    if (!info.tracks.isEmpty() && info.tracks.first().color1.isValid()) {
        info.color1 = info.tracks.first().color1;
        info.color2 = info.tracks.first().color2;
    }

    auto *page = new PlaylistPage(info, this);
    page->setLocalPlaylistId(playlistId);
    connect(LocalLibrary::instance(), &LocalLibrary::libraryChanged, page,
            [page, playlistId] {
                page->setTracks(LocalLibrary::instance()->tracks(playlistId));
            });
    navigateTo(page);
}

void MainWindow::openLikedSongs()
{
    // Local likes only: the tracks persisted in LocalLibrary on this
    // device (heart button / "Save to Liked Songs"), as full Track
    // records so YouTube/local likes show too — not just catalog
    // matches. No demo/placeholder liked songs are substituted when the
    // list is empty. Spotify saved tracks live in their own playlist
    // (openSpotifyLikedSongs); routing this entry to Spotify whenever
    // authenticated is what made local likes appear to disappear.
    PlaylistInfo liked;
    liked.title = QStringLiteral("Liked Songs");
    liked.description = QStringLiteral("Songs you've liked on this device.");
    liked.creator = QStringLiteral("You");
    liked.isPublic = false;
    liked.tracks = LocalLibrary::instance()->likedTracks();
    liked.color1 = !liked.tracks.isEmpty() && liked.tracks.first().color1.isValid()
                       ? liked.tracks.first().color1
                       : Theme::accent();
    liked.color2 = !liked.tracks.isEmpty() && liked.tracks.first().color2.isValid()
                       ? liked.tracks.first().color2
                       : Theme::accent().darker(150);
    navigateTo(new PlaylistPage(liked, this));
}

void MainWindow::openSpotifyLikedSongs()
{
    // Spotify saved tracks, kept separate from the local Liked Songs
    // above. The sidebar entry only exists while connected; this guard
    // covers stale navigation/card opens after sign-out.
    SpotifyClient *spotify = Backend::instance()->spotify();
    if (!spotify->isAuthenticated()) {
        ModalDialog::inform(
            this, tr("Spotify Liked Songs"),
            tr("Connect your Spotify account in Settings to see your Spotify "
               "liked songs here.\n\nYour local Liked Songs are always "
               "available in the sidebar."));
        return;
    }
    m_pendingLikedSongsOpen = true;
    spotify->fetchSavedTracks();
}

void MainWindow::openLyrics()
{

    if (m_currentPage == m_lyricsPage) {
        closeLyrics();
        return;
    }
    LyricsPage *lyrics = ensureLyricsPage();
    if (PlayerController::instance()->hasTrack())
        lyrics->setTrack(PlayerController::instance()->currentTrack());
    navigateTo(lyrics);
    lyrics->setFocus();
}

void MainWindow::closeLyrics()
{
    if (m_currentPage != m_lyricsPage)
        return;
    if (m_historyIndex > 0)
        goBack();
    else
        openHome();
}

void MainWindow::openEqualizer()
{
    // The equalizer is a page in the main content stack (like Lyrics):
    // clicking its button while it's open navigates back.
    if (m_eqPage && m_currentPage == m_eqPage) {
        closeEqualizer();
        return;
    }
    EqualizerPage *page = ensureEqualizerPage();
    Player *player = Backend::instance()->player();
    page->setState(player->eqEnabled(), player->preampDb(), player->eqGains());
    navigateTo(page);
    // The button's checked state means "EQ on", and a click toggles it —
    // resync it with the player's actual EQ state.
    m_playerBar->setEqualizerActive(player->eqEnabled());
}

void MainWindow::closeEqualizer()
{
    if (m_currentPage != m_eqPage)
        return;
    if (m_historyIndex > 0)
        goBack();
    else
        openHome();
}

void MainWindow::openProfile()
{
    ProfilePage *page = ensureProfilePage();
    navigateTo(page);
    // Refresh the account name (the startup profileLoaded may have
    // fired before this page existed).
    SpotifyClient *spotify = Backend::instance()->spotify();
    if (spotify->isAuthenticated())
        spotify->fetchProfile();
}

void MainWindow::openSettings()
{
    navigateTo(ensureSettingsPage());
}

void MainWindow::setRightPanelVisible(bool visible)
{
    m_rightPanel->setVisible(visible);
}

void MainWindow::setCompactLayout(bool compact)
{
    if (m_compact == compact)
        return;
    m_compact = compact;

    m_titleBar->setCompact(compact);
    m_playerBar->setCompact(compact);
    if (compact) {
        m_sidebarFoldedForCompact = !m_sidebar->isCollapsed();
        m_sidebar->setCollapsed(true);
        m_rightPanelOpenBeforeCompact = !m_rightPanel->isHidden();
        m_rightPanel->hide();
    } else {
        if (m_sidebarFoldedForCompact)
            m_sidebar->setCollapsed(false);
        m_sidebarFoldedForCompact = false;
        m_rightPanel->setVisible(m_rightPanelOpenBeforeCompact);
    }
    syncCompactPanels();
}

void MainWindow::syncCompactPanels()
{
    if (!m_rightPanel || !m_centerCard)
        return;
    const bool panelOpen = !m_rightPanel->isHidden();
    m_centerCard->setVisible(!(m_compact && panelOpen));
    m_rightPanel->setMaximumWidth(m_compact ? QWIDGETSIZE_MAX : m_rightPanelWideMax);
}

void MainWindow::toggleFullscreen()
{
    clearResizeCursor();

    if (!m_fullscreenPlayer) {
        m_fullscreenPlayer = new FullscreenPlayer(this);
        connect(m_fullscreenPlayer, &FullscreenPlayer::closeRequested, this, [this] {
            m_fullscreenPlayer->hide();
            if (isFullScreen())
                showNormal();
        });
        connect(m_fullscreenPlayer, &FullscreenPlayer::minimizeRequested, this,
                [this] { showMinimized(); });
        connect(m_fullscreenPlayer, &FullscreenPlayer::expandRequested, this, [this] {
            if (isFullScreen())
                showMaximized();
            else
                showFullScreen();
        });
    }

    if (m_fullscreenPlayer->isVisible()) {
        m_fullscreenPlayer->hide();
        if (isFullScreen())
            showNormal();
        return;
    }

    m_fullscreenPlayer->setGeometry(rect());
    m_fullscreenPlayer->show();
    m_fullscreenPlayer->raise();
    m_fullscreenPlayer->setFocus();
    showFullScreen();
}

void MainWindow::toggleMiniPlayer()
{
    if (!m_miniPlayer) {
        // Deliberately parentless: a parented top-level is an *owned*
        // window, and Windows/Qt hide owned windows together with
        // their owner — minimizing Moodify to the tray (hide())
        // would take the mini-player down with it, defeating its
        // purpose. Lifetime is manual (see ~MainWindow).
        m_miniPlayer = new MiniPlayer();
        connect(m_miniPlayer, &MiniPlayer::restoreRequested, this, [this] {
            if (m_miniPlayer)
                m_miniPlayer->hide();
            m_playerBar->setMiniPlayerActive(false);
            showNormal();
            raise();
            activateWindow();
        });
        connect(m_miniPlayer, &MiniPlayer::miniClosed, this, [this] {
            m_playerBar->setMiniPlayerActive(false);
        });
    }

    if (m_miniPlayer->isVisible()) {
        m_miniPlayer->hide();
        m_playerBar->setMiniPlayerActive(false);
        return;
    }

    m_miniPlayer->showAnimated();
    m_playerBar->setMiniPlayerActive(true);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    setCompactLayout(width() < kWideLayoutWidth);

    // While a resize drag is in flight (this fires per drag tick), pause
    // the expensive per-frame work; m_resizeSettleTimer restores it once
    // the drag settles. Rebuilding the window mask, re-rendering the
    // player-bar shadow, and smooth-scaling the full-window backdrop on
    // every tick is what made dragging feel laggy/jumpy.
    m_resizing = true;
    if (m_playerBar && m_playerBar->graphicsEffect())
        m_playerBar->graphicsEffect()->setEnabled(false);
    if (m_resizeSettleTimer)
        m_resizeSettleTimer->start();

    // Rounded floating-window corners (cleared when maximized/fullscreen).
    // Prefer native DWM rounded corners (Windows 11): zero per-event cost.
    // The rasterized mask is only a fallback for older Windows, and is
    // skipped when the size hasn't actually changed.
    const bool wantRound = !isMaximized() && !isFullScreen();
    if (!m_nativeCornersTried) {
        m_nativeCornersTried = true;
        m_nativeCornersOk = applyNativeRoundedCorners(wantRound);
        if (m_nativeCornersOk) {
            m_nativeRounded = wantRound;
            clearMask();
        }
    }
    if (m_nativeCornersOk) {
        if (wantRound != m_nativeRounded) {
            applyNativeRoundedCorners(wantRound);
            m_nativeRounded = wantRound;
        }
    } else if (!wantRound) {
        clearMask();
        m_lastMaskSize = QSize();
    } else if (width() > 48 && height() > 48 && size() != m_lastMaskSize) {
        m_lastMaskSize = size();
        QPainterPath rounded;
        rounded.addRoundedRect(QRectF(rect()), 24, 24);
        setMask(QRegion(rounded.toFillPolygon().toPolygon()));
    }
    if (m_fullscreenPlayer && m_fullscreenPlayer->isVisible())
        m_fullscreenPlayer->setGeometry(rect());
    updateBackdrop();
}

void MainWindow::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    // Fast scaling while a resize drag is in flight; smooth again once settled.
    painter.setRenderHint(QPainter::SmoothPixmapTransform, !m_resizing);
    if (!m_backdrop.isNull() && !m_backdropOld.isNull() && m_backdropFadeProgress < 1.0) {


        painter.drawPixmap(rect(), m_backdropOld);
        painter.setOpacity(qBound<qreal>(0.0, m_backdropFadeProgress, 1.0));
        painter.drawPixmap(rect(), m_backdrop);
        painter.setOpacity(1.0);
    } else if (!m_backdrop.isNull()) {
        painter.drawPixmap(rect(), m_backdrop);
    } else {
        painter.fillRect(rect(), QColor("#12121A"));
    }
    QMainWindow::paintEvent(event);
}

void MainWindow::updateBackdrop()
{
    if (width() <= 0 || height() <= 0)
        return;
    if (m_backdropTimer)
        m_backdropTimer->start();
    else
        regenerateBackdrop();
}

void MainWindow::regenerateBackdrop()
{
    if (width() <= 0 || height() <= 0)
        return;

    PlayerController *player = PlayerController::instance();
    QString sourceKey;
    QImage source;
    if (player->hasTrack()) {
        const Track &track = player->currentTrack();
        const QString artworkKey = ArtworkCache::keyFor(track);
        source = ArtworkCache::instance()->artworkImageFor(artworkKey);
        sourceKey = artworkKey + (source.isNull() ? QStringLiteral("|placeholder")
                                                  : QStringLiteral("|artwork"));
        if (source.isNull())
            source = Theme::coverFor(track, 256).toImage();
    }

    QSize target = size();
    const int kMaxBackdropDim = 480;
    if (qMax(target.width(), target.height()) > kMaxBackdropDim)
        target.scale(kMaxBackdropDim, kMaxBackdropDim, Qt::KeepAspectRatio);
    const qreal dpr = devicePixelRatioF();
    const QSize paintSize = size() * dpr;
    if (sourceKey == m_backdropSourceKey && paintSize == m_backdropForSize
        && !m_backdrop.isNull())
        return;
    m_backdropSourceKey = sourceKey;
    m_backdropForSize = paintSize;
    const quint64 generation = ++m_backdropGeneration;

    if (source.isNull()) {
        // Idle backdrop: saturated accent-tinted mesh (crimson -> violet ->
        // teal) instead of near-black, so the frosted panels read as glass
        // over color even before anything plays. The 24x24 source is
        // upscaled smoothly below, which is what blurs it.
        source = QImage(24, 24, QImage::Format_RGB32);
        QPainter painter(&source);
        QLinearGradient gradient(0, 0, 24, 24);
        gradient.setColorAt(0.0, Theme::accent().darker(215));
        gradient.setColorAt(0.45, QColor("#2E1B40"));
        gradient.setColorAt(0.75, QColor("#16293A"));
        gradient.setColorAt(1.0, QColor("#10262B"));
        painter.fillRect(source.rect(), gradient);
        painter.end();
    }

    // Backdrop generation on the global thread pool (was QtConcurrent,
    // the only reason Qt6::Concurrent was linked).
    QThreadPool::globalInstance()->start([source, target, paintSize, dpr, generation, sourceKey,
                                          this]() {
        const QImage tiny = source.scaled(24, 24, Qt::KeepAspectRatioByExpanding,
                                          Qt::SmoothTransformation);
        const QImage full = tiny.scaled(target, Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation);
        QImage backdrop(target, QImage::Format_RGB32);
        QPainter painter(&backdrop);
        painter.drawImage(0, 0, full);
        // Pale artwork would otherwise turn the translucent panels light
        // under white text: darken until the brighter areas sit at a
        // readable luminance.
        QVector<double> luminances;
        luminances.reserve(tiny.width() * tiny.height());
        for (int y = 0; y < tiny.height(); ++y) {
            for (int x = 0; x < tiny.width(); ++x) {
                const QColor c = tiny.pixelColor(x, y);
                luminances.append(0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF());
            }
        }
        if (!luminances.isEmpty()) {
            std::sort(luminances.begin(), luminances.end());
            const double bright = luminances.at(luminances.size() * 8 / 10);
            constexpr double kTarget = 0.24;
            constexpr double kWash = 0.04;
            if (bright > kTarget) {
                const double alpha = qMin(0.85, (bright - kTarget) / (bright - kWash));
                painter.fillRect(backdrop.rect(), QColor(10, 10, 16, qRound(alpha * 255)));
            }
        }
        // Dark-mode wash: deepen the blurred artwork just enough for the
        // dark glass panels to stay readable while the artwork color
        // shows through (reference-style full-window backdrop). The
        // crossfade animation in paintEvent is unchanged.
        painter.fillRect(backdrop.rect(), QColor(10, 10, 16, 30));
        QLinearGradient wash(0, 0, 0, backdrop.height());
        wash.setColorAt(0.0, QColor(10, 10, 16, 24));
        wash.setColorAt(1.0, QColor(10, 10, 16, 8));
        painter.fillRect(backdrop.rect(), wash);
        painter.end();
        // Scale to the window here, off the UI thread, so each crossfade
        // frame is a 1:1 blit instead of two smooth full-window upscales.
        QImage scaled = backdrop.scaled(paintSize, Qt::IgnoreAspectRatio,
                                        Qt::SmoothTransformation);
        scaled.setDevicePixelRatio(dpr);

        QMetaObject::invokeMethod(
            this,
            [this, generation, sourceKey, scaled]() {
                if (generation != m_backdropGeneration)
                    return;
                const bool artworkChanged = sourceKey != m_backdropAppliedKey;
                if (artworkChanged && !m_backdrop.isNull() && m_backdropFade) {
                    // A new cover mid-fade blends the half-faded frame in as
                    // the outgoing layer instead of snapping.
                    if (m_backdropFade->state() == QAbstractAnimation::Running
                        && !m_backdropOld.isNull()) {
                        QPixmap blended = m_backdropOld;
                        {
                            QPainter blend(&blended);
                            blend.setOpacity(qBound<qreal>(0.0, m_backdropFadeProgress, 1.0));
                            blend.drawPixmap(0, 0, m_backdrop);
                        }
                        m_backdropOld = blended;
                    } else {
                        m_backdropOld = m_backdrop;
                    }
                    m_backdrop = QPixmap::fromImage(scaled);
                    m_backdropAppliedKey = sourceKey;
                    m_backdropFade->stop();
                    m_backdropFade->setStartValue(0.0);
                    m_backdropFade->setEndValue(1.0);
                    m_backdropFadeProgress = 0.0;
                    m_backdropFade->start();
                } else {
                    m_backdrop = QPixmap::fromImage(scaled);
                    m_backdropAppliedKey = sourceKey;
                    m_backdropFadeProgress = 1.0;
                    m_backdropOld = QPixmap();
                }
                update();
            },
            Qt::QueuedConnection);
    });
}

void MainWindow::applyTrackTheme()
{
    PlayerController *player = PlayerController::instance();
    if (!player->hasTrack())
        return;
    const Track &track = player->currentTrack();
    const QString key = ArtworkCache::keyFor(track);
    // Apply the placeholder theme now and let artworkReady upgrade it: a
    // cover that never arrives (offline, 404) must not leave the previous
    // track's theme in place.
    const bool artworkLoaded = !ArtworkCache::instance()->artworkFor(key, 64).isNull();
    const QString applied = key + (artworkLoaded ? QStringLiteral("|artwork")
                                                 : QStringLiteral("|placeholder"));
    if (applied == m_themeAppliedKey)
        return;
    m_themeAppliedKey = applied;
    Theme::applyTrackTheme(track);
}

namespace {



Qt::Edges resizeEdgesFromPhysicalPoint(const RECT &windowRect, int x, int y, int scale)
{
    const int edge = 8 * scale;
    const int corner = 16 * scale;
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;
    const int relX = x - windowRect.left;
    const int relY = y - windowRect.top;
    const bool nearLeft = relX >= 0 && relX < corner;
    const bool nearRight = relX < width && relX >= width - corner;
    const bool nearTop = relY >= 0 && relY < corner;
    const bool nearBottom = relY < height && relY >= height - corner;

    Qt::Edges edges;
    if (nearLeft && nearTop)
        edges |= Qt::LeftEdge | Qt::TopEdge;
    else if (nearRight && nearTop)
        edges |= Qt::RightEdge | Qt::TopEdge;
    else if (nearLeft && nearBottom)
        edges |= Qt::LeftEdge | Qt::BottomEdge;
    else if (nearRight && nearBottom)
        edges |= Qt::RightEdge | Qt::BottomEdge;
    else {
        if (relX >= 0 && relX < edge)
            edges |= Qt::LeftEdge;
        if (relX < width && relX >= width - edge)
            edges |= Qt::RightEdge;
        if (relY >= 0 && relY < edge)
            edges |= Qt::TopEdge;
        if (relY < height && relY >= height - edge)
            edges |= Qt::BottomEdge;
    }
    return edges;
}


Qt::CursorShape cursorShapeForEdges(Qt::Edges edges)
{
    const bool left = edges.testFlag(Qt::LeftEdge);
    const bool right = edges.testFlag(Qt::RightEdge);
    const bool top = edges.testFlag(Qt::TopEdge);
    const bool bottom = edges.testFlag(Qt::BottomEdge);
    if ((left && top) || (right && bottom))
        return Qt::SizeFDiagCursor;
    if ((right && top) || (left && bottom))
        return Qt::SizeBDiagCursor;
    if (left || right)
        return Qt::SizeHorCursor;
    if (top || bottom)
        return Qt::SizeVerCursor;
    return Qt::ArrowCursor;
}

}

// Native Windows 11 rounded corners via DWMWA_WINDOW_CORNER_PREFERENCE.
// Loaded dynamically so older Windows builds simply fall back to the
// rasterized window mask in resizeEvent(). Returns false when unavailable.
bool MainWindow::applyNativeRoundedCorners(bool round)
{
#ifdef Q_OS_WIN
    using DwmSetWindowAttributeFn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    static const DwmSetWindowAttributeFn dwmSetWindowAttribute = [] {
        HMODULE lib = LoadLibraryW(L"dwmapi.dll");
        return lib ? reinterpret_cast<DwmSetWindowAttributeFn>(
                         GetProcAddress(lib, "DwmSetWindowAttribute"))
                   : nullptr;
    }();
    if (!dwmSetWindowAttribute)
        return false;
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd)
        return false;
    constexpr DWORD DWMWA_WINDOW_CORNER_PREFERENCE = 33;
    constexpr int DWMWCP_DONOTROUND = 1;
    constexpr int DWMWCP_ROUND = 2;
    const int preference = round ? DWMWCP_ROUND : DWMWCP_DONOTROUND;
    return SUCCEEDED(dwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE,
                                           &preference, sizeof(preference)));
#else
    Q_UNUSED(round);
    return false;
#endif
}

void MainWindow::enableNativeSnap()
{
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    const LONG_PTR snapStyle =
        style | WS_THICKFRAME | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    if (snapStyle == style)
        return;
    SetWindowLongPtrW(hwnd, GWL_STYLE, snapStyle);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
                     | SWP_NOOWNERZORDER);
#endif
}

Qt::Edges MainWindow::resizeEdgesAt(const QPoint &globalPos) const
{
    if (!isVisible() || isMaximized() || isFullScreen())
        return Qt::Edges();

    const QRect windowRect = frameGeometry();
    if (!windowRect.contains(globalPos))
        return Qt::Edges();



    const int edge = 8;
    const int corner = 16;
    const int x = globalPos.x() - windowRect.left();
    const int y = globalPos.y() - windowRect.top();
    const int width = windowRect.width();
    const int height = windowRect.height();

    const bool nearLeft = x < corner;
    const bool nearRight = x >= width - corner;
    const bool nearTop = y < corner;
    const bool nearBottom = y >= height - corner;

    Qt::Edges edges;
    if (nearLeft && nearTop)
        edges |= Qt::LeftEdge | Qt::TopEdge;
    else if (nearRight && nearTop)
        edges |= Qt::RightEdge | Qt::TopEdge;
    else if (nearLeft && nearBottom)
        edges |= Qt::LeftEdge | Qt::BottomEdge;
    else if (nearRight && nearBottom)
        edges |= Qt::RightEdge | Qt::BottomEdge;
    else {
        if (x < edge)
            edges |= Qt::LeftEdge;
        if (x >= width - edge)
            edges |= Qt::RightEdge;
        if (y < edge)
            edges |= Qt::TopEdge;
        if (y >= height - edge)
            edges |= Qt::BottomEdge;
    }
    return edges;
}

void MainWindow::clearResizeCursor()
{
    if (m_resizeCursorActive) {
        QApplication::restoreOverrideCursor();
        m_resizeCursorActive = false;
        m_resizeCursorShape = Qt::ArrowCursor;
    }
}

void MainWindow::updateResizeCursor(Qt::Edges edges)
{
    if (edges == Qt::Edges()) {
        clearResizeCursor();
        return;
    }

    const Qt::CursorShape shape = cursorShapeForEdges(edges);
    if (!m_resizeCursorActive) {
        QApplication::setOverrideCursor(shape);
        m_resizeCursorActive = true;
        m_resizeCursorShape = shape;
    } else if (shape != m_resizeCursorShape) {
        QApplication::changeOverrideCursor(shape);
        m_resizeCursorShape = shape;
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_rightPanel
        && (event->type() == QEvent::ShowToParent || event->type() == QEvent::HideToParent))
        syncCompactPanels();
    if (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress) {
        if (auto *widget = qobject_cast<QWidget *>(watched);
            widget && widget->window() == this) {
            const auto *mouse = static_cast<const QMouseEvent *>(event);
            const Qt::Edges edges = resizeEdgesAt(mouse->globalPosition().toPoint());

            if (event->type() == QEvent::MouseButtonPress
                && mouse->button() == Qt::LeftButton && edges != Qt::Edges()) {
                clearResizeCursor();
                if (QWindow *handle = windowHandle()) {
                    handle->startSystemResize(edges);
                    return true;
                }
            } else if (event->type() == QEvent::MouseMove && mouse->buttons() == Qt::NoButton) {
                updateResizeCursor(edges);
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

bool MainWindow::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN




    if (eventType == QByteArrayLiteral("windows_generic_MSG") && isVisible()
        && !isMaximized() && !isFullScreen()) {
        const MSG *msg = static_cast<const MSG *>(message);
        const bool resizeMessage = msg->hwnd && (msg->message == WM_NCHITTEST
                                                  || msg->message == WM_NCLBUTTONDOWN
                                                  || msg->message == WM_LBUTTONDOWN
                                                  || msg->message == WM_MOUSEMOVE
                                                  || msg->message == WM_SETCURSOR);



        const HWND top = resizeMessage ? reinterpret_cast<HWND>(winId()) : nullptr;
        const bool ours = resizeMessage
                          && (msg->hwnd == top || GetAncestor(msg->hwnd, GA_ROOT) == top);
        if (resizeMessage && !ours && msg->message == WM_MOUSEMOVE) {


            clearResizeCursor();
        }
        if (ours) {
            RECT windowRect;
            if (GetWindowRect(top, &windowRect)) {
                const int scale = qMax(1, qRound(devicePixelRatioF()));

                if (msg->message == WM_NCHITTEST) {
                    const int x = GET_X_LPARAM(msg->lParam);
                    const int y = GET_Y_LPARAM(msg->lParam);
                    const POINT point{x, y};
                    if (PtInRect(&windowRect, point)) {
                        const Qt::Edges edges =
                            resizeEdgesFromPhysicalPoint(windowRect, x, y, scale);
                        qintptr hit = HTCLIENT;
                        if (edges.testFlag(Qt::LeftEdge) && edges.testFlag(Qt::TopEdge))
                            hit = HTTOPLEFT;
                        else if (edges.testFlag(Qt::RightEdge) && edges.testFlag(Qt::TopEdge))
                            hit = HTTOPRIGHT;
                        else if (edges.testFlag(Qt::LeftEdge) && edges.testFlag(Qt::BottomEdge))
                            hit = HTBOTTOMLEFT;
                        else if (edges.testFlag(Qt::RightEdge) && edges.testFlag(Qt::BottomEdge))
                            hit = HTBOTTOMRIGHT;
                        else if (edges.testFlag(Qt::LeftEdge))
                            hit = HTLEFT;
                        else if (edges.testFlag(Qt::RightEdge))
                            hit = HTRIGHT;
                        else if (edges.testFlag(Qt::TopEdge))
                            hit = HTTOP;
                        else if (edges.testFlag(Qt::BottomEdge))
                            hit = HTBOTTOM;

                        if (hit != HTCLIENT) {
                            *result = hit;
                            return true;
                        }
                    }
                } else if (msg->message == WM_NCLBUTTONDOWN
                           || msg->message == WM_LBUTTONDOWN) {




                    POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
                    if (msg->message == WM_LBUTTONDOWN) {

                        if (!ClientToScreen(msg->hwnd, &point))
                            return false;
                    }
                    if (PtInRect(&windowRect, point)) {
                        const Qt::Edges edges = resizeEdgesFromPhysicalPoint(
                            windowRect, point.x, point.y, scale);
                        if (edges != Qt::Edges()) {
                            clearResizeCursor();
                            if (QWindow *handle = windowHandle())
                                handle->startSystemResize(edges);
                            return true;
                        }
                    }
                } else if (msg->message == WM_MOUSEMOVE) {





                    if (!(msg->wParam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1
                                         | MK_XBUTTON2))) {
                        POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
                        if (ClientToScreen(msg->hwnd, &point)) {
                            if (PtInRect(&windowRect, point)) {
                                updateResizeCursor(resizeEdgesFromPhysicalPoint(
                                    windowRect, point.x, point.y, scale));
                            } else {
                                clearResizeCursor();
                            }
                        }
                    }
                } else if (msg->message == WM_SETCURSOR) {




                    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
                        POINT point;
                        if (GetCursorPos(&point) && PtInRect(&windowRect, point)) {
                            const Qt::Edges edges = resizeEdgesFromPhysicalPoint(
                                windowRect, point.x, point.y, scale);
                            if (edges != Qt::Edges()) {
                                const Qt::CursorShape shape = cursorShapeForEdges(edges);
                                const LPCTSTR cursorName =
                                    shape == Qt::SizeHorCursor ? IDC_SIZEWE
                                    : shape == Qt::SizeVerCursor ? IDC_SIZENS
                                    : shape == Qt::SizeFDiagCursor ? IDC_SIZENWSE
                                                                 : IDC_SIZENESW;
                                if (HCURSOR cursor = LoadCursor(nullptr, cursorName))
                                    SetCursor(cursor);
                                return true;
                            }
                        }
                    }
                }
            }
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
#endif
    return false;
}

bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN
    if (eventType == QByteArrayLiteral("windows_generic_MSG")) {
        MSG *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCCALCSIZE) {
            // The whole window is client area: the sizing frame added by
            // enableNativeSnap() stays invisible. Maximized, Windows hangs
            // that frame off the monitor, so the client is the work area.
            if (msg->wParam == TRUE && IsZoomed(msg->hwnd)) {
                auto *params = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg->lParam);
                MONITORINFO monitor{};
                monitor.cbSize = sizeof(monitor);
                if (GetMonitorInfoW(MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST),
                                    &monitor))
                    params->rgrc[0] = monitor.rcWork;
            }
            *result = 0;
            return true;
        }
        if (msg->message == WM_NCHITTEST && !isMaximized() && !isFullScreen()) {
            RECT windowRect;
            GetWindowRect(reinterpret_cast<HWND>(winId()), &windowRect);
            const int x = GET_X_LPARAM(msg->lParam);
            const int y = GET_Y_LPARAM(msg->lParam);
            const int scale = qMax(1, qRound(devicePixelRatioF()));
            const int border = 8 * scale;
            const int corner = 16 * scale;
            const int width = windowRect.right - windowRect.left;
            const int height = windowRect.bottom - windowRect.top;
            const int relX = x - windowRect.left;
            const int relY = y - windowRect.top;
            const bool nearLeft = relX >= 0 && relX < corner;
            const bool nearRight = relX < width && relX >= width - corner;
            const bool nearTop = relY >= 0 && relY < corner;
            const bool nearBottom = relY < height && relY >= height - corner;
            if (nearLeft && nearTop)
                *result = HTTOPLEFT;
            else if (nearRight && nearTop)
                *result = HTTOPRIGHT;
            else if (nearLeft && nearBottom)
                *result = HTBOTTOMLEFT;
            else if (nearRight && nearBottom)
                *result = HTBOTTOMRIGHT;
            else if (relX >= 0 && relX < border)
                *result = HTLEFT;
            else if (relX < width && relX >= width - border)
                *result = HTRIGHT;
            else if (relY >= 0 && relY < border)
                *result = HTTOP;
            else if (relY < height && relY >= height - border)
                *result = HTBOTTOM;
            else
                return QMainWindow::nativeEvent(eventType, message, result);
            return true;
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}
