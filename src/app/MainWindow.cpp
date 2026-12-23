#include "MainWindow.h"

#include "AiClient.h"
#include "RecommendationClient.h"
#include "AlbumClient.h"
#include "AppContext.h"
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
#include "DjNarration.h"
#include "ListeningStats.h"
#include "DiscordBotClient.h"
#include "DiscordRemote.h"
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
#include "PodcastClient.h"
#include "PodcastsPage.h"
#include "WrappedPage.h"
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
#include <QJsonArray>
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
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThreadPool>
#include <algorithm>
#include <QElapsedTimer>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#include <windowsx.h>
#endif


using namespace moodify;

namespace {
constexpr int kCompactMinWidth = 640;
constexpr int kMinHeight = 680;
constexpr int kRootMargin = 8;
constexpr int kSplitterHandle = 8;
// What the narrowest window leaves for the page beside an open library. Set
// explicitly: the pages' own minimum is wider, and QSplitter pushes panels
// out of the window when their minimums do not fit.
constexpr int kCenterMinWidth =
    kCompactMinWidth - 2 * kRootMargin - LibrarySidebar::kMinWidth - kSplitterHandle;

QPointer<MainWindow> &currentWindow()
{
    static QPointer<MainWindow> window;
    return window;
}
} // namespace

MainWindow *MainWindow::current()
{
    return currentWindow().data();
}

MainWindow::~MainWindow()
{
    // Parentless top-level (see toggleMiniPlayer): not a QObject
    // child, so it is not auto-deleted with this window.
    delete m_miniPlayer;
}

MainWindow::MainWindow(moodify::AppContext &context, QWidget *parent)
    : QMainWindow(parent)
    , m_context(context)
{
    currentWindow() = this;
    QElapsedTimer startupTimer;
    startupTimer.start();
    const bool startupTiming = qEnvironmentVariableIsSet("MOODIFY_PROFILE_TIMING");
    const auto markPhase = [&startupTimer, startupTiming](const char *phase) {
        if (startupTiming)
            qInfo() << "[startup][MainWindow]" << phase << startupTimer.elapsed() << "ms";
    };
    markPhase("ctor entry");
    // Liked Songs starts empty (no demo/placeholder liked tracks); real
    // liked songs arrive via Spotify sync or in-session likes.

    // Before any track exists the window paints the dark idle backdrop:
    // pick the dark panels first so nothing builds against the light ones.
    if (!m_context.playerController.hasTrack())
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
    // Android PlayerBackground crossfades artwork over 1000 ms.
    m_backdropFade->setDuration(1000);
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
    markPhase("setupUi");
    setupPages();
    markPhase("setupPages");
    setupTray();
    markPhase("setupTray");
    // Windows 11 media controls (SMTC flyout / lock screen / media
    // keys) publish transport for the current track; the tray icon
    // itself only keeps the simple Show/Close menu (see setupTray()).
    m_mediaControls = new moodify::MediaControls(this);
    // Windows toast pop-ups for new bell notifications (cover art +
    // song name; silent per Settings). Gated in connectSignals().
    m_toastNotifier = new moodify::WindowsToastNotifier(this);
    markPhase("media controls + toast notifier");
    connectSignals();
    markPhase("connectSignals");

    // Country Top 50 (free iTunes chart feed, no API key) on the home
    // page; the global search bar dropdown shows the persistent search
    // history plus, while typing, remote suggestions and recommended
    // songs (Android OnlineSearchSuggestionViewModel parity).
    // SearchPage owns/persists the history; keep the dropdown in sync.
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
    // Recommended song picked from the search-bar suggestions dropdown:
    // play it like a search-result row, with the other recommended
    // songs for the query as its queue context.
    connect(m_countryCharts, &moodify::CountryChartsManager::suggestionTrackSelected, this,
            [this](const Track &track, const QVector<Track> &queue) {
                Track selected = track;
                ensureDisplayData(selected);
                QVector<Track> context = queue;
                for (Track &queued : context)
                    ensureDisplayData(queued);
                if (context.isEmpty())
                    context.append(selected);
                m_context.playerController.playTrack(selected, context);
            });
    connect(m_countryCharts, &moodify::CountryChartsManager::chartsUpdated, this,
            [this](const QList<moodify::ChartTrack> &tracks) {
                m_homePage->setChartTracks(tracks, m_countryCharts->country());
                m_sidebar->setChartTracks(tracks);
            });
    connect(m_homePage, &HomePage::djButtonClicked, this, [this] { toggleDjSession(); });
    markPhase("country charts attach");
    m_sidebar->setSavedAlbums(m_context.savedLibrary.albums());
    m_sidebar->setSavedArtists(m_context.savedLibrary.artists());
    m_sidebar->setSavedPlaylists(m_context.savedLibrary.playlists());
    refreshRecentlyPlayed();
    markPhase("sidebar saved + recently played");
    navigateTo(m_homePage);
    restoreSpotifySession();
    restoreUiState();
    restoreDjSession();
    updateBackdrop();
    markPhase("navigate + restore + backdrop");

    // Podcast feeds refresh after startup (no-op without subscriptions).
    QTimer::singleShot(1500, this, [this] { m_context.backend.podcasts()->refreshAll(); });

    // Always-on anonymous diagnostics (see DiagnosticsReporter): created
    // after startup so its crash-flag bookkeeping never delays first paint.
    QTimer::singleShot(2000, this, [this] { m_context.backend.diagnostics(); });

    // First-launch intro splash (candle loader), shown once.
    if (IntroSplash::shouldShow()) {
        QTimer::singleShot(250, this, [this] { IntroSplash::showIfFirst(this); });
    }
}

void MainWindow::setupUi()
{
    QElapsedTimer uiTimer;
    uiTimer.start();
    const bool uiTiming = qEnvironmentVariableIsSet("MOODIFY_PROFILE_TIMING");
    const auto markUi = [&uiTimer, uiTiming](const char *phase) {
        if (uiTiming)
            qInfo() << "[startup][setupUi]" << phase << uiTimer.elapsed() << "ms";
    };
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
    root->setContentsMargins(kRootMargin, kRootMargin, kRootMargin, kRootMargin);
    root->setSpacing(8);

    m_titleBar = new TitleBar(central);
    root->addWidget(m_titleBar);
    markUi("TitleBar");

    m_splitter = new QSplitter(Qt::Horizontal, central);
    m_splitter->setHandleWidth(kSplitterHandle);
    m_splitter->setChildrenCollapsible(false);

    m_sidebar = new LibrarySidebar(m_context, m_splitter);
    markUi("LibrarySidebar");

    auto *centerCard = new QFrame(m_splitter);
    m_centerCard = centerCard;
    centerCard->setObjectName(QStringLiteral("ContentCard"));
    centerCard->setMinimumWidth(kCenterMinWidth);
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
    // Android top-level transitions: fadeIn 250 ms (fadeOut 200 ms there;
    // this single effect fades the incoming page in over the old one).
    m_pageFadeAnimation->setDuration(250);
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

    m_rightPanel = new NowPlayingPanel(m_context, m_splitter);
    m_rightPanelWideMax = m_rightPanel->maximumWidth();
    markUi("NowPlayingPanel");

    m_splitter->addWidget(m_sidebar);
    m_splitter->addWidget(centerCard);
    m_splitter->addWidget(m_rightPanel);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setStretchFactor(2, 0);
    m_splitter->setSizes({280, 900, 340});
    root->addWidget(m_splitter, 1);

    m_playerBar = new PlayerBar(m_context, central);
    markUi("PlayerBar");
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
    m_homePage = new HomePage(m_context, this);
    m_searchPage = new SearchPage(m_context, this);
    // Settings/Profile/Lyrics are created lazily by ensure*Page() on
    // first visit (navigateTo adds them to the stack then).

    for (QWidget *page : {static_cast<QWidget *>(m_homePage), static_cast<QWidget *>(m_searchPage)})
        m_stack->addWidget(page);
}

