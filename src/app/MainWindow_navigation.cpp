#include "MainWindow.h"

#include "AppContext.h"
#include "ArtistPage.h"
#include "Backend.h"
#include "DiscordRemote.h"
#include "DeezerAlbumClient.h"
#include "EqualizerPage.h"
#include "FullscreenPlayer.h"
#include "HomePage.h"
#include "LibrarySidebar.h"
#include "LocalLibrary.h"
#include "LyricsPage.h"
#include "MiniPlayer.h"
#include "NowPlayingSource.h"
#include "ModalDialog.h"
#include "NowPlayingPanel.h"
#include "Player.h"
#include "PlayerBar.h"
#include "PlayerController.h"
#include "PlaylistPage.h"
#include "PodcastsPage.h"
#include "WrappedPage.h"
#include "ProfilePage.h"
#include "SampleData.h"
#include "SearchPage.h"
#include "SettingsPage.h"
#include "SpotifyClient.h"
#include "Theme.h"
#include "TitleBar.h"
#include "TrackRegistry.h"
#include "YouTubeClient.h"

#include <QTimer>
#include <QScrollBar>
#include <QScrollArea>
#include <QColor>
#include <QDebug>
#include <QSet>
#include <QStackedWidget>
#include <QWidget>

using namespace moodify;
void MainWindow::openSpotifyPlaylist(const QString &playlistId)
{
    m_pendingSpotifyPlaylistId = playlistId;
    m_context.backend.spotify()->fetchPlaylistTracks(playlistId);
}

void MainWindow::openYouTubeLiked()
{
    m_pendingYouTubeLikedOpen = true;
    m_context.backend.youtube()->fetchLikedVideos(50);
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
        m_pageFade->setOpacity(0.0);
        m_pageFadeAnimation->setStartValue(0.0);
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
    const PlaylistInfo *playlist = m_context.sampleData.playlistById(playlistId);
    if (!playlist)
        return;
    navigateTo(new PlaylistPage(m_context, *playlist, this));
}

void MainWindow::openAlbum(const QString &albumTitle)
{





    const QVector<Track> tracks = m_context.trackRegistry.tracksByAlbum(albumTitle);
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
        auto *page = new PlaylistPage(m_context, album, this);
        m_pendingAlbumPage = page;
        navigateTo(page);
    }
    beginAlbumFetch();
}

void MainWindow::openDeezerAlbum(const QString &albumTitle, const QString &artist,
                                 const QString &deezerId)
{
    clearPendingAlbum();
    m_pendingAlbumTitle = albumTitle;
    m_pendingAlbumArtist = artist;
    m_pendingAlbumNavigate = true;
    // Stage 1 is the Deezer stage: a failure falls through to the same
    // Spotify / album-client search chain as openAlbum.
    m_pendingAlbumStage = 1;
    m_context.backend.deezerAlbumClient()->fetchAlbumById(deezerId, albumTitle, artist);
}

void MainWindow::beginAlbumFetch()
{
    SpotifyClient *spotify = m_context.backend.spotify();
    if (spotify && spotify->isAuthenticated() && !m_pendingAlbumId.isEmpty()) {
        m_pendingAlbumStage = 0;
        spotify->fetchAlbumTracks(m_pendingAlbumId);
    } else {


        m_pendingAlbumStage = 1;
        m_pendingAlbumId.clear();
        m_context.backend.deezerAlbumClient()->fetchAlbumTracks(m_pendingAlbumTitle,
                                                                   m_pendingAlbumArtist);
    }
}

