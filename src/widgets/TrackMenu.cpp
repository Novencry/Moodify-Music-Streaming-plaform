#include "TrackMenu.h"

#include "Navigation.h"
#include "PlayerController.h"
#include "SavedLibrary.h"
#include "Theme.h"

#include <QApplication>
#include <QClipboard>
#include <QMenu>


using namespace moodify;
namespace TrackMenus {

void show(QWidget *parent, const Track &track, const QPoint &globalPosition, int queueIndex)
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

    QMenu *playlists = menu->addMenu(QStringLiteral("Add to playlist"));
    playlists->setIcon(Theme::icon(QStringLiteral("plus"), Theme::muted(), 16));
    // Real user-saved playlists only (the former placeholder sample
    // playlists are gone).
    const QVector<SavedPlaylist> savedPlaylists = SavedLibrary::instance()->playlists();
    if (savedPlaylists.isEmpty()) {
        QAction *noneAction = playlists->addAction(QStringLiteral("No saved playlists"));
        noneAction->setEnabled(false);
    }
    for (const SavedPlaylist &playlist : savedPlaylists) {
        QAction *action = playlists->addAction(playlist.title);
        QObject::connect(action, &QAction::triggered, menu, [title = playlist.title, track] {
            PlayerController::instance()->addToPlaylist(title, track);
            emit PlayerController::instance()->statusChanged(
                QStringLiteral("Added to %1").arg(title));
        });
    }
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
