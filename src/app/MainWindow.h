#pragma once

#include <QMainWindow>
#include <QThreadPool>
#include <QAbstractNativeEventFilter>
#include <QHash>
#include <QPoint>
#include <QSet>
#include <QPointer>
#include <QPixmap>
#include <QVector>

#include "Backend.h"
#include "DjSession.h"
#include "Track.h"

class EqualizerPage;
class HomePage;
class FullscreenPlayer;
class LibrarySidebar;
class LyricsPage;
class NowPlayingPanel;
class PlayerBar;
class PlaylistPage;
class PodcastsPage;
class WrappedPage;
class ProfilePage;
class QGraphicsOpacityEffect;
class QPropertyAnimation;
class QSystemTrayIcon;
class QVariantAnimation;
class QSplitter;
class QStackedWidget;
class QTimer;
class SearchPage;
class SettingsPage;
class TitleBar;

namespace moodify {
class CountryChartsManager;
class MediaControls;
class MiniPlayer;
struct AppContext;
struct NotificationItem;
class WindowsToastNotifier;
} // namespace moodify



// The three-column layout needs this much width; below it the window
// switches to the compact layout, which fits down to kCompactMinWidth.
inline constexpr int kWideLayoutWidth = 1080;

class MainWindow : public QMainWindow, public QAbstractNativeEventFilter
{
    Q_OBJECT
public:
    explicit MainWindow(moodify::AppContext &context, QWidget *parent = nullptr);
    ~MainWindow() override;

    // The live main window. A language switch replaces the window object,
    // so anything that outlives a window (timers, IPC handlers) must look
    // it up here instead of capturing a pointer. Null before the first
    // window exists and after the last one is destroyed.
    static MainWindow *current();

    // Activates a notification by id (Windows toast click, delivered
    // as --notification-id=<id> via main.cpp). Marks it read and
    // navigates by category, exactly like a bell-row click. Returns
    // false when no such notification exists (yet).
    bool activateNotificationById(const QString &id);

    // Shows the window again from the tray or a minimized state, keeping
    // its maximized state (a second launch should use this, not showNormal).
    void restoreFromTray();

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void setupUi();
    void setupPages();
    void setupTray();
    void connectSignals();
    void restoreUiState();
    void askDiscordJoin(const QString &userId, const QString &username);

    void navigateTo(QWidget *page);
    void pruneDynamicPages();
    void goBack();
    void goForward();
    void updateNavButtons();

    void openHome();
    void openPlaylist(int playlistId);
    void openAlbum(const QString &albumTitle);
    void openDeezerAlbum(const QString &albumTitle, const QString &artist,
                         const QString &deezerId);


    void beginAlbumFetch();
    void applyFetchedAlbumTracks(const QString &title, const QString &artist,
                                 const QVector<Track> &tracks);
    void clearPendingAlbum();
    void openArtist(const QString &artistName);
    void openLikedSongs();
    void openDownloaded();
    void openSpotifyLikedSongs();
    void openLocalPlaylist(int playlistId);
    void openLyrics();
    void closeLyrics();
    // Lazy page factories (Settings/Profile/Lyrics are built on first
    // visit instead of all in the constructor before first paint).
    LyricsPage *ensureLyricsPage();
    ProfilePage *ensureProfilePage();
    PodcastsPage *ensurePodcastsPage();
    WrappedPage *ensureWrappedPage();
    SettingsPage *ensureSettingsPage();
    EqualizerPage *ensureEqualizerPage();
    void openEqualizer();
    void closeEqualizer();
    void openProfile();
    void openSettings();
    void setRightPanelVisible(bool visible);
    // Below kWideLayoutWidth the side panels fold away so the window fits
    // half- and quarter-screen snaps; the right panel then takes the
    // content area's place while it is open.
    void setCompactLayout(bool compact);
    void syncCompactPanels();
    void toggleFullscreen();
    // Live language switch: builds a fresh window (new translator is
    // already installed) and swaps it in without restarting the process.
    void recreateMainWindow();
    void toggleMiniPlayer();
    // Spotify-style DJ session: thematic sets with spoken intros.
    // toggleDjSession() starts it or hard-resets to the next set. No button
    // calls it in this fork; it is kept so upstream merges stay clean.
    void toggleDjSession();
    // The library's "DJ Mix": plays a new shuffled mix of suggestions.
    void playDjMix();
    moodify::DjSessionInputs djSessionInputs() const;
    void startDjSession();
    void stopDjSession();
    void advanceDjSet();
    void buildMoreDjSets();
    void speakDjIntro(const moodify::DjSet &set);
    void prefetchDjSetLines();
    // API-sourced DJ sets: Deezer/iTunes related radio and a
    // Groq-curated dataset resolved via iTunes Search. Both arrive
    // async and append to the live session queue.
    void requestDjApiSets();
    void requestDjAiDataset();
    void resolveDjAiDataset(const QVector<Track> &candidates);
    void finishDjAiResolve(int generation);
    bool appendDjApiSet(const QVector<Track> &candidates, const QString &name,
                        const QString &reasonTag);
    void persistDjSession();
    void restoreSpotifySession();



    void refreshRecentlyPlayed();



    bool minimizeToTrayEnabled() const;
    void openSpotifyPlaylist(const QString &playlistId);
    void openYouTubeLiked();
    void cancelPendingNavigation();
    // Re-reads Settings → Display → announcements and syncs the
    // bell button (and fetches fresh notifications when re-enabled).
    void applyAnnouncementsEnabled();
    void activateNotificationItem(const moodify::NotificationItem &item);
    void updateBackdrop();



