#include "LibrarySidebar.h"
#include "AppContext.h"
#include "LibrarySidebar_p.h"

#include "Backend.h"
#include "LocalFileImporter.h"
#include "LocalLibrary.h"
#include "ModalDialog.h"
#include "PlaylistShare.h"
#include "PlayerController.h"
#include "SpotifyClient.h"
#include "Theme.h"

#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QScrollBar>
#include <QSet>
#include <QTimer>

using namespace moodify;
using namespace moodify::detail;
void LibrarySidebar::createLocalPlaylist()
{
    // No name prompt: create with a default (unique) name and open the
    // playlist page, where the title can be renamed inline in the header.
    QString name = QStringLiteral("My Playlist");
    QSet<QString> existing;
    for (const LocalPlaylist &playlist : m_context.localLibrary.playlists())
        existing.insert(playlist.name);
    for (int n = 2; existing.contains(name); ++n)
        name = QStringLiteral("My Playlist %1").arg(n);

    const int id = m_context.localLibrary.createPlaylist(name);
    if (id > 0) {
        emit openLocalPlaylistRequested(id);
    } else {
        ModalDialog::inform(this, QStringLiteral("Create playlist"),
                            QStringLiteral("Could not create the playlist "
                                           "(local database unavailable)."));
    }
}

void LibrarySidebar::createBlendPlaylist()
{
    QVector<Track> pool;
    QSet<QString> seen;
    const auto addToPool = [&pool, &seen](Track track) {
        const QString key = track.title.toLower() + QLatin1Char('|')
            + track.artist.toLower();
        if (seen.contains(key))
            return;
        seen.insert(key);
        ensureDisplayData(track);
        pool.append(track);
    };

    const QVector<Track> history = m_context.playerController.playHistory();
    for (int i = 0; i < 15 && pool.size() < 25; ++i) {
        if (i < history.size())
            addToPool(history.at(i));
        if (i < m_chartTracks.size() && pool.size() < 25) {
            const moodify::ChartTrack &chart = m_chartTracks.at(i);
            Track track;
            track.title = chart.title;
            track.artist = chart.artist;
            track.artworkUrl = chart.artworkUrl;
            track.coverKey = QStringLiteral("chart:#%1  %2%3")
                                 .arg(chart.rank)
                                 .arg(chart.title,
                                      chart.artist.isEmpty()
                                          ? QString()
                                          : QStringLiteral(" - ") + chart.artist);
            addToPool(track);
        }
    }

    if (pool.isEmpty()) {
        ModalDialog::inform(
            this, QStringLiteral("Blend"),
            QStringLiteral("Play some songs first — your blend needs listening "
                           "history or chart data."));
        return;
    }

    const int id = m_context.localLibrary.createPlaylist(QStringLiteral("Blend"));
    if (id < 0) {
        ModalDialog::inform(this, QStringLiteral("Blend"),
                            QStringLiteral("Could not create the playlist "
                                           "(local database unavailable)."));
        return;
    }
    for (const Track &track : pool)
        m_context.localLibrary.addTrack(id, track);
    emit openLocalPlaylistRequested(id);
}

void LibrarySidebar::importM3uPlaylist()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Import playlist"), QString(),
        QStringLiteral("M3U playlists (*.m3u *.m3u8)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        ModalDialog::inform(this, QStringLiteral("Import playlist"),
                            QStringLiteral("Could not read that file."));
        return;
    }
    const QVector<Track> tracks = LocalFileImporter::parsePlaylist(
        QString::fromUtf8(file.readAll()), QFileInfo(path).absolutePath());
    if (tracks.isEmpty()) {
        ModalDialog::inform(this, QStringLiteral("Import playlist"),
                            QStringLiteral("No tracks found in that file."));
        return;
    }
    const QString name = QFileInfo(path).completeBaseName();
    LocalLibrary *library = &m_context.localLibrary;
    const int playlistId = library->createPlaylist(name.isEmpty() ? QStringLiteral("Imported") : name);
    if (playlistId < 0)
        return;
    int added = 0;
    for (const Track &track : tracks) {
        if (library->addTrack(playlistId, track))
            ++added;
    }
    ModalDialog::inform(this, QStringLiteral("Playlist imported"),
                        QStringLiteral("%1 songs imported into “%2”.")
                            .arg(added)
                            .arg(name.isEmpty() ? QStringLiteral("Imported") : name));
    emit openLocalPlaylistRequested(playlistId);
}

