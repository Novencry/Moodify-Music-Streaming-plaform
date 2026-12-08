#include "TrackMenu.h"

#include "LocalLibrary.h"
#include "ModalDialog.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "Theme.h"

#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QPointer>


using namespace moodify;
namespace TrackMenus {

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
    // Local database playlists (created in Your Library).
    const QVector<LocalPlaylist> localPlaylists = LocalLibrary::instance()->playlists();
    if (localPlaylists.isEmpty()) {
        QAction *noneAction = playlists->addAction(QStringLiteral("No playlists yet"));
        noneAction->setEnabled(false);
    }
    for (const LocalPlaylist &playlist : localPlaylists) {
        QAction *action = playlists->addAction(playlist.name);
        QObject::connect(action, &QAction::triggered, menu,
                         [playlistId = playlist.id, name = playlist.name, track] {
                             const bool added =
                                 LocalLibrary::instance()->addTrack(playlistId, track);
                             emit PlayerController::instance()->statusChanged(
                                 added ? QStringLiteral("Added to %1").arg(name)
                                       : QStringLiteral("Already in %1").arg(name));
                         });
    }
    playlists->addSeparator();
    QAction *newPlaylistAction = playlists->addAction(QStringLiteral("New playlist…"));
    QObject::connect(newPlaylistAction, &QAction::triggered, menu,
                     [guarded = QPointer<QWidget>(parent), track] {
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
    QObject::connect(likedAction, &QAction::triggered, menu, [track] {
        PlayerController::instance()->toggleLike(track);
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
    QAction *copyAction = menu->addAction(QStringLiteral("Copy link"));
    QObject::connect(copyAction, &QAction::triggered, menu, [track] {
        QApplication::clipboard()->setText(QStringLiteral("spotify:track:%1:%2")
                                              .arg(track.artist, track.title));
    });

    menu->popup(globalPosition);
}

}