    void regenerateBackdrop();
    void applyTrackTheme();
    Track shownTrack() const;



    Qt::Edges resizeEdgesAt(const QPoint &globalPos) const;
    bool applyNativeRoundedCorners(bool round);
    // Gives the frameless window the native sizing frame styles so Windows
    // snaps it to screen halves and quarters on drag (see nativeEvent).
    void enableNativeSnap();


    void updateResizeCursor(Qt::Edges edges);
    void clearResizeCursor();

    moodify::AppContext &m_context;
    TitleBar *m_titleBar = nullptr;
    LibrarySidebar *m_sidebar = nullptr;
    QSplitter *m_splitter = nullptr;
    QStackedWidget *m_stack = nullptr;
    NowPlayingPanel *m_rightPanel = nullptr;
    QWidget *m_centerCard = nullptr;
    int m_rightPanelWideMax = QWIDGETSIZE_MAX;
    bool m_compact = false;
    bool m_sidebarFoldedForCompact = false;
    bool m_rightPanelOpenBeforeCompact = false;
    PlayerBar *m_playerBar = nullptr;
    EqualizerPage *m_eqPage = nullptr;
    FullscreenPlayer *m_fullscreenPlayer = nullptr;
    moodify::MiniPlayer *m_miniPlayer = nullptr;

    HomePage *m_homePage = nullptr;
    SearchPage *m_searchPage = nullptr;
    SettingsPage *m_settingsPage = nullptr;
    ProfilePage *m_profilePage = nullptr;
    PodcastsPage *m_podcastsPage = nullptr;
    WrappedPage *m_wrappedPage = nullptr;
    LyricsPage *m_lyricsPage = nullptr;

    QVector<QWidget *> m_history;
    int m_historyIndex = -1;
    QPointer<PlaylistPage> m_pendingAlbumPage;
    QString m_pendingAlbumTitle;
    QString m_pendingAlbumArtist;
    QString m_pendingAlbumId;
    int m_pendingAlbumStage = 99;
    bool m_pendingAlbumNavigate = false;
    QVector<Track> m_remoteRecentTracks;
    moodify::CountryChartsManager *m_countryCharts = nullptr;
    QWidget *m_currentPage = nullptr;
    QHash<QString, QString> m_spotifyPlaylistNames;
    QVector<moodify::RemotePlaylist> m_spotifyPlaylists;
    bool m_pendingLikedSongsOpen = false;
    bool m_pendingYouTubeLikedOpen = false;
    QString m_pendingSpotifyPlaylistId;
    QPixmap m_backdrop;
    QTimer *m_backdropTimer = nullptr;
    quint64 m_backdropGeneration = 0;
    // Its destructor waits for a render that still points at the window.
    QThreadPool m_backdropPool;
    QString m_backdropSourceKey;
    QSize m_backdropForSize;
    QGraphicsOpacityEffect *m_pageFade = nullptr;
    QPropertyAnimation *m_pageFadeAnimation = nullptr;
    QSystemTrayIcon *m_tray = nullptr;
    moodify::MediaControls *m_mediaControls = nullptr;
    moodify::WindowsToastNotifier *m_toastNotifier = nullptr;


    QPixmap m_backdropOld;
    QString m_backdropAppliedKey;
    QString m_themeAppliedKey;
    QVariantAnimation *m_backdropFade = nullptr;
    qreal m_backdropFadeProgress = 1.0;
    bool m_minimizedToTray = false;
    bool m_djGreeted = false;
    bool m_djSessionActive = false;
    QVector<moodify::DjSet> m_djSets;
    int m_djSetIndex = -1;
    QSet<QString> m_djUsedKeys;
    moodify::PersonalizationInputs m_djInputs;
    QHash<QString, int> m_djThemeSkips;
    quint64 m_djDuckGeneration = 0; // stale duck-restore timers no-op
    bool m_djShuffleWasOn = false; // shuffle paused for the session, restored on stop
    int m_djApiGeneration = 0; // stale Deezer/iTunes replies are dropped
    bool m_djApiInFlight = false;
    quint64 m_djAiRequestId = 0;
    bool m_djAiRequestInFlight = false;
    int m_djAiGeneration = 0;
    int m_djAiPending = 0; // iTunes resolutions outstanding
    QVector<Track> m_djAiResolved; // validated AI picks awaiting set assembly
    // Cloud AI (Groq) DJ lines: one batched request per queue, cached by
    // track key; template djLineFor() remains the per-track fallback.
    QHash<QString, QString> m_aiDjLines;
    QSet<QString> m_aiDjRequestedKeys;
    quint64 m_aiDjRequestId = 0;
    bool m_aiDjRequestInFlight = false;
    bool m_resizeCursorActive = false;
    Qt::CursorShape m_resizeCursorShape = Qt::ArrowCursor;
    // Resize-drag smoothness: while dragging, expensive per-frame work
    // (player-bar shadow, smooth backdrop scaling, window mask) is paused
    // and restored by m_resizeSettleTimer once the drag settles.
    QTimer *m_resizeSettleTimer = nullptr;
    bool m_resizing = false;
    bool m_nativeCornersTried = false;
    bool m_nativeCornersOk = false;
    bool m_nativeRounded = false;
    QSize m_lastMaskSize;
};