LyricsPage *MainWindow::ensureLyricsPage()
{
    if (!m_lyricsPage) {
        m_lyricsPage = new LyricsPage(m_context, this);
        connect(m_lyricsPage, &LyricsPage::closeRequested, this, &MainWindow::closeLyrics);
    }
    return m_lyricsPage;
}

WrappedPage *MainWindow::ensureWrappedPage()
{
    if (!m_wrappedPage)
        m_wrappedPage = new WrappedPage(m_context, this);
    return m_wrappedPage;
}


namespace {

// Chart rows as playable tracks (resolved by search at playback time,
// like every other non-local track). Rank order preserved.
QVector<Track> chartTracksAsTracks(const QList<moodify::ChartTrack> &charts)
{
    QVector<Track> tracks;
    tracks.reserve(charts.size());
    for (const moodify::ChartTrack &chart : charts) {
        Track track;
        track.title = chart.title;
        track.artist = chart.artist;
        track.artworkUrl = chart.artworkUrl;
        ensureDisplayData(track);
        tracks.append(track);
    }
    return tracks;
}

QHash<QString, int> loadDjThemeSkips()
{
    QHash<QString, int> skips;
    const QJsonObject object =
        QJsonDocument::fromJson(QSettings().value(QStringLiteral("moodify/djThemeSkips")).toString().toUtf8()).object();
    for (auto it = object.constBegin(); it != object.constEnd(); ++it)
        skips.insert(it.key(), it.value().toInt());
    return skips;
}

void saveDjThemeSkips(const QHash<QString, int> &skips)
{
    QJsonObject object;
    for (auto it = skips.constBegin(); it != skips.constEnd(); ++it)
        object.insert(it.key(), it.value());
    QSettings().setValue(QStringLiteral("moodify/djThemeSkips"),
                         QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)));
    QSettings().sync();
}

QJsonObject djTrackToJson(const Track &track)
{
    QJsonObject object;
    object.insert(QStringLiteral("id"), track.id);
    object.insert(QStringLiteral("title"), track.title);
    object.insert(QStringLiteral("artist"), track.artist);
    object.insert(QStringLiteral("album"), track.album);
    object.insert(QStringLiteral("albumId"), track.albumId);
    object.insert(QStringLiteral("genre"), track.genre);
    object.insert(QStringLiteral("durationSec"), track.durationSec);
    object.insert(QStringLiteral("artworkUrl"), track.artworkUrl);
    object.insert(QStringLiteral("localFile"), track.localFile);
    object.insert(QStringLiteral("year"), track.year);
    object.insert(QStringLiteral("source"), static_cast<int>(track.source));
    return object;
}

Track djTrackFromJson(const QJsonObject &object)
{
    Track track;
    track.id = object.value(QStringLiteral("id")).toString();
    track.title = object.value(QStringLiteral("title")).toString();
    track.artist = object.value(QStringLiteral("artist")).toString();
    track.album = object.value(QStringLiteral("album")).toString();
    track.albumId = object.value(QStringLiteral("albumId")).toString();
    track.genre = object.value(QStringLiteral("genre")).toString();
    track.durationSec = object.value(QStringLiteral("durationSec")).toInt();
    track.artworkUrl = object.value(QStringLiteral("artworkUrl")).toString();
    track.localFile = object.value(QStringLiteral("localFile")).toString();
    track.year = object.value(QStringLiteral("year")).toInt();
    track.source = static_cast<TrackSource>(object.value(QStringLiteral("source")).toInt());
    ensureDisplayData(track);
    return track;
}

} // namespace

void MainWindow::toggleDjSession()
{
    if (m_djSessionActive)
        advanceDjSet();
    else
        startDjSession();
}

void MainWindow::startDjSession()
{
    // Starting a session is the opt-in; per-track lines stay gated by
    // the same setting for when the session ends.
    QSettings().setValue(QStringLiteral("moodify/settings/djAnnouncements"), true);
    QSettings().sync();

    m_djInputs = moodify::gatherPersonalizationInputs(m_context);
    m_djThemeSkips = loadDjThemeSkips();
    m_djSets = moodify::buildDjSets(djSessionInputs());
    if (m_djSets.isEmpty()) {
        emit m_context.playerController.noticeShown(
            tr("DJ: play some songs first so I can learn your taste"));
        if (m_homePage)
            m_homePage->setDjActive(false); // the checkable button toggled itself on click
        return;
    }

    m_djSessionActive = true;
    m_djSetIndex = 0;
    m_djUsedKeys.clear();
    // Sets play in order; shuffle would land on random set positions and
    // defeat boundary intros. Pause it for the session, restore on stop.
    m_djShuffleWasOn = m_context.playerController.shuffleEnabled();
    if (m_djShuffleWasOn)
        m_context.playerController.toggleShuffle();
    QVector<Track> allTracks;
    for (const moodify::DjSet &set : m_djSets) {
        for (const Track &track : set.tracks) {
            m_djUsedKeys.insert(trackKey(track));
            allTracks.append(track);
        }
    }
    if (m_homePage)
        m_homePage->setDjActive(true);
    m_context.playerController.playTrack(allTracks.first(), allTracks);
    persistDjSession();
    speakDjIntro(m_djSets.first());
    // API sets (Deezer/iTunes related radio + AI-curated picks) arrive
    // async and extend the session queue behind the local sets.
    requestDjApiSets();
    requestDjAiDataset();
}

moodify::DjSessionInputs MainWindow::djSessionInputs() const
{
    moodify::DjSessionInputs inputs;
    inputs.personal = m_djInputs;
    inputs.themeSkips = m_djThemeSkips;
    if (m_countryCharts) {
        inputs.chartTracks = chartTracksAsTracks(m_countryCharts->tracks());
        inputs.chartCountry = m_countryCharts->country();
    }
    return inputs;
}

void MainWindow::playDjMix()
{
    stopDjSession();
    m_djInputs = moodify::gatherPersonalizationInputs(m_context);
    m_djThemeSkips = loadDjThemeSkips();
    moodify::DjSessionInputs inputs = djSessionInputs();
    // The built-in demo catalog is not a suggestion; the stored mixes fall
    // back to it while there is little listening to go by.
    inputs.personal.catalogTracks.clear();
    const QVector<Track> demo = m_context.sampleData.tracks();
    QVector<Track> suggested;
    for (const moodify::SmartPlaylist &playlist : m_context.localLibrary.smartPlaylists()) {
        if (playlist.kind == QLatin1String("discover-weekly") || playlist.kind == QLatin1String("daily-mix"))
            suggested += playlist.tracks;
    }
    suggested.removeIf([&demo](const Track &track) { return demo.contains(track); });
    const QVector<Track> mix =
        moodify::buildDjMix(inputs, suggested, *QRandomGenerator::global());
    if (mix.isEmpty()) {
        emit m_context.playerController.noticeShown(
            tr("DJ: play some songs first so I can learn your taste"));
        return;
    }
    emit m_context.navigation.openTracksRequested(tr("DJ Mix"), mix);
    m_context.playerController.playTrack(mix.first(), mix, 0);
}

