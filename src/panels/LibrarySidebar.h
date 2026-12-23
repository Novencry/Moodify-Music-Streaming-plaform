#pragma once

#include "Backend.h"
#include "CountryChartsManager.h"
#include "LibraryOrder.h"
#include "SavedLibrary.h"

#include <QColor>
#include <QElapsedTimer>
#include <QFrame>
#include <QPointer>
#include <QSet>
#include <QVector>


class QComboBox;
class QContextMenuEvent;
class QGridLayout;
class QLineEdit;
class QListWidget;
class QPushButton;
class QResizeEvent;
class QWidget;
namespace moodify {
struct AppContext;
}



class LibrarySidebar : public QFrame
{
    Q_OBJECT
public:
    static constexpr int kMinWidth = 220;

    explicit LibrarySidebar(moodify::AppContext &context, QWidget *parent = nullptr);

    bool isCollapsed() const { return m_collapsed; }
    void setCollapsed(bool collapsed);


    void setSpotifyLibrary(const QVector<moodify::RemotePlaylist> &playlists);
    // Re-queries the local library entries (also refreshes the
    // Downloaded item's count/offline indicator).
    void refreshLibraryItems();

    // Latest country chart (for Blend generation in the create menu).
    void setChartTracks(const QList<moodify::ChartTrack> &tracks);

    void setYouTubeLikedAvailable(bool available);
    // Pinned "Spotify Liked Songs" entry, shown only while a Spotify
    // account is connected (mirrors setYouTubeLikedAvailable).
    void setSpotifyLikedAvailable(bool available);
    void setSavedAlbums(const QVector<moodify::SavedAlbum> &albums);
    void setSavedArtists(const QStringList &artists);
    void setSavedPlaylists(const QVector<moodify::SavedPlaylist> &playlists);

signals:
    void openPlaylistRequested(int playlistId);
    void openArtistRequested(int artistId);
    void openAlbumRequested(int albumId);
    void openLikedSongsRequested();
    void openDownloadedRequested();
    void playDjMixRequested();
    void openPodcastsRequested();
    void openSpotifyLikedSongsRequested();
    void openSpotifyPlaylistRequested(const QString &playlistId);
    void openLocalPlaylistRequested(int playlistId);
    void openYouTubeLikedRequested();
    void openSavedAlbumRequested(const QString &title);
    void openSavedArtistRequested(const QString &name);
    void openSavedPlaylistRequested(const QString &kind, const QString &id, const QString &title);

private:
    struct ItemData {
        QString title;
        QString subtitle;
        QString coverKey;
        QColor color1;
        QColor color2;
        QString kind;
        int id = -1;
        bool pinned = false;
        bool circular = false;
        QString remoteId;
        int folderId = 0; // parent local folder for local-playlist items
        bool isEmpty = false; // Downloaded or Podcasts without any content

        // Names the entry across restarts (LibraryOrder).
        QString key() const;
        // Shown under its folder; a pinned playlist is lifted out of it.
        bool isInFolder() const;
    };

    void populateItems();
    void reloadLocalPlaylists();
    void createLocalPlaylist();
    void createBlendPlaylist();
    void importSpotifyPlaylist();
    void finishSpotifyImport();
    void createFolder();
    void importM3uPlaylist();
    void importSharedPlaylistFile();
    void importSharedPlaylistLink();
    void exportM3uPlaylist(int playlistId);
    void startFolderRename(int folderId);
    void showCreateMenu(QWidget *anchor);
    void removeSavedItemsOfKind(const QString &kind);
    enum SortMode { RecentsSort, RecentlyAddedSort, AlphabeticalSort, CustomSort };
    void rebuildList();
    void rebuildListInPlace(); // keeps the scroll position
    // m_items with the user's pins applied.
    QVector<ItemData> pinnedItems() const;
    // Sorted by the chosen mode: pinned first, folder contents after their folder.
    QVector<ItemData> arranged(const QVector<ItemData> &items) const;
    void onRowMoved(int row);
    void applyFilterState();
    void relayoutChips();
    QString activeKindFilter() const;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

    moodify::AppContext &m_context;
    QWidget *m_content = nullptr;
    QWidget *m_rail = nullptr;
    QListWidget *m_list = nullptr;
    QLineEdit *m_search = nullptr;
    QComboBox *m_sort = nullptr;
    QPushButton *m_playlistsChip = nullptr;
    QPushButton *m_artistsChip = nullptr;
    QPushButton *m_albumsChip = nullptr;
    QPushButton *m_podcastsChip = nullptr;
    QGridLayout *m_chipsLayout = nullptr;
    QVector<QPushButton *> m_chips;
    int m_chipsColumns = 0;

    QVector<ItemData> m_items;
    moodify::LibraryOrder m_order;
    QElapsedTimer m_djMixClock;
    bool m_collapsed = false;
    bool m_youtubeAvailable = false;
    bool m_spotifyLikedAvailable = false;
    QVector<moodify::SavedAlbum> m_savedAlbums;
    QStringList m_savedArtists;
    QVector<moodify::SavedPlaylist> m_savedPlaylists;
    QList<moodify::ChartTrack> m_chartTracks;
    QSet<int> m_expandedFolders;
    bool m_importingSpotify = false;
    QPointer<QLineEdit> m_folderEditor;
    // Create-menu dropdown state (toggle behavior, see showCreateMenu()).
    QPointer<QWidget> m_createPopover;
    QWidget *m_createMenuAnchor = nullptr;
    qint64 m_createMenuClosedMs = 0;
};
