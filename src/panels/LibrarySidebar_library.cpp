#include "LibrarySidebar.h"
#include "AppContext.h"
#include "LibrarySidebar_p.h"

#include "ArtworkCache.h"
#include "LocalLibrary.h"

#include <QColor>
#include <QSettings>
#include <QSplitter>

#include <utility>

using namespace moodify;
using namespace moodify::detail;
void LibrarySidebar::reloadLocalPlaylists()
{
    removeSavedItemsOfKind(QStringLiteral("local-playlist"));
    removeSavedItemsOfKind(QStringLiteral("local-folder"));

    const QVector<LocalPlaylist> playlists = m_context.localLibrary.playlists();
    const auto appendPlaylist = [this](const LocalPlaylist &playlist) {
        const uint seed = uint(qHash(playlist.name));
        ItemData item;
        item.title = playlist.name;
        item.subtitle = playlist.trackCount > 0
            ? QStringLiteral("Playlist • %1 songs").arg(playlist.trackCount)
            : QStringLiteral("Playlist");
        item.coverKey = !playlist.coverUrl.isEmpty()
            ? playlist.coverUrl
            : playlist.firstCoverKey.isEmpty() ? playlist.name : playlist.firstCoverKey;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("local-playlist");
        item.remoteId = QString::number(playlist.id);
        item.folderId = playlist.folderId;
        m_items.append(item);
        const QString artworkUrl = !playlist.coverUrl.isEmpty() ? playlist.coverUrl
                                                                : playlist.firstArtworkUrl;
        if (!artworkUrl.isEmpty())
            m_context.artworkCache.requestArtwork(item.coverKey, artworkUrl);
    };

    // Folders first (each followed by its playlists), then unfiled ones.
    for (const LocalFolder &folder : m_context.localLibrary.folders()) {
        const uint seed = uint(qHash(folder.name));
        ItemData folderItem;
        folderItem.title = folder.name;
        folderItem.subtitle = folder.playlistCount == 1
            ? QStringLiteral("Folder • 1 playlist")
            : QStringLiteral("Folder • %1 playlists").arg(folder.playlistCount);
        folderItem.coverKey = folder.name;
        folderItem.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        folderItem.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        folderItem.kind = QStringLiteral("local-folder");
        folderItem.remoteId = QString::number(folder.id);
        folderItem.folderId = folder.id;
        m_items.append(folderItem);

        for (const LocalPlaylist &playlist : playlists) {
            if (playlist.folderId == folder.id)
                appendPlaylist(playlist);
        }
    }
    for (const LocalPlaylist &playlist : playlists) {
        if (playlist.folderId == 0)
            appendPlaylist(playlist);
    }

    // Refreshed here because downloads and subscriptions change through
    // LocalLibrary (which emits libraryChanged) and settings changes call
    // refreshLibraryItems().
    removeSavedItemsOfKind(QStringLiteral("downloaded"));
    removeSavedItemsOfKind(QStringLiteral("podcasts"));
    ItemData downloaded;
    downloaded.title = QStringLiteral("Downloaded");
    const int downloadedCount = m_context.localLibrary.downloads().size();
    downloaded.subtitle = tr("%n downloaded track(s)", nullptr, downloadedCount);
    if (QSettings().value(QStringLiteral("moodify/offlineOnly"), false).toBool())
        downloaded.subtitle += QStringLiteral(" • Offline only");
    downloaded.coverKey = QStringLiteral("Downloaded");
    downloaded.color1 = QColor("#2563EB");
    downloaded.color2 = QColor("#172554");
    downloaded.kind = QStringLiteral("downloaded");
    downloaded.isEmpty = downloadedCount == 0;
    m_items.append(downloaded);

    ItemData podcasts;
    podcasts.title = QStringLiteral("Podcasts");
    podcasts.subtitle = QStringLiteral("RSS subscriptions");
    podcasts.coverKey = QStringLiteral("Podcasts");
    podcasts.color1 = QColor("#7C3AED");
    podcasts.color2 = QColor("#2E1065");
    podcasts.kind = QStringLiteral("podcasts");
    podcasts.isEmpty = m_context.localLibrary.podcastSubscriptions().isEmpty();
    m_items.append(podcasts);
    rebuildList();
}

void LibrarySidebar::refreshLibraryItems()
{
    reloadLocalPlaylists();
}


void LibrarySidebar::setChartTracks(const QList<moodify::ChartTrack> &tracks)
{
    m_chartTracks = tracks;
}

void LibrarySidebar::removeSavedItemsOfKind(const QString &kind)
{
    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).kind == kind)
            m_items.removeAt(i);
    }
}

void LibrarySidebar::setSavedAlbums(const QVector<moodify::SavedAlbum> &albums)
{
    m_savedAlbums = albums;
    removeSavedItemsOfKind(QStringLiteral("saved-album"));
    for (const moodify::SavedAlbum &album : std::as_const(m_savedAlbums)) {
        const uint seed = uint(qHash(album.title + album.artist));
        ItemData item;
        item.title = album.title;
        item.subtitle = album.artist.isEmpty()
            ? QStringLiteral("Album")
            : QStringLiteral("Album • %1").arg(album.artist);
        item.coverKey = album.title;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("saved-album");
        m_items.append(item);
    }
    rebuildList();
}