void MainWindow::stopDjSession()
{
    if (!m_djSessionActive)
        return;
    m_djSessionActive = false;
    m_djSets.clear();
    m_djUsedKeys.clear();
    m_djSetIndex = -1;
    // Invalidate any in-flight API/AI set requests and resolutions.
    ++m_djApiGeneration;
    ++m_djAiGeneration;
    m_djApiInFlight = false;
    m_djAiRequestInFlight = false;
    m_djAiPending = 0;
    m_djAiResolved.clear();
    if (m_djShuffleWasOn) {
        m_djShuffleWasOn = false;
        if (!m_context.playerController.shuffleEnabled())
            m_context.playerController.toggleShuffle();
    }
    if (m_homePage)
        m_homePage->setDjActive(false);
    persistDjSession();
}

void MainWindow::buildMoreDjSets()
{
    m_djInputs = moodify::gatherPersonalizationInputs(m_context);
    moodify::DjSessionInputs sessionInputs = djSessionInputs();
    sessionInputs.excludeKeys = m_djUsedKeys;
    for (const moodify::DjSet &set : moodify::buildDjSets(sessionInputs)) {
        for (const Track &track : set.tracks)
            m_djUsedKeys.insert(trackKey(track));
        m_djSets.append(set);
    }
    requestDjApiSets();
    requestDjAiDataset();
}

void MainWindow::advanceDjSet()
{
    if (!m_djSessionActive || m_djSetIndex < 0 || m_djSetIndex >= m_djSets.size())
        return;

    // Hard reset: log a skip against the current theme, cut the rest of
    // the set, and drop straight into the next set's intro.
    const QString skippedTag = m_djSets.at(m_djSetIndex).reasonTag;
    m_djThemeSkips[skippedTag] += 1;
    saveDjThemeSkips(m_djThemeSkips);

    int nextIndex = m_djSetIndex + 1;
    if (nextIndex >= m_djSets.size()) {
        buildMoreDjSets();
        if (nextIndex >= m_djSets.size()) {
            stopDjSession();
            emit m_context.playerController.noticeShown(tr("DJ: that's the last set for now"));
            return;
        }
    }

    PlayerController *controller = &m_context.playerController;
    const QVector<Track> queue = controller->queue();
    const int current = controller->currentIndex();
    QVector<Track> newQueue = queue.mid(0, qMax(0, current + 1));
    QSet<QString> seen;
    for (const Track &track : newQueue)
        seen.insert(trackKey(track));
    for (int i = nextIndex; i < m_djSets.size(); ++i) {
        for (const Track &track : m_djSets.at(i).tracks) {
            if (!seen.contains(trackKey(track))) {
                seen.insert(trackKey(track));
                newQueue.append(track);
            }
        }
    }
    controller->setQueue(newQueue);
    m_djSetIndex = nextIndex;
    if (m_homePage)
        m_homePage->setDjActive(true); // the click unchecked the button; session continues
    controller->playTrack(m_djSets.at(nextIndex).tracks.first(), newQueue);
    persistDjSession();
    speakDjIntro(m_djSets.at(nextIndex));
}

void MainWindow::speakDjIntro(const moodify::DjSet &set)
{
    if (set.tracks.isEmpty())
        return;
    QString line = m_aiDjLines.value(trackKey(set.tracks.first()));
    if (line.isEmpty()) {
        line = moodify::djSetIntro(set, m_djInputs, moodify::djLocalNow());
    }
    m_djGreeted = true;
    emit m_context.playerController.noticeShown(line);
    // Warm the cache for the sets after this one (one batched free-tier
    // call); the template above remains the instant fallback.
    prefetchDjSetLines();
    if (!moodify::DjSpeaker::speakLine(line))
        return;
    // Duck playback under the voice, restore after the line should end.
    // A generation counter keeps an earlier line's timer from restoring
    // volume in the middle of a newer line. Cloud (Groq) speech adds
    // synthesis latency before the voice starts, hence the padding.
    if (auto *player = m_context.backend.existingPlayer()) {
        const int volume = m_context.playerController.volume();
        const int duckedVolume = qMax(5, volume * 35 / 100);
        player->setVolume(duckedVolume);
        const quint64 generation = ++m_djDuckGeneration;
        const int words = line.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts).size();
        const bool cloudSpeech =
            m_context.backend.ai() && m_context.backend.ai()->isConfigured();
        const int restoreMs =
            qBound(1800, words * 380 + (cloudSpeech ? 3000 : 0), 12000);
        QTimer::singleShot(restoreMs, this, [this, generation] {
            if (generation != m_djDuckGeneration)
                return; // a newer DJ line re-ducked in the meantime
            if (auto *current = m_context.backend.existingPlayer())
                current->setVolume(m_context.playerController.volume());
        });
    }
}

void MainWindow::prefetchDjSetLines()
{
    auto *ai = m_context.backend.ai();
    if (!ai || !ai->isConfigured() || m_aiDjRequestInFlight || !m_djSessionActive)
        return;

    QVector<Track> candidates;
    QSet<QString> seen;
    for (int i = qMax(0, m_djSetIndex + 1); i < m_djSets.size(); ++i) {
        const moodify::DjSet &set = m_djSets.at(i);
        if (set.tracks.isEmpty())
            continue;
        const Track &first = set.tracks.first();
        const QString key = trackKey(first);
        if (seen.contains(key) || m_aiDjLines.contains(key) || m_aiDjRequestedKeys.contains(key))
            continue;
        seen.insert(key);
        candidates.append(first);
    }
    if (candidates.isEmpty())
        return;
    for (const Track &candidate : candidates)
        m_aiDjRequestedKeys.insert(trackKey(candidate));
    if (m_aiDjRequestedKeys.size() > 500)
        m_aiDjRequestedKeys.clear();
    const quint64 requestId =
        ai->requestDjLines(candidates, moodify::djLocalNow().time().hour());
    if (requestId != 0) {
        m_aiDjRequestId = requestId;
        m_aiDjRequestInFlight = true;
    }
}

bool MainWindow::appendDjApiSet(const QVector<Track> &candidates, const QString &name,
                                const QString &reasonTag)
{
    if (!m_djSessionActive)
        return false;
    QVector<Track> picked;
    QSet<QString> seen;
    for (const Track &candidate : candidates) {
        if (picked.size() >= 5)
            break;
        if (candidate.title.trimmed().isEmpty())
            continue;
        if (!moodify::tasteEligible(candidate, m_djInputs.prefs))
            continue;
        if (candidate.durationSec > 0
            && (candidate.durationSec < 45 || candidate.durationSec > 900))
            continue;
        const QString key = trackKey(candidate);
        if (seen.contains(key) || m_djUsedKeys.contains(key))
            continue;
        seen.insert(key);
        picked.append(candidate);
    }
    if (picked.size() < 3)
        return false;
    m_djSets.append({name, reasonTag, picked});
    for (const Track &track : picked) {
        m_djUsedKeys.insert(trackKey(track));
        m_context.playerController.addToQueue(track);
    }
    persistDjSession();
    qInfo() << "DJ: appended API set" << name << "with" << picked.size() << "tracks";
    return true;
}