void LibrarySidebar::exportM3uPlaylist(int playlistId)
{
    LocalLibrary *library = &m_context.localLibrary;
    QString name;
    for (const LocalPlaylist &playlist : library->playlists()) {
        if (playlist.id == playlistId) {
            name = playlist.name;
            break;
        }
    }
    const QVector<Track> tracks = library->tracks(playlistId);
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export playlist as .m3u"),
        name.isEmpty() ? QStringLiteral("playlist.m3u") : name + QStringLiteral(".m3u"),
        QStringLiteral("M3U playlists (*.m3u)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        ModalDialog::inform(this, QStringLiteral("Export playlist"),
                            QStringLiteral("Could not write that file."));
        return;
    }
    file.write(LocalFileImporter::exportPlaylist(tracks, name).toUtf8());
    file.close();
}

void LibrarySidebar::createFolder()
{
    // No name prompt (same flow as playlists): create with a default
    // unique name, then rename it inline in the sidebar row.
    QString name = QStringLiteral("New Folder");
    QSet<QString> existing;
    for (const LocalFolder &folder : m_context.localLibrary.folders())
        existing.insert(folder.name);
    for (int n = 2; existing.contains(name); ++n)
        name = QStringLiteral("New Folder %1").arg(n);

    const int id = m_context.localLibrary.createFolder(name);
    if (id > 0) {
        m_expandedFolders.insert(id);
        // createFolder() emitted libraryChanged synchronously, so the
        // list is already rebuilt. Defer the editor by a beat: the create
        // popover (WA_DeleteOnClose) is still being torn down right now,
        // and its deletion would steal focus back from a just-created
        // editor, instantly committing it with the default name.
        QTimer::singleShot(60, this, [this, id] { startFolderRename(id); });
    }
}

void LibrarySidebar::startFolderRename(int folderId)
{
    if (!m_list || m_folderEditor)
        return;

    QListWidgetItem *target = nullptr;
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem *item = m_list->item(i);
        if (item->data(KindRole).toString() == QLatin1String("local-folder")
            && item->data(FolderIdRole).toInt() == folderId) {
            target = item;
            break;
        }
    }
    if (!target)
        return;

    m_list->scrollToItem(target);
    const QRect rect = m_list->visualItemRect(target);
    if (rect.isEmpty())
        return;

    // Overlay editor aligned with the title text of the row (the row
    // paints: pill inset 6 + cover 36 + folder indent 18 + gap 12).
    auto *editor = new QLineEdit(m_list->viewport());
    editor->setObjectName(QStringLiteral("FolderRenameEditor"));
    editor->setFont(Theme::font(13, QFont::DemiBold));
    editor->setStyleSheet(QStringLiteral(
        "QLineEdit { background: rgba(255, 255, 255, 190);"
        " border: 1px solid rgba(0, 0, 0, 45); border-radius: 8px;"
        " color: #1D1D1F; padding: 2px 8px; }"));
    editor->setAccessibleName(QStringLiteral("Folder name"));
    editor->setGeometry(rect.x() + 74, rect.y() + 10,
                        qMax(120, rect.width() - 92), rect.height() - 20);
    editor->setText(target->data(TitleRole).toString());
    m_folderEditor = editor;
    editor->show();
    editor->setFocus();
    editor->selectAll();

    connect(editor, &QLineEdit::editingFinished, this, [this, editor, folderId] {
        const QString name = editor->text().trimmed();
        editor->deleteLater();
        // Esc clears the text in QLineEdit, and empty names are invalid:
        // both simply cancel (the row keeps its current name on rebuild).
        if (!name.isEmpty())
            m_context.localLibrary.renameFolder(folderId, name);
    });
    // Scrolling the list would strand the overlay: commit via focus-out.
    connect(m_list->verticalScrollBar(), &QScrollBar::valueChanged, editor,
            [editor](int) { editor->clearFocus(); });
}