void LibrarySidebar::setSavedArtists(const QStringList &artists)
{
    m_savedArtists = artists;
    removeSavedItemsOfKind(QStringLiteral("saved-artist"));
    for (const QString &name : std::as_const(m_savedArtists)) {
        const uint seed = uint(qHash(name));
        ItemData item;
        item.title = name;
        item.subtitle = QStringLiteral("Artist");
        item.coverKey = name;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("saved-artist");
        item.circular = true;
        m_items.append(item);
    }
    rebuildList();
}

void LibrarySidebar::setSavedPlaylists(const QVector<moodify::SavedPlaylist> &playlists)
{
    m_savedPlaylists = playlists;
    removeSavedItemsOfKind(QStringLiteral("saved-playlist"));
    for (const moodify::SavedPlaylist &playlist : std::as_const(m_savedPlaylists)) {
        if (playlist.kind == QLatin1String("youtube") && playlist.id == QLatin1String("liked"))
            continue;
        const uint seed = uint(qHash(playlist.title));
        ItemData item;
        item.title = playlist.title;
        item.subtitle = playlist.kind == QLatin1String("spotify")
            ? QStringLiteral("Playlist • Spotify")
            : playlist.kind == QLatin1String("youtube")
                ? QStringLiteral("Playlist • YouTube")
                : QStringLiteral("Playlist");
        item.coverKey = playlist.title;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("saved-playlist");
        item.remoteId = playlist.kind + QLatin1Char(':') + playlist.id;
        m_items.append(item);
    }
    rebuildList();
}

void LibrarySidebar::setSpotifyLibrary(const QVector<RemotePlaylist> &playlists)
{
    for (int i = m_items.size() - 1; i >= 0; --i) {
        const QString kind = m_items.at(i).kind;
        if (kind == QLatin1String("playlist") || kind == QLatin1String("spotify"))
            m_items.removeAt(i);
    }

    for (const RemotePlaylist &playlist : playlists) {
        const uint seed = uint(qHash(playlist.name));
        ItemData item;
        item.title = playlist.name;
        item.subtitle = playlist.trackCount > 0
            ? QStringLiteral("Playlist • %1 songs").arg(playlist.trackCount)
            : QStringLiteral("Playlist");
        if (!playlist.owner.isEmpty())
            item.subtitle += QStringLiteral(" • ") + playlist.owner;
        item.coverKey = playlist.name;
        item.color1 = QColor::fromHsv(int(seed % 360), 150, 190);
        item.color2 = QColor::fromHsv(int((seed / 7) % 360), 170, 110);
        item.kind = QStringLiteral("spotify");
        item.remoteId = playlist.id;
        m_items.append(item);
        m_context.artworkCache.requestArtwork(playlist.name, playlist.imageUrl);
    }
    rebuildList();
}

void LibrarySidebar::setYouTubeLikedAvailable(bool available)
{
    if (m_youtubeAvailable == available)
        return;
    m_youtubeAvailable = available;

    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).kind == QLatin1String("youtube-liked"))
            m_items.removeAt(i);
    }
    if (available) {
        ItemData item;
        item.title = QStringLiteral("Liked Videos");
        item.subtitle = QStringLiteral("YouTube");
        item.coverKey = QStringLiteral("Liked Videos");
        item.color1 = QColor("#DC2626");
        item.color2 = QColor("#7F1D1D");
        item.kind = QStringLiteral("youtube-liked");
        item.pinned = true;
        m_items.insert(qMin(1, m_items.size()), item);
    }
    rebuildList();
}

void LibrarySidebar::setSpotifyLikedAvailable(bool available)
{
    if (m_spotifyLikedAvailable == available)
        return;
    m_spotifyLikedAvailable = available;

    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).kind == QLatin1String("spotify-liked"))
            m_items.removeAt(i);
    }
    if (available) {
        ItemData item;
        item.title = QStringLiteral("Spotify Liked Songs");
        item.subtitle = QStringLiteral("Spotify");
        item.coverKey = QStringLiteral("Spotify Liked Songs");
        item.color1 = QColor("#1DB954");
        item.color2 = QColor("#121212");
        item.kind = QStringLiteral("spotify-liked");
        item.pinned = true;
        // Right after the local Liked Songs entry (pinned group order:
        // local likes, Spotify likes, then everything else).
        int insertAt = 1;
        for (int i = 0; i < m_items.size(); ++i) {
            if (m_items.at(i).kind == QLatin1String("liked")) {
                insertAt = i + 1;
                break;
            }
        }
        m_items.insert(qMin(insertAt, m_items.size()), item);
    }
    rebuildList();
}

void LibrarySidebar::setCollapsed(bool collapsed)
{
    if (m_collapsed == collapsed)
        return;
    m_collapsed = collapsed;

    m_content->setVisible(!collapsed);
    m_rail->setVisible(collapsed);

    if (collapsed) {
        setMinimumWidth(72);
        setMaximumWidth(72);
    } else {
        setMinimumWidth(kMinWidth);
        setMaximumWidth(420);
    }

    if (auto *splitter = qobject_cast<QSplitter *>(parentWidget())) {
        QList<int> sizes = splitter->sizes();
        if (!sizes.isEmpty()) {
            const int delta = (collapsed ? 72 : 300) - sizes.first();
            sizes[0] = collapsed ? 72 : 300;
            if (sizes.size() > 1)
                sizes[1] = qMax(200, sizes[1] - delta);
            splitter->setSizes(sizes);
        }
    }
}