void MainWindow::requestDjApiSets()
{
    if (!m_djSessionActive || m_djApiInFlight)
        return;
    QStringList seedArtists;
    for (const moodify::TopArtist &artist : m_djInputs.topArtists30d) {
        if (!seedArtists.contains(artist.name, Qt::CaseInsensitive))
            seedArtists.append(artist.name);
        if (seedArtists.size() >= 3)
            break;
    }
    if (seedArtists.isEmpty()) {
        for (const Track &track : m_djInputs.history) {
            if (!track.artist.isEmpty()
                && !seedArtists.contains(track.artist, Qt::CaseInsensitive))
                seedArtists.append(track.artist);
            if (seedArtists.size() >= 3)
                break;
        }
    }
    QStringList seedGenres;
    for (const moodify::TopTrack &entry : m_djInputs.topTracks30d) {
        const QString genre = entry.track.genre.trimmed();
        if (!genre.isEmpty() && !seedGenres.contains(genre, Qt::CaseInsensitive))
            seedGenres.append(genre);
        if (seedGenres.size() >= 2)
            break;
    }
    if (seedArtists.isEmpty() && seedGenres.isEmpty())
        return;
    const int generation = ++m_djApiGeneration;
    m_djApiInFlight = true;
    m_context.backend.recommendations()->fetchRecommendations(seedArtists, seedGenres,
                                                              generation);
}

void MainWindow::requestDjAiDataset()
{
    auto *ai = m_context.backend.ai();
    if (!ai || !ai->isConfigured() || m_djAiRequestInFlight || !m_djSessionActive)
        return;

    const auto describe = [](const QVector<Track> &tracks, int cap) {
        QStringList parts;
        for (const Track &track : tracks) {
            if (static_cast<int>(parts.size()) >= cap)
                break;
            parts.append(QStringLiteral("\"%1\" by %2").arg(track.title, track.artist));
        }
        return parts.join(QStringLiteral("; "));
    };

    QStringList lines;
    QStringList artists;
    for (const moodify::TopArtist &top : m_djInputs.topArtists30d) {
        artists.append(top.name);
        if (artists.size() >= 3)
            break;
    }
    if (!artists.isEmpty())
        lines.append(tr("Favorite artists: %1").arg(artists.join(QStringLiteral(", "))));
    QVector<Track> recent;
    for (const moodify::TopTrack &entry : m_djInputs.topTracks30d)
        recent.append(entry.track);
    if (!recent.isEmpty())
        lines.append(tr("On repeat lately: %1").arg(describe(recent, 8)));
    QVector<Track> loved;
    for (const Track &track : m_djInputs.libraryTracks) {
        if (m_djInputs.prefs.likedTrackKeys.contains(trackKey(track)))
            loved.append(track);
    }
    if (!loved.isEmpty())
        lines.append(tr("Liked songs: %1").arg(describe(loved, 5)));
    QStringList genres;
    for (const Track &track : recent) {
        const QString genre = track.genre.trimmed();
        if (!genre.isEmpty() && !genres.contains(genre, Qt::CaseInsensitive))
            genres.append(genre);
        if (genres.size() >= 4)
            break;
    }
    if (!genres.isEmpty())
        lines.append(tr("Genres they love: %1").arg(genres.join(QStringLiteral(", "))));
    if (m_countryCharts && !m_countryCharts->tracks().isEmpty()) {
        QStringList chartTitles;
        for (const moodify::ChartTrack &chart : m_countryCharts->tracks()) {
            chartTitles.append(QStringLiteral("\"%1\" by %2").arg(chart.title, chart.artist));
            if (chartTitles.size() >= 5)
                break;
        }
        lines.append(tr("Now topping the charts in %1: %2")
                         .arg(m_countryCharts->country(), chartTitles.join(QStringLiteral("; "))));
    }
    const QString context = lines.join(QLatin1Char('\n'));
    if (context.trimmed().isEmpty())
        return;

    ++m_djAiGeneration;
    const quint64 requestId = ai->requestDjSetDataset(context);
    if (requestId == 0)
        return;
    m_djAiRequestId = requestId;
    m_djAiRequestInFlight = true;
}

void MainWindow::resolveDjAiDataset(const QVector<Track> &candidates)
{
    m_djAiResolved.clear();
    m_djAiPending = 0;
    if (candidates.isEmpty())
        return;
    QNetworkAccessManager *network = m_context.backend.network();
    if (!network)
        return;

    const int generation = m_djAiGeneration;
    const int cap = qMin(candidates.size(), 12);
    for (int i = 0; i < cap; ++i) {
        const Track candidate = candidates.at(i);
        const QString term = candidate.artist + QLatin1Char(' ') + candidate.title;
        const QUrl url(QStringLiteral("https://itunes.apple.com/search?term=")
                       + QUrl::toPercentEncoding(term)
                       + QStringLiteral("&media=music&entity=song&limit=1"));
        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::UserAgentHeader,
                          QStringLiteral("Moodify/1.0 (Windows)"));
        request.setTransferTimeout(10000);
        QNetworkReply *reply = network->get(request);
        ++m_djAiPending;
        connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
            reply->deleteLater();
            if (generation != m_djAiGeneration || m_djAiPending <= 0)
                return;
            if (reply->error() == QNetworkReply::NoError) {
                const QJsonObject object =
                    QJsonDocument::fromJson(reply->readAll()).object();
                const QVector<Track> results = moodify::RecommendationClient::
                    parseItunesSearchResults(object.value(QStringLiteral("results")).toArray());
                if (!results.isEmpty())
                    m_djAiResolved.append(results.first());
            }
            if (--m_djAiPending == 0)
                finishDjAiResolve(generation);
        });
    }
    // One slow reply must not strand the set forever.
    QTimer::singleShot(20000, this, [this, generation] {
        if (generation == m_djAiGeneration && m_djAiPending > 0)
            finishDjAiResolve(generation);
    });
}

void MainWindow::finishDjAiResolve(int generation)
{
    if (generation != m_djAiGeneration) {
        m_djAiPending = 0;
        m_djAiResolved.clear();
        return;
    }
    m_djAiPending = 0;
    const QVector<Track> resolved = m_djAiResolved;
    m_djAiResolved.clear();
    if (m_djSessionActive)
        appendDjApiSet(resolved, tr("AI picks"), QStringLiteral("api_ai_picks"));
}