void MainWindow::applyFetchedAlbumTracks(const QString &title, const QString &artist,
                                         const QVector<Track> &tracks)
{
    if (tracks.isEmpty())
        return;
    m_context.trackRegistry.remember(tracks);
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
        navigateTo(new PlaylistPage(m_context, album, this));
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
    if (const QString name = artistName.simplified(); !name.isEmpty())
        m_homePage->recordPlace({QStringLiteral("artist"), name, name, {}, {}});
    if (const ArtistInfo *artist = m_context.sampleData.artistByName(artistName)) {
        navigateTo(new ArtistPage(m_context, *artist, {}, this));
        return;
    }


    // The page loads its own top tracks, releases and bio (Deezer and
    // Wikipedia); tracks already seen in search only fill it meanwhile.
    const QVector<Track> tracks = m_context.trackRegistry.tracksByArtist(artistName);
    if (artistName.trimmed().isEmpty())
        return;
    ArtistInfo info;
    info.name = artistName;
    info.monthlyListeners = 0;
    info.verified = false;
    const bool colored = !tracks.isEmpty() && tracks.first().color1.isValid();
    info.color1 = colored ? tracks.first().color1 : QColor("#1DB954");
    info.color2 = colored ? tracks.first().color2 : QColor("#14532D");
    navigateTo(new ArtistPage(m_context, info, tracks, this));
}

void MainWindow::openLocalPlaylist(int playlistId)
{
    const QVector<LocalPlaylist> playlists = m_context.localLibrary.playlists();
    const LocalPlaylist *found = nullptr;
    for (const LocalPlaylist &playlist : playlists) {
        if (playlist.id == playlistId) {
            found = &playlist;
            break;
        }
    }
    if (!found)
        return;
    m_homePage->recordPlace({QStringLiteral("local"), QString::number(playlistId), found->name, {}, {}});

    PlaylistInfo info;
    info.id = playlistId;
    info.title = found->name;
    info.creator = QStringLiteral("You");
    const uint seed = uint(qHash(found->name));
    info.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
    info.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
    info.tracks = m_context.localLibrary.tracks(playlistId);
    if (!info.tracks.isEmpty() && info.tracks.first().color1.isValid()) {
        info.color1 = info.tracks.first().color1;
        info.color2 = info.tracks.first().color2;
    }

    auto *page = new PlaylistPage(m_context, info, this);
    page->setLocalPlaylistId(playlistId);
    page->setEmptyText(tr("This playlist is empty. Right-click any song and choose Add to playlist."));
    connect(&m_context.localLibrary, &LocalLibrary::libraryChanged, page,
            [page, playlistId, &library = m_context.localLibrary] {
                page->setTracks(library.tracks(playlistId));
            });
    navigateTo(page);
}

void MainWindow::openLikedSongs()
{
    // Local likes only: the tracks persisted in LocalLibrary on this
    // device (heart button / "Save to Liked Songs"), as full Track
    // records so YouTube/local likes show too, not just catalog
    // matches. No demo/placeholder liked songs are substituted when the
    // list is empty. Spotify saved tracks live in their own playlist
    // (openSpotifyLikedSongs); routing this entry to Spotify whenever
    // authenticated is what made local likes appear to disappear.
    PlaylistInfo liked;
    liked.title = tr("Liked Songs");
    m_homePage->recordPlace({QStringLiteral("liked"), {}, liked.title, QStringLiteral("Liked Songs"), {}});
    liked.description = tr("Songs you've liked on this device.");
    liked.creator = tr("You");
    liked.isPublic = false;
    liked.tracks = m_context.localLibrary.likedTracks();
    liked.color1 = !liked.tracks.isEmpty() && liked.tracks.first().color1.isValid()
                       ? liked.tracks.first().color1
                       : Theme::accent();
    liked.color2 = !liked.tracks.isEmpty() && liked.tracks.first().color2.isValid()
                       ? liked.tracks.first().color2
                       : Theme::accent().darker(150);
    auto *likedPage = new PlaylistPage(m_context, liked, this);
    likedPage->setEmptyText(tr("Songs you like show up here. Click the heart next to any song to add it."));
    navigateTo(likedPage);
}

