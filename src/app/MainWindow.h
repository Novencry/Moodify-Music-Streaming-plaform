#pragma once

#include <QMainWindow>
#include <QAbstractNativeEventFilter>
#include <QHash>
#include <QPoint>
#include <QPointer>
#include <QPixmap>
#include <QVector>

#include "Track.h"

class EqualizerDialog;
class HomePage;
class FullscreenPlayer;
class LibrarySidebar;
class LyricsPage;
class NowPlayingPanel;
class PlayerBar;
class PlaylistPage;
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
} // namespace moodify



class MainWindow : public QMainWindow, public QAbstractNativeEventFilter
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    // Parse launch arguments (--join <token> / moodify://join/<token>) and
    // act on them. Called from the constructor with this process's own
    // arguments, and by the single-instance server with a second launch's.
    void handleExternalLaunch(const QStringList &arguments);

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

    void navigateTo(QWidget *page);
    void pruneDynamicPages();
    void goBack();
    void goForward();
    void updateNavButtons();

    void openHome();
    void openPlaylist(int playlistId);
    void openAlbum(const QString &albumTitle);


    void beginAlbumFetch();
    void applyFetchedAlbumTracks(const QString &title, const QString &artist,
                                 const QVector<Track> &tracks);
    void clearPendingAlbum();
    void openArtist(const QString &artistName);
    void openLikedSongs();
    void openLocalPlaylist(int playlistId);
    void openLyrics();
    void closeLyrics();
    void openEqualizer();
    void openProfile();
    void openSettings();
    void setRightPanelVisible(bool visible);
    void toggleFullscreen();
    void restoreSpotifySession();
    void joinListenAlong(const QString &token);



    void refreshRecentlyPlayed();



    bool minimizeToTrayEnabled() const;
    void restoreFromTray();
    void updateBackdrop();



    void regenerateBackdrop();



    Qt::Edges resizeEdgesAt(const QPoint &globalPos) const;


    void updateResizeCursor(Qt::Edges edges);
    void clearResizeCursor();

    TitleBar *m_titleBar = nullptr;
    LibrarySidebar *m_sidebar = nullptr;
    QSplitter *m_splitter = nullptr;
    QStackedWidget *m_stack = nullptr;
    NowPlayingPanel *m_rightPanel = nullptr;
    PlayerBar *m_playerBar = nullptr;
    EqualizerDialog *m_eqDialog = nullptr;
    FullscreenPlayer *m_fullscreenPlayer = nullptr;

    HomePage *m_homePage = nullptr;
    SearchPage *m_searchPage = nullptr;
    SettingsPage *m_settingsPage = nullptr;
    ProfilePage *m_profilePage = nullptr;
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
    QString m_pendingJoinToken;
    moodify::CountryChartsManager *m_countryCharts = nullptr;
    QWidget *m_currentPage = nullptr;
    QHash<QString, QString> m_spotifyPlaylistNames;
    bool m_pendingLikedSongsOpen = false;
    QPixmap m_backdrop;
    QTimer *m_backdropTimer = nullptr;
    quint64 m_backdropGeneration = 0;
    QString m_backdropSourceKey;
    QSize m_backdropForSize;
    QGraphicsOpacityEffect *m_pageFade = nullptr;
    QPropertyAnimation *m_pageFadeAnimation = nullptr;
    QPropertyAnimation *m_pageSlideAnimation = nullptr;
    QPoint m_stackHomePos;
    QSystemTrayIcon *m_tray = nullptr;


    QPixmap m_backdropOld;
    QString m_backdropAppliedKey;
    QVariantAnimation *m_backdropFade = nullptr;
    qreal m_backdropFadeProgress = 1.0;
    bool m_minimizedToTray = false;
    bool m_resizeCursorActive = false;
    Qt::CursorShape m_resizeCursorShape = Qt::ArrowCursor;
};