void MainWindow::persistDjSession()
{
    QJsonObject root;
    root.insert(QStringLiteral("active"), m_djSessionActive);
    root.insert(QStringLiteral("setIndex"), m_djSetIndex);
    QJsonArray sets;
    if (m_djSessionActive) {
        for (const moodify::DjSet &set : m_djSets) {
            QJsonObject setObject;
            setObject.insert(QStringLiteral("name"), set.name);
            setObject.insert(QStringLiteral("reasonTag"), set.reasonTag);
            QJsonArray tracks;
            for (const Track &track : set.tracks)
                tracks.append(djTrackToJson(track));
            setObject.insert(QStringLiteral("tracks"), tracks);
            sets.append(setObject);
        }
    }
    root.insert(QStringLiteral("sets"), sets);
    QJsonArray usedKeys;
    if (m_djSessionActive) {
        for (const QString &key : m_djUsedKeys)
            usedKeys.append(key);
    }
    root.insert(QStringLiteral("usedKeys"), usedKeys);
    QSettings().setValue(QStringLiteral("moodify/djSession"),
                         QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
    QSettings().sync();
}

void MainWindow::restoreDjSession()
{
    const QJsonObject root = QJsonDocument::fromJson(
        QSettings().value(QStringLiteral("moodify/djSession")).toString().toUtf8())
                                 .object();
    if (!root.value(QStringLiteral("active")).toBool())
        return;

    QVector<moodify::DjSet> sets;
    for (const QJsonValue &setValue : root.value(QStringLiteral("sets")).toArray()) {
        const QJsonObject setObject = setValue.toObject();
        moodify::DjSet set;
        set.name = setObject.value(QStringLiteral("name")).toString();
        set.reasonTag = setObject.value(QStringLiteral("reasonTag")).toString();
        for (const QJsonValue &trackValue : setObject.value(QStringLiteral("tracks")).toArray()) {
            const Track track = djTrackFromJson(trackValue.toObject());
            if (!track.title.isEmpty())
                set.tracks.append(track);
        }
        if (!set.tracks.isEmpty())
            sets.append(set);
    }
    if (sets.isEmpty())
        return;

    m_djSets = sets;
    m_djSetIndex = qBound(0, root.value(QStringLiteral("setIndex")).toInt(), sets.size() - 1);
    m_djUsedKeys.clear();
    for (const QJsonValue &keyValue : root.value(QStringLiteral("usedKeys")).toArray())
        m_djUsedKeys.insert(keyValue.toString());
    for (const moodify::DjSet &set : sets) {
        for (const Track &track : set.tracks)
            m_djUsedKeys.insert(trackKey(track));
    }
    m_djThemeSkips = loadDjThemeSkips();
    m_djInputs = moodify::gatherPersonalizationInputs(m_context);
    m_djSessionActive = true;
    if (m_homePage)
        m_homePage->setDjActive(true);
}

PodcastsPage *MainWindow::ensurePodcastsPage()
{
    if (!m_podcastsPage)
        m_podcastsPage = new PodcastsPage(m_context, this);
    return m_podcastsPage;
}

ProfilePage *MainWindow::ensureProfilePage()
{
    if (!m_profilePage) {
        m_profilePage = new ProfilePage(m_context, this);
        connect(m_profilePage, &ProfilePage::openWrappedRequested, this,
                [this] { navigateTo(ensureWrappedPage()); });
        if (!m_spotifyPlaylists.isEmpty())
            m_profilePage->setSpotifyPlaylists(m_spotifyPlaylists);
    }
    return m_profilePage;
}

SettingsPage *MainWindow::ensureSettingsPage()
{
    if (!m_settingsPage) {
        m_settingsPage = new SettingsPage(m_context, this);
        connect(m_settingsPage, &SettingsPage::openEqualizerRequested, this,
                &MainWindow::openEqualizer);
        connect(m_settingsPage, &SettingsPage::openProfileRequested, this,
                [this] { openProfile(); });
        connect(m_settingsPage, &SettingsPage::languageChanged, this, [this] {
            // Deferred so the combo handler returns first; the window
            // is recreated in place (no process restart, playback and
            // session state live in the context singletons).
            QTimer::singleShot(0, this, [this] { recreateMainWindow(); });
        });
        connect(m_settingsPage, &SettingsPage::settingsChanged, this, [this] {
            applyAnnouncementsEnabled();
            if (m_sidebar)
                m_sidebar->refreshLibraryItems();
            if (m_djSessionActive
                && !QSettings().value(QStringLiteral("moodify/settings/djAnnouncements"), false).toBool())
                stopDjSession();
        });
    }
    return m_settingsPage;
}

EqualizerPage *MainWindow::ensureEqualizerPage()
{
    if (!m_eqPage) {
        m_eqPage = new EqualizerPage(m_context, this);
        connect(m_eqPage, &EqualizerPage::equalizerChanged, this,
                [this](bool enabled, double preampDb,
                       const std::array<double, Player::kBandCount> &gains) {
                    m_context.backend.player()->setEqualizer(enabled, preampDb, gains);
                    m_playerBar->setEqualizerActive(enabled);
                });
        connect(m_context.backend.player(), &Player::audioMetrics, this,
                [this](qreal, qreal, const QVector<qreal> &bands) {
                    if (m_eqPage)
                        m_eqPage->setAudioBands(bands);
                });
    }
    return m_eqPage;
}

void MainWindow::connectSignals()
{
    connect(m_titleBar, &TitleBar::themeModeChanged, this, [this] {
        // Cycling back to Dynamic re-derives dark/accent from the
        // current artwork (or the idle backdrop); Dark/Light were applied
        // by setThemeMode.
        if (Theme::themeMode() != Theme::ThemeMode::Dynamic)
            return;
        if (const Track track = shownTrack(); !track.title.isEmpty())
            Theme::applyTrackTheme(track);
        else
            Theme::applyIdleTheme();
    });

    // Auto-update: check GitHub Releases shortly after startup (opt-out
    // in Settings), confirm via UpdateDialog, download the update,
    // then — only after playback and any yt-dlp helpers are stopped —
    // launch it and quit. The preferred asset is the single-file
    // MoodifyUpdater.exe: it closes Moodify natively (no PowerShell),
    // swaps the app files WITHOUT touching/shipping loose ffmpeg.exe/
    // yt-dlp.exe copies, and reopens Moodify when done (Spotify-style).
    // The legacy NSIS setup remains as a fallback asset; it closes a
    // running Moodify itself (see Moodify.nsi) as a safety net.
    UpdateChecker *updater = m_context.backend.updateChecker();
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
                            if (auto *player = m_context.backend.existingPlayer())
                            player->stop();
                            m_context.backend.ytdlp()->stopAllProcesses();
                            m_context.backend.downloader()->cancelAll();
                            const QPointer<UpdateDialog> guard(dialog);
                            // TerminateProcess is async: give the helpers
                            // a beat to actually exit (releasing their
                            // image locks) before launching the installer.
                            QTimer::singleShot(400, this, [this, guard] {
                                if (!guard)
                                    return;
                                const QString filePath =
                                    guard->property("updateFilePath").toString();
                                // The native updater needs to know the
                                // install folder (it may be running from
                                // %TEMP%). Only pass the flags to it, not
                                // to the NSIS fallback (unknown switches).
                                const QStringList launchArgs =
                                    filePath.endsWith(QStringLiteral("MoodifyUpdater.exe"),
                                                      Qt::CaseInsensitive)
                                        ? QStringList{QStringLiteral("--install-dir"),
                                                      QCoreApplication::applicationDirPath(),
                                                      QStringLiteral("--from-app")}
                                        : QStringList{};
                                if (QProcess::startDetached(filePath, launchArgs)) {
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
            SpotifyClient *spotify = m_context.backend.spotify();
            YouTubeClient *youtube = m_context.backend.youtube();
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
            m_context.userProfile.clearSpotifyName();
            ModalDialog::inform(
                this, tr("Log out"),
                wasConnected
                    ? tr("Signed out of your connected accounts. "
                                     "Your local profile, playlists and listening history stay on this device.")
                    : tr("You are using a local profile — there is no account to sign out of."));
        }
    });

    // Direct Spotify downloader: route its progress through the player
    // status bar so saving a playlist to mp3 is visible next to playback.
    if (auto *downloader = Backend::instance()->downloader()) {
        connect(downloader, &SpotifyDownloader::progress, this,
                [](int done, int total, const QString &status) {
                    if (total <= 0) {
                        emit PlayerController::instance()->noticeShown(status);
                        return;
                    }
                    emit PlayerController::instance()->noticeShown(
                        QStringLiteral("%1 (%2/%3)").arg(status).arg(done).arg(total));
                });
        connect(downloader, &SpotifyDownloader::batchFinished, this,
                [](int ok, int failed) {
                    const QString message = failed == 0
                        ? tr("Downloaded %1 songs").arg(ok)
                        : tr("Downloaded %1 songs (%2 failed)").arg(ok).arg(failed);
                    emit PlayerController::instance()->noticeShown(message);
                });
    }

    // Notifications: the service (public chart/release APIs + app
    // updates) feeds the title-bar bell; clicks navigate by category.
    NotificationService *notifications = m_context.backend.notifications();
    connect(notifications, &NotificationService::notificationsChanged, this,
            [this](const QList<NotificationItem> &items) {
                m_titleBar->setNotifications(items);
            });
    m_titleBar->setNotifications(notifications->notifications());
    applyAnnouncementsEnabled();

    // Persistent profile identity → title-bar account button/popover.
    m_titleBar->setProfileName(m_context.userProfile.displayName());
    connect(&m_context.userProfile, &UserProfile::profileChanged, this, [this] {
        m_titleBar->setProfileName(m_context.userProfile.displayName());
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
    m_playerBar->setEqualizerActive(
        QSettings().value(QStringLiteral("eq/enabled"), false).toBool());



    connect(&m_context.playerController, &PlayerController::trackChanged, this,
            [this](const Track &) { regenerateBackdrop(); });
    connect(&m_context.playerController, &PlayerController::trackChanged, this,
            [this](const Track &track) {
                if (!m_djSessionActive)
                    return;
                const QString key = trackKey(track);
                for (int i = m_djSetIndex + 1; i < m_djSets.size(); ++i) {
                    const moodify::DjSet &set = m_djSets.at(i);
                    if (!set.tracks.isEmpty() && trackKey(set.tracks.first()) == key) {
                        m_djSetIndex = i;
                        persistDjSession();
                        speakDjIntro(set);
                        return;
                    }
                }
                // Manual play / autoplay takeover: end the session quietly.
                bool inSession = false;
                for (const moodify::DjSet &set : m_djSets) {
                    for (const Track &queued : set.tracks) {
                        if (trackKey(queued) == key)
                            inSession = true;
                    }
                }
                if (!inSession)
                    stopDjSession();
            });
    connect(&m_context.playerController, &PlayerController::trackSettled, this,
            [this](const Track &) { applyTrackTheme(); });
    // Optional DJ intro lines (Settings -> Playback): shown as a status
    // line, and spoken when built with MOODIFY_TTS. When the Groq cloud
    // AI is configured, one batched request per queue prefetches lines
    // for upcoming tracks; the local template line is always the
    // instant fallback (and is what the current track announces with,
    // since a cloud reply cannot beat the track start).
    if (auto *ai = m_context.backend.ai()) {
        // The DJ voice: Groq neural speech when Cloud AI is configured,
        // OS voices otherwise (see DjSpeaker).
        moodify::DjSpeaker::setSpeechClient(ai);
        // AI-curated dataset: Groq picks songs, iTunes Search resolves
        // them into validated tracks (resolveDjAiDataset).
        connect(ai, &moodify::AiClient::djDatasetReady, this,
                [this](quint64 requestId, const QVector<Track> &tracks) {
                    if (requestId != m_djAiRequestId)
                        return;
                    m_djAiRequestInFlight = false;
                    if (!m_djSessionActive)
                        return;
                    resolveDjAiDataset(tracks);
                });
        connect(ai, &moodify::AiClient::aiRequestFailed, this,
                [this](quint64 requestId, const QString &operation, const QString &error) {
                    if (operation == QLatin1String("dj-dataset") && requestId == m_djAiRequestId) {
                        m_djAiRequestInFlight = false;
                        qInfo() << "AI DJ dataset failed:" << error;
                    }
                });
        // Deezer/iTunes related radio sets (keyless recommendation APIs).
        connect(m_context.backend.recommendations(),
                &moodify::RecommendationClient::recommendationsReady, this,
                [this](int generation, const QVector<Track> &tracks) {
                    if (generation != m_djApiGeneration)
                        return;
                    m_djApiInFlight = false;
                    if (m_djSessionActive)
                        appendDjApiSet(tracks, tr("Related radio"),
                                       QStringLiteral("api_related"));
                });
        connect(m_context.backend.recommendations(),
                &moodify::RecommendationClient::recommendationsFailed, this,
                [this](int generation, const QString &error) {
                    if (generation != m_djApiGeneration)
                        return;
                    m_djApiInFlight = false;
                    qInfo() << "DJ related-radio fetch failed:" << error;
                });
        connect(ai, &moodify::AiClient::djLinesReady, this,
                [this](quint64 requestId, const QHash<QString, QString> &lines) {
                    if (requestId != m_aiDjRequestId)
                        return;
                    m_aiDjRequestInFlight = false;
                    for (auto it = lines.constBegin(); it != lines.constEnd(); ++it)
                        m_aiDjLines.insert(it.key(), it.value());
                    if (m_aiDjLines.size() > 500)
                        m_aiDjLines.clear();
                    // Refresh the status text only if the still-current
                    // track was in the batch; never speak a late line.
                    if (m_context.playerController.hasTrack()) {
                        const QString currentKey =
                            trackKey(m_context.playerController.currentTrack());
                        const auto it = lines.constFind(currentKey);
                        if (it != lines.constEnd()
                            && QSettings()
                                   .value(QStringLiteral("moodify/settings/djAnnouncements"),
                                          false)
                                   .toBool())
                            emit m_context.playerController.noticeShown(it.value());
                    }
                });
        connect(ai, &moodify::AiClient::aiRequestFailed, this,
                [this](quint64 requestId, const QString &operation, const QString &error) {
                    if (operation == QLatin1String("dj-lines") && requestId == m_aiDjRequestId) {
                        m_aiDjRequestInFlight = false;
                        qInfo() << "Cloud AI DJ lines failed, using templates:" << error;
                    }
                });
    }
    connect(&m_context.playerController, &PlayerController::trackSettled, this,
            [this](const Track &track) {
                if (m_djSessionActive)
                    return;
                if (!QSettings().value(QStringLiteral("moodify/settings/djAnnouncements"), false)
                         .toBool())
                    return;
                moodify::ListeningStats *stats = m_context.playerController.listeningStats();
                const QVector<moodify::TopTrack> top =
                    stats ? stats->topTracks(20, 0) : QVector<moodify::TopTrack>{};
                QString line = m_aiDjLines.value(trackKey(track));
                if (line.isEmpty()) {
                    const QString profileName = m_context.userProfile.displayName();
                    line = moodify::djLineFor(
                        track, top, moodify::djLocalNow(), !m_djGreeted,
                        profileName == QLatin1String("You") ? QString() : profileName);
                }
                m_djGreeted = true;
                emit m_context.playerController.noticeShown(line);
                moodify::DjSpeaker::speakLine(line);

                // Prefetch cloud lines for the rest of the queue (one
                // batched Groq call, free-tier friendly). Keys already
                // requested are not re-asked, so failures/429s cannot
                // turn into a request per track.
                auto *ai = m_context.backend.ai();
                if (!ai || !ai->isConfigured() || m_aiDjRequestInFlight)
                    return;
                const QString currentKey = trackKey(track);
                QVector<Track> candidates;
                QSet<QString> seen;
                for (const Track &queued : m_context.playerController.queue()) {
                    const QString key = trackKey(queued);
                    if (key == currentKey || seen.contains(key)
                        || m_aiDjLines.contains(key) || m_aiDjRequestedKeys.contains(key))
                        continue;
                    seen.insert(key);
                    candidates.append(queued);
                    if (candidates.size() >= 30)
                        break;
                }
                if (candidates.isEmpty())
                    return;
                for (const Track &candidate : candidates)
                    m_aiDjRequestedKeys.insert(trackKey(candidate));
                if (m_aiDjRequestedKeys.size() > 500)
                    m_aiDjRequestedKeys.clear();
                const quint64 requestId = ai->requestDjLines(
                    candidates, moodify::djLocalNow().time().hour());
                if (requestId != 0) {
                    m_aiDjRequestId = requestId;
                    m_aiDjRequestInFlight = true;
                }
            });
    // Settings → Display → "show the now-playing panel when you click
    // play": opening the right-hand panel on the transition into
    // Playing covers both the play button and track changes.
    connect(&m_context.playerController, &PlayerController::playbackStateChanged, this,
            [this](bool playing) {
                if (playing
                    && QSettings().value(QStringLiteral("moodify/settings/nowPlayingOnPlay"), false).toBool()) {
                    m_rightPanel->show();
                    m_rightPanel->showNowPlayingView();
                }
            });
    connect(&m_context.artworkCache, &ArtworkCache::artworkReady, this,
            [this](const QString &key) {
                if (const Track track = shownTrack();
                    !track.title.isEmpty() && ArtworkCache::keyFor(track) == key) {
                    regenerateBackdrop();
                    applyTrackTheme();
                }
            });

    connect(m_sidebar, &LibrarySidebar::openPlaylistRequested, this, &MainWindow::openPlaylist);
    connect(m_sidebar, &LibrarySidebar::openLikedSongsRequested, this,
            &MainWindow::openLikedSongs);
    connect(m_sidebar, &LibrarySidebar::playDjMixRequested, this, &MainWindow::playDjMix);
    connect(m_sidebar, &LibrarySidebar::openDownloadedRequested, this,
            &MainWindow::openDownloaded);
    connect(m_sidebar, &LibrarySidebar::openPodcastsRequested, this,
            [this] { navigateTo(ensurePodcastsPage()); });
    connect(m_sidebar, &LibrarySidebar::openSpotifyLikedSongsRequested, this,
            &MainWindow::openSpotifyLikedSongs);
    connect(m_sidebar, &LibrarySidebar::openArtistRequested, this, [this](int id) {
        if (const ArtistInfo *artist = m_context.sampleData.artistById(id))
            openArtist(artist->name);
    });
    connect(m_sidebar, &LibrarySidebar::openAlbumRequested, this, [this](int id) {
        if (const AlbumInfo *album = m_context.sampleData.albumById(id))
            openAlbum(album->title);
    });

    connect(m_searchPage, &SearchPage::searchRequested, this, [this](const QString &query) {
        m_searchPage->recordSearch(query);
        m_titleBar->searchEdit()->setText(query);
    });

    Navigation *navigation = &m_context.navigation;
    connect(navigation, &Navigation::openArtistRequested, this, &MainWindow::openArtist);
    connect(navigation, &Navigation::openAlbumRequested, this, &MainWindow::openAlbum);
    connect(navigation, &Navigation::openDeezerAlbumRequested, this, &MainWindow::openDeezerAlbum);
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
    connect(navigation, &Navigation::openTracksRequested, this,
            [this](const QString &title, const QVector<Track> &tracks) {
                PlaylistInfo info;
                info.title = title;
                info.creator = QStringLiteral("Moodify");
                info.isPublic = false;
                info.tracks = tracks;
                info.color1 = !tracks.isEmpty() && tracks.first().color1.isValid()
                                  ? tracks.first().color1
                                  : Theme::accent();
                info.color2 = !tracks.isEmpty() && tracks.first().color2.isValid()
                                  ? tracks.first().color2
                                  : Theme::accent().darker(150);
                auto *page = new PlaylistPage(m_context, info, this);
                page->hideSaveButton();
                navigateTo(page);
            });


    SpotifyClient *spotify = m_context.backend.spotify();
    connect(m_sidebar, &LibrarySidebar::openSpotifyPlaylistRequested, this,
            &MainWindow::openSpotifyPlaylist);

    connect(&m_context.savedLibrary, &SavedLibrary::libraryChanged, this, [this] {
        m_sidebar->setSavedAlbums(m_context.savedLibrary.albums());
        m_sidebar->setSavedArtists(m_context.savedLibrary.artists());
        m_sidebar->setSavedPlaylists(m_context.savedLibrary.playlists());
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
                auto *page = new PlaylistPage(m_context, info, this);
                page->setLibraryKey(QStringLiteral("spotify"), playlistId, info.title);
                navigateTo(page);
                QString cover;
                for (const RemotePlaylist &playlist : std::as_const(m_spotifyPlaylists)) {
                    if (playlist.id == playlistId)
                        cover = playlist.imageUrl;
                }
                m_homePage->recordPlace(
                    {QStringLiteral("spotify"), playlistId, info.title, info.title, cover});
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
                navigateTo(new PlaylistPage(m_context, liked, this));
                m_homePage->recordPlace(
                    {QStringLiteral("spotify-liked"), {}, liked.title, liked.title, {}});
            });

    connect(spotify, &SpotifyClient::profileLoaded, this, [this](const SpotifyProfile &profile) {
        if (!profile.valid)
            return;
        qInfo() << "Spotify profile:" << profile.name << profile.country;
        // Persisted on the local profile (ProfilePage and the title
        // bar follow UserProfile::profileChanged).
        m_context.userProfile.setSpotifyName(profile.name);
    });

    connect(spotify, &SpotifyClient::recentlyPlayedLoaded, this,
            [this](const QVector<Track> &tracks) {
                m_remoteRecentTracks = tracks;
                refreshRecentlyPlayed();
            });
    connect(&m_context.playerController, &PlayerController::playHistoryChanged, this,
            [this](const QVector<Track> &) { refreshRecentlyPlayed(); });


    connect(spotify, &SpotifyClient::feedFailed, this,
            [](const QString &error) { qInfo() << "Spotify feed failed:" << error; });


    YouTubeClient *youtube = m_context.backend.youtube();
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
        auto *page = new PlaylistPage(m_context, info, this);
        page->setLibraryKey(QStringLiteral("youtube"), QStringLiteral("liked"), info.title);
        navigateTo(page);
    });
    connect(youtube, &YouTubeClient::authenticated, this, [this] {
        m_sidebar->setYouTubeLikedAvailable(true);
        m_context.backend.youtube()->fetchLikedVideos(50);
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


    AlbumClient *albumClient = m_context.backend.albumClient();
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

    DeezerAlbumClient *deezerClient = m_context.backend.deezerAlbumClient();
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
                SpotifyClient *spotify = m_context.backend.spotify();
                if (spotify && spotify->isAuthenticated()) {
                    m_pendingAlbumStage = 2;
                    spotify->fetchAlbumTracksBySearch(m_pendingAlbumTitle,
                                                      m_pendingAlbumArtist);
                } else {
                    m_pendingAlbumStage = 3;
                    m_context.backend.albumClient()->fetchAlbumTracks(
                        m_pendingAlbumTitle, m_pendingAlbumArtist);
                }
            });

    SpotifyClient *spotifyClient = m_context.backend.spotify();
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
                    m_context.backend.deezerAlbumClient()->fetchAlbumTracks(
                        m_pendingAlbumTitle, m_pendingAlbumArtist);
                } else if (m_pendingAlbumStage == 2) {
                    qInfo() << "Spotify album search failed for" << m_pendingAlbumTitle
                            << ":" << error;
                    m_pendingAlbumStage = 3;
                    m_context.backend.albumClient()->fetchAlbumTracks(
                        m_pendingAlbumTitle, m_pendingAlbumArtist);
                }
            });


    PlayerController *discordPlayer = &m_context.playerController;
    const auto publishDiscordTrack = [this, discordPlayer] {
        if (!discordPlayer->hasTrack() || !discordPlayer->isPlaying())
            return;
        const Track &track = discordPlayer->currentTrack();
        QString artworkUrl = track.artworkUrl;
        if (!artworkUrl.startsWith(QStringLiteral("http"))
            && track.source == TrackSource::YouTube && !track.id.isEmpty())
            artworkUrl = QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg").arg(track.id);
        m_context.backend.discord()->updateTrack(
            track.title, track.artist, track.album,
            QDateTime::currentSecsSinceEpoch() - discordPlayer->positionSeconds(), artworkUrl,
            track.durationSec);
    };
    connect(discordPlayer, &PlayerController::trackChanged, this,
            [publishDiscordTrack](const Track &) { publishDiscordTrack(); });
    connect(discordPlayer, &PlayerController::playbackStateChanged, this,
            [this, publishDiscordTrack](bool playing) {
                DiscordRichPresence *discord = m_context.backend.discord();
                if (!playing)
                    discord->clear();
                else
                    publishDiscordTrack();
            });
    if (discordPlayer->hasTrack() && discordPlayer->isPlaying())
        publishDiscordTrack();

    connect(m_context.backend.discordBot(), &DiscordBotClient::statusMessage, this,
            [this](const QString &message) {
                emit m_context.playerController.noticeShown(message);
            });
    if (DiscordRemote *remote = m_context.backend.discordRemote()) {
        connect(remote, &DiscordRemote::notice, this, [this](const QString &text) {
            emit m_context.playerController.noticeShown(text);
        });
        // The voice channel is the speaker now: local playback pauses so the
        // song is not heard twice.
        // The backdrop and dynamic theme follow the bot's song too.
        connect(remote, &DiscordRemote::trackChanged, this, [this] {
            regenerateBackdrop();
            applyTrackTheme();
        });
        connect(remote, &DiscordRemote::activeChanged, this, [this] {
            regenerateBackdrop();
            applyTrackTheme();
        });
        connect(remote, &DiscordRemote::stateChanged, this, [this, remote] {
            if (remote->isActive() && m_context.playerController.isPlaying())
                m_context.playerController.togglePlay();
        });
        // A song picked anywhere in Moodify during a Discord play goes to
        // the bot (same list: it jumps there) instead of playing here too.
        m_context.playerController.setPlayInterceptor(
            [this, remote](const Track &track, const QVector<Track> &context, int contextIndex) {
                if (!remote->isActive() && !remote->isStarting())
                    return false;
                remote->playFrom(track, context, m_context.playerController.shuffleEnabled(),
                                 contextIndex);
                return true;
            });
        // The shuffle button (bar, fullscreen, media keys) also shuffles
        // what is left of a Discord play.
        connect(&m_context.playerController, &PlayerController::shuffleChanged, remote,
                [remote](bool enabled) { remote->setShuffle(enabled); });
    }

    connect(&m_context.backend, &Backend::discordJoinRequested, this,
            [this](const QString &userId, const QString &username) {
                QTimer::singleShot(0, this, [this, userId, username] {
                    askDiscordJoin(userId, username);
                });
            });
}

