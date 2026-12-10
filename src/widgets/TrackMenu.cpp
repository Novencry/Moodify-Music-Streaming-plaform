#include "TrackMenu.h"

#include "Backend.h"
#include "LocalLibrary.h"
#include "ModalDialog.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SpotifyDownloader.h"
#include "SpotifyTrackResolver.h"
#include "Theme.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileInfo>
#include <QMenu>
#include <QPointer>
#include <QRegularExpression>
#include <QUrl>


using namespace moodify;
namespace TrackMenus {

namespace {

// Forgets the cached YouTube match for a Spotify track and never picks that
// video for it again. Queue entries (and the playing track) carry the file
// the old match produced in localFile; those are cleared so the next load
// resolves again, and the playing track is restarted.
void rematchSpotifyTrack(const Track &track)
{
    SpotifyTrackResolver::rejectMatch(track.id);

    auto *player = PlayerController::instance();
    auto isTarget = [&track](const Track &t) {
        return t.source == TrackSource::Spotify && t.id == track.id;
    };

    QVector<Track> queue = player->queue();
    bool queueChanged = false;
    for (Track &queued : queue) {
        if (isTarget(queued) && !queued.localFile.isEmpty()) {
            queued.localFile.clear();
            queueChanged = true;
        }
    }

    if (player->hasTrack() && isTarget(player->currentTrack())) {
        Track current = player->currentTrack();
        current.localFile.clear();
        emit player->statusChanged(QStringLiteral("Finding another match..."));
        player->playTrack(current, queue);
        return;
    }

    if (queueChanged)
        player->setQueue(queue);
    emit player->statusChanged(QStringLiteral("Another match will be used next time"));
}

}

void show(QWidget *parent, const Track &track, const QPoint &globalPosition, int queueIndex,
          int localPlaylistId)
{
    auto *menu = new QMenu(parent);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    if (queueIndex >= 0) {
        QAction *removeAction = menu->addAction(
            Theme::icon(QStringLiteral("close"), Theme::muted(), 16),
            QStringLiteral("Remove from queue"));
        QObject::connect(removeAction, &QAction::triggered, menu, [queueIndex] {
            PlayerController::instance()->removeFromQueue(queueIndex);
        });
        menu->addSeparator();
    }

    QAction *queueAction = menu->addAction(Theme::icon(QStringLiteral("queue"), Theme::muted(), 16),
                                          QStringLiteral("Add to queue"));
    QObject::connect(queueAction, &QAction::triggered, menu, [track] {
        PlayerController::instance()->addToQueue(track);
    });

    if (localPlaylistId >= 0) {
        QAction *removeAction = menu->addAction(QStringLiteral("Remove from playlist"));
        QObject::connect(removeAction, &QAction::triggered, menu,
                         [localPlaylistId, track] {
                             if (LocalLibrary::instance()->removeTrack(localPlaylistId, track))
                                 emit PlayerController::instance()->statusChanged(
                                     QStringLiteral("Removed from playlist"));
                         });
        menu->addSeparator();
    }

    QMenu *playlists = menu->addMenu(QStringLiteral("Add to playlist"));
    playlists->setIcon(Theme::icon(QStringLiteral("plus"), Theme::muted(), 16));
    // Local database playlists (created in Your Library). Filled when the
    // submenu opens, so the list is current and playlists that already hold
    // the track (the open one included) are not offered.
    QObject::connect(playlists, &QMenu::aboutToShow, playlists,
                     [playlists, track, localPlaylistId, guarded = QPointer<QWidget>(parent)] {
        playlists->clear();
        const QVector<LocalPlaylist> localPlaylists = LocalLibrary::instance()->playlists();
        int offered = 0;
        for (const LocalPlaylist &playlist : localPlaylists) {
            if (playlist.id == localPlaylistId
                || (playlist.trackCount > 0
                    && LocalLibrary::instance()->tracks(playlist.id).contains(track)))
                continue;
            ++offered;
            QAction *action = playlists->addAction(playlist.name);
            QObject::connect(action, &QAction::triggered, playlists,
                             [playlistId = playlist.id, name = playlist.name, track] {
                                 const bool added =
                                     LocalLibrary::instance()->addTrack(playlistId, track);
                                 emit PlayerController::instance()->statusChanged(
                                     added ? QStringLiteral("Added to %1").arg(name)
                                           : QStringLiteral("Already in %1").arg(name));
                             });
        }
        if (offered == 0) {
            QAction *noneAction = playlists->addAction(
                localPlaylists.isEmpty() ? QStringLiteral("No playlists yet")
                                         : QStringLiteral("Already in every playlist"));
            noneAction->setEnabled(false);
        }
        playlists->addSeparator();
        QAction *newPlaylistAction = playlists->addAction(QStringLiteral("New playlist…"));
        QObject::connect(newPlaylistAction, &QAction::triggered, playlists,
                         [guarded, track] {
                             bool ok = false;
                             const QString name = ModalDialog::getText(
                                 guarded.data(), QStringLiteral("New playlist"),
                                 QStringLiteral("Playlist name"), QStringLiteral("My Playlist"),
                                 QStringLiteral("Create"), &ok)
                                                    .trimmed();
                             if (!ok || name.isEmpty())
                                 return;
                             const int id = LocalLibrary::instance()->createPlaylist(name);
                             if (id > 0) {
                                 LocalLibrary::instance()->addTrack(id, track);
                                 emit PlayerController::instance()->statusChanged(
                                     QStringLiteral("Added to %1").arg(name));
                             }
                         });
        playlists->addSeparator();
        QAction *likedAction = playlists->addAction(QStringLiteral("Liked Songs"));
        QObject::connect(likedAction, &QAction::triggered, playlists, [track] {
            PlayerController::instance()->toggleLike(track);
        });
    });

    const bool liked = PlayerController::instance()->isLiked(track);
    QAction *saveAction = menu->addAction(
        Theme::icon(liked ? QStringLiteral("heart-filled") : QStringLiteral("heart"),
                    liked ? Theme::green() : Theme::muted(), 16),
        liked ? QStringLiteral("Remove from Liked Songs") : QStringLiteral("Save to Liked Songs"));
    QObject::connect(saveAction, &QAction::triggered, menu, [track] {
        PlayerController::instance()->toggleLike(track);
    });

    menu->addSeparator();
    QAction *artistAction = menu->addAction(QStringLiteral("Go to artist"));
    QObject::connect(artistAction, &QAction::triggered, menu, [track] {
        Navigation::instance()->openArtistRequested(track.artist);
    });
    QAction *albumAction = menu->addAction(QStringLiteral("Go to album"));
    QObject::connect(albumAction, &QAction::triggered, menu, [track] {
        Navigation::instance()->openAlbumRequested(track.album);
    });

    menu->addSeparator();
    const QString link = shareUrl(track);
    QAction *copyAction = menu->addAction(QStringLiteral("Copy link"));
    copyAction->setEnabled(!link.isEmpty());
    QObject::connect(copyAction, &QAction::triggered, menu, [link] {
        QApplication::clipboard()->setText(link);
        emit PlayerController::instance()->statusChanged(QStringLiteral("Link copied"));
    });

    if (track.source == TrackSource::Spotify && SpotifyTrackResolver::isTrackId(track.id)) {
        QAction *rematchAction = menu->addAction(QStringLiteral("Wrong song? Find another match"));
        QObject::connect(rematchAction, &QAction::triggered, menu, [track] {
            rematchSpotifyTrack(track);
        });
    }

    if (track.source == TrackSource::Spotify || track.source == TrackSource::YouTube) {
        menu->addSeparator();
        auto *downloader = moodify::Backend::instance()->downloader();
        const QString expected = moodify::SpotifyDownloader::outputPath(
            moodify::SpotifyDownloader::targetDir(), track);
        const bool alreadyOnDisk = QFileInfo::exists(expected);
        QAction *downloadAction = menu->addAction(
            Theme::icon(QStringLiteral("download"), Theme::muted(), 16),
            alreadyOnDisk ? QStringLiteral("Show downloaded mp3")
                          : QStringLiteral("Download as mp3"));
        QObject::connect(downloadAction, &QAction::triggered, menu, [track, expected, downloader] {
            if (QFileInfo::exists(expected)) {
                QDesktopServices::openUrl(
                    QUrl::fromLocalFile(QFileInfo(expected).absolutePath()));
                return;
            }
            downloader->enqueue(track);
            emit PlayerController::instance()->statusChanged(
                QStringLiteral("Downloading \"%1\"…").arg(track.title));
        });
    }

    menu->popup(globalPosition);
}

QString spotifyUrl(const QString &kind, const QString &id)
{
    static const QRegularExpression spotifyId(QStringLiteral("^[0-9A-Za-z]{22}$"));
    if (!spotifyId.match(id).hasMatch())
        return {};
    return QStringLiteral("https://open.spotify.com/%1/%2").arg(kind, id);
}

QString shareUrl(const Track &track)
{
    if (track.source == TrackSource::Spotify)
        return spotifyUrl(QStringLiteral("track"), track.id);
    static const QRegularExpression youtubeId(QStringLiteral("^[0-9A-Za-z_-]{11}$"));
    if (track.source == TrackSource::YouTube && youtubeId.match(track.id).hasMatch())
        return QStringLiteral("https://www.youtube.com/watch?v=%1").arg(track.id);
    return {};
}

}