void MainWindow::openDownloaded()
{
    PlaylistInfo downloaded;
    downloaded.title = tr("Downloaded");
    downloaded.description = tr("Tracks downloaded for offline listening on this device.");
    downloaded.creator = tr("You");
    downloaded.isPublic = false;
    for (const moodify::DownloadRecord &record : m_context.localLibrary.downloads()) {
        Track track = record.track;
        // A record whose cache file was pruned by the rotation cycle
        // re-resolves on play like any streamed track.
        if (!track.localFile.isEmpty() && !QFile::exists(track.localFile))
            track.localFile.clear();
        downloaded.tracks.append(track);
    }
    downloaded.color1 = !downloaded.tracks.isEmpty() && downloaded.tracks.first().color1.isValid()
                            ? downloaded.tracks.first().color1
                            : Theme::accent();
    downloaded.color2 = !downloaded.tracks.isEmpty() && downloaded.tracks.first().color2.isValid()
                            ? downloaded.tracks.first().color2
                            : Theme::accent().darker(150);
    auto *page = new PlaylistPage(m_context, downloaded, this);
    page->hideSaveButton();
    page->setEmptyText(tr("Downloaded songs show up here. Use Download on a playlist or album to keep it for offline listening."));
    navigateTo(page);
}

void MainWindow::openSpotifyLikedSongs()
{
    // Spotify saved tracks, kept separate from the local Liked Songs
    // above. The sidebar entry only exists while connected; this guard
    // covers stale navigation/card opens after sign-out.
    SpotifyClient *spotify = m_context.backend.spotify();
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
    // During a Discord play the lyrics are the bot's song's.
    if (const Track track = discordPlaying(m_context) ? m_context.backend.discordRemote()->currentTrack() : Track{};
        !track.title.isEmpty())
        lyrics->setTrack(track);
    else if (m_context.playerController.hasTrack())
        lyrics->setTrack(m_context.playerController.currentTrack());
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
    Player *player = m_context.backend.player();
    page->setState(player->eqEnabled(), player->preampDb(), player->eqGains());
    navigateTo(page);
    // The button's checked state means "EQ on", and a click toggles it;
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
    SpotifyClient *spotify = m_context.backend.spotify();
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

void MainWindow::recreateMainWindow()
{
    const bool wasMaximized = isMaximized();
    const bool wasFullScreen = isFullScreen();
    QRect geo = wasMaximized || wasFullScreen ? normalGeometry() : geometry();
    if (!geo.isValid())
        geo = geometry();
    const QString pageClass =
        m_currentPage ? QString::fromLatin1(m_currentPage->metaObject()->className())
                      : QString();

    // Build and show the replacement FIRST (all strings now come from
    // the new translator), then retire this window: with no window
    // visible in between, quit-on-last-window-closed never fires.
    // Playback/queue/stats live in the context singletons, so music
    // keeps playing across the swap.
    auto *fresh = new MainWindow(m_context);
    fresh->setGeometry(geo);
    if (wasFullScreen)
        fresh->showFullScreen();
    else if (wasMaximized)
        fresh->showMaximized();
    else
        fresh->show();

    if (pageClass == QLatin1String("SettingsPage"))
        fresh->openSettings();
    if (auto *from = m_settingsPage ? m_settingsPage->findChild<QScrollArea *>() : nullptr;
        from && fresh->m_settingsPage) {
        // Stay on the row that was just changed.
        const QScrollBar *bar = from->verticalScrollBar();
        const double at = bar->value() / double(qMax(1, bar->maximum()));
        QTimer::singleShot(0, fresh->m_settingsPage, [page = fresh->m_settingsPage, at] {
            QScrollBar *target = page->findChild<QScrollArea *>()->verticalScrollBar();
            target->setValue(qRound(at * target->maximum()));
        });
    }
    else if (pageClass == QLatin1String("ProfilePage"))
        fresh->openProfile();
    else if (pageClass == QLatin1String("PodcastsPage"))
        fresh->navigateTo(fresh->ensurePodcastsPage());
    else if (pageClass == QLatin1String("LyricsPage"))
        fresh->openLyrics();
    else if (pageClass == QLatin1String("WrappedPage"))
        fresh->navigateTo(fresh->ensureWrappedPage());

    hide();
    deleteLater();
}

void MainWindow::toggleFullscreen()
{
    clearResizeCursor();

    if (!m_fullscreenPlayer) {
        m_fullscreenPlayer = new FullscreenPlayer(m_context, this);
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
        // their owner, minimizing Moodify to the tray (hide())
        // would take the mini-player down with it, defeating its
        // purpose. Lifetime is manual (see ~MainWindow).
        m_miniPlayer = new MiniPlayer(m_context);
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