void MainWindow::askDiscordJoin(const QString &userId, const QString &username)
{
    // Discord drops an unanswered request after about 30 seconds.
    constexpr int kDiscordJoinWindowMs = 25000;
    const QString name = username.isEmpty() ? tr("Someone") : username;
    auto *dialog = new ModalDialog(tr("Listening session"),
                                   tr("%1 wants to join your listening session").arg(name),
                                   ModalDialog::Mode::Confirm, tr("Accept"), this);
    connect(dialog, &QDialog::finished, this, [this, dialog, userId](int result) {
        m_context.backend.discord()->replyJoinRequest(userId, result == QDialog::Accepted);
        dialog->deleteLater();
    });
    QTimer::singleShot(kDiscordJoinWindowMs, dialog, [dialog] { dialog->reject(); });
    if (!isVisible() || isMinimized())
        restoreFromTray();
    dialog->open();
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
    m_context.backend.discord()->clear();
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
    m_context.backend.notifications()->markRead(item.id);
    switch (item.category) {
    case NotificationCategory::NewRelease:
        if (!item.target.isEmpty())
            emit m_context.navigation.openAlbumRequested(item.target);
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
        m_context.backend.updateChecker()->checkForUpdates();
        break;
    }
}

bool MainWindow::activateNotificationById(const QString &id)
{
    if (id.isEmpty())
        return false;
    for (const NotificationItem &item : m_context.backend.notifications()->notifications()) {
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
        m_context.backend.notifications()->refresh();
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
    QAction *show = menu->addAction(tr("Show Moodify"));
    QAction *close = menu->addAction(tr("Close"));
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
    SpotifyClient *spotify = m_context.backend.spotify();
    qInfo() << "Spotify authenticated:" << spotify->isAuthenticated()
            << "client id:" << !spotify->clientId().isEmpty();
    if (spotify->isAuthenticated()) {
        m_sidebar->setSpotifyLikedAvailable(true);
        spotify->fetchProfile();
        spotify->fetchPlaylists();
        spotify->fetchRecentlyPlayed(20);
    }

    YouTubeClient *youtube = m_context.backend.youtube();
    if (youtube->isAuthenticated())
        m_sidebar->setYouTubeLikedAvailable(true);
}

void MainWindow::refreshRecentlyPlayed()
{
    if (!m_homePage)
        return;



    QVector<Track> merged = m_context.playerController.playHistory();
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