void LibrarySidebar::finishSpotifyImport()
{
    m_importingSpotify = false;
    unsetCursor();
}

void LibrarySidebar::importSpotifyPlaylist()
{
    if (m_importingSpotify) {
        ModalDialog::inform(this, QStringLiteral("Import from Spotify"),
                            QStringLiteral("A playlist is already being imported."));
        return;
    }

    bool ok = false;
    const QString link = ModalDialog::getText(
                             this, QStringLiteral("Import from Spotify"),
                             QStringLiteral("Paste a Spotify playlist link"), QString(),
                             QStringLiteral("Import"), &ok)
                             .trimmed();
    if (!ok || link.isEmpty())
        return;

    QString playlistId;
    switch (parseSpotifyLink(link, &playlistId)) {
    case SpotifyLinkKind::Playlist:
        break;
    case SpotifyLinkKind::Album:
        ModalDialog::inform(this, QStringLiteral("Import from Spotify"),
                            QStringLiteral("Albums can't be imported yet. Paste a playlist link."));
        return;
    case SpotifyLinkKind::Invalid:
        ModalDialog::inform(this, QStringLiteral("Import from Spotify"),
                            QStringLiteral("That doesn't look like a Spotify playlist link. Use a "
                                           "link like https://open.spotify.com/playlist/... or "
                                           "spotify:playlist:..."));
        return;
    }

    m_importingSpotify = true;
    setCursor(Qt::BusyCursor);
    m_context.backend.spotify()->importPlaylist(playlistId);
}
namespace {

bool applySharedPlaylist(LibrarySidebar *sidebar, moodify::LocalLibrary &library,
                         const moodify::SharedPlaylist &shared)
{
    const QString title = shared.title.isEmpty() ? QStringLiteral("Shared playlist") : shared.title;
    const int playlistId = library.createPlaylist(title);
    if (playlistId < 0)
        return false;
    QVector<Track> tracks;
    for (const moodify::SharedPlaylistTrack &sharedTrack : shared.tracks)
        tracks.append(moodify::trackFromShared(sharedTrack));
    library.addTracks(playlistId, tracks);
    emit sidebar->openLocalPlaylistRequested(playlistId);
    return true;
}

} // namespace

void LibrarySidebar::importSharedPlaylistFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Import shared playlist"), QString(),
        tr("Moodify playlists (*.moodify-playlist.json);;JSON (*.json)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        ModalDialog::inform(this, tr("Import shared playlist"),
                            tr("Could not open %1").arg(path));
        return;
    }
    moodify::SharedPlaylist shared;
    QString error;
    if (!moodify::sharedPlaylistFromJson(file.readAll(), &shared, &error)) {
        ModalDialog::inform(this, tr("Import shared playlist"), error);
        return;
    }
    if (!applySharedPlaylist(this, m_context.localLibrary, shared))
        ModalDialog::inform(this, tr("Import shared playlist"), tr("Could not create the playlist."));
}

void LibrarySidebar::importSharedPlaylistLink()
{
    bool ok = false;
    const QString link = QInputDialog::getText(
        this, tr("Import from share link"), tr("Paste a moodify:// playlist link:"), QLineEdit::Normal,
        QString(), &ok);
    if (!ok || link.trimmed().isEmpty())
        return;
    moodify::SharedPlaylist shared;
    QString error;
    if (!moodify::decodeShareLink(link, &shared, &error)) {
        ModalDialog::inform(this, tr("Import from share link"), error);
        return;
    }
    if (!applySharedPlaylist(this, m_context.localLibrary, shared))
        ModalDialog::inform(this, tr("Import from share link"), tr("Could not create the playlist."));
}

