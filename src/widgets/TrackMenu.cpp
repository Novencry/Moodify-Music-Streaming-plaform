#include "TrackMenu.h"
#include "AppContext.h"

#include "Backend.h"
#include "DiscordBotClient.h"
#include "DiscordRemote.h"
#include "LocalLibrary.h"
#include "LocalTagDialog.h"
#include "MnemonicText.h"
#include "ModalDialog.h"
#include "TagEditor.h"
#include "Navigation.h"
#include "PlayerController.h"
#include "SpotifyDownloader.h"
#include "SpotifyTrackResolver.h"
#include "Theme.h"

#include <QCoreApplication>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileInfo>
#include <QFile>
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
void rematchSpotifyTrack(moodify::AppContext &context, const Track &track)
{
    SpotifyTrackResolver::rejectMatch(track.id);

    auto *player = &context.playerController;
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
        emit player->noticeShown(QCoreApplication::translate("TrackMenu", "Finding another match..."));
        player->playTrack(current, queue);
        return;
    }

    if (queueChanged)
        player->setQueue(queue);
    emit player->noticeShown(QCoreApplication::translate("TrackMenu", "Another match will be used next time"));
}

// "Play in Discord": the remembered voice channel first, then every voice
// channel the bot can see (fetched when the submenu opens), then controls
// for whatever the bot is playing.
void addDiscordBotMenu(QMenu *menu, DiscordBotClient *bot, const Track &track)
{
    // Always offered while paired: the last known status can be stale (the
    // bot may have started since), and opening the submenu asks the bot for
    // its channels, which shows "Bot offline" there if nothing answers.
    QMenu *discord = menu->addMenu(Theme::icon(QStringLiteral("share"), Theme::muted(), 16),
                                   QCoreApplication::translate("TrackMenu", "Play in a Discord channel"));
    QPointer<DiscordBotClient> client(bot);

    const DiscordBotClient::Target last = bot->lastTarget();
    if (last.isValid()) {
        QAction *again = discord->addAction(
            QCoreApplication::translate("TrackMenu", "Play in %1").arg(last.channelName.isEmpty() ? QCoreApplication::translate("TrackMenu", "last channel")
                                                                        : mnemonicSafe(last.channelName)));
        QObject::connect(again, &QAction::triggered, discord, [client, last, track] {
            if (client)
                client->playIn(last, track);
        });
        discord->addSeparator();
    }

    QAction *loading = discord->addAction(QCoreApplication::translate("TrackMenu", "Loading voice channels..."));
    loading->setEnabled(false);
    QAction *controlsSeparator = discord->addSeparator();
    const auto addControl = [discord, client](const QString &label, void (DiscordBotClient::*command)()) {
        QAction *action = discord->addAction(label);
        QObject::connect(action, &QAction::triggered, discord, [client, command] {
            if (client)
                (client.data()->*command)();
        });
    };
    addControl(QCoreApplication::translate("TrackMenu", "Pause"), &DiscordBotClient::pause);
    addControl(QCoreApplication::translate("TrackMenu", "Resume"), &DiscordBotClient::resume);
    addControl(QCoreApplication::translate("TrackMenu", "Skip"), &DiscordBotClient::skip);
    addControl(QCoreApplication::translate("TrackMenu", "Leave voice channel"), &DiscordBotClient::leave);

    QObject::connect(bot, &DiscordBotClient::guildsReady, discord,
                     [discord, loading, controlsSeparator, client, track](
                         const QVector<DiscordBotClient::Guild> &guilds) {
                         int channels = 0;
                         for (const DiscordBotClient::Guild &guild : guilds) {
                             for (const DiscordBotClient::VoiceChannel &channel : guild.voiceChannels) {
                                 auto *action = new QAction(
                                     mnemonicSafe(QStringLiteral("%1 / %2").arg(guild.name, channel.name)), discord);
                                 const DiscordBotClient::Target target{guild.id, channel.id, channel.name};
                                 QObject::connect(action, &QAction::triggered, discord,
                                                  [client, target, track] {
                                                      if (client)
                                                          client->playIn(target, track);
                                                  });
                                 discord->insertAction(controlsSeparator, action);
                                 ++channels;
                             }
                         }
                         loading->setText(channels == 0
                                              ? QCoreApplication::translate("TrackMenu", "No voice channels in allowed servers")
                                              : QCoreApplication::translate("TrackMenu", "Choose a voice channel:"));
                     });
    QObject::connect(bot, &DiscordBotClient::guildsFailed, discord,
                     [loading, client](const QString &message) {
                         const bool offline = client
                             && client->reachability() == DiscordBotClient::Reachability::Offline;
                         loading->setText(offline ? QCoreApplication::translate("TrackMenu", "Bot offline") : message);
                     });
    QObject::connect(discord, &QMenu::aboutToShow, discord, [client] {
        if (client)
            client->fetchGuilds();
    }, Qt::SingleShotConnection);
}

}

void show(moodify::AppContext &context, QWidget *parent, const Track &track,
          const QPoint &globalPosition, int queueIndex, int localPlaylistId,
          const QVector<Track> &list, int row)
{
    auto *menu = new QMenu(parent);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    if (queueIndex >= 0) {
        QAction *removeAction = menu->addAction(
            Theme::icon(QStringLiteral("close"), Theme::muted(), 16),
            QCoreApplication::translate("TrackMenu", "Remove from queue"));
        QObject::connect(removeAction, &QAction::triggered, menu, [&context, queueIndex] {
            context.playerController.removeFromQueue(queueIndex);
        });
        menu->addSeparator();
    }

    QAction *queueAction = menu->addAction(Theme::icon(QStringLiteral("queue"), Theme::muted(), 16),
                                          QCoreApplication::translate("TrackMenu", "Add to queue"));
    QObject::connect(queueAction, &QAction::triggered, menu, [&context, track] {
        context.playerController.addToQueue(track);
    });

    QAction *playNextAction = menu->addAction(
        Theme::icon(QStringLiteral("next"), Theme::muted(), 16), QCoreApplication::translate("TrackMenu", "Play next"));
    QObject::connect(playNextAction, &QAction::triggered, menu, [&context, track] {
        context.playerController.playNext(track);
    });

    QAction *radioAction = menu->addAction(
        Theme::icon(QStringLiteral("radio"), Theme::muted(), 16), QCoreApplication::translate("TrackMenu", "Start radio"));
    QObject::connect(radioAction, &QAction::triggered, menu, [&context, track] {
        context.playerController.startRadio(track);
    });

    // Joins the voice channel you are in (the bot starts if needed).
    if (DiscordRemote *remote = context.backend.discordRemote(); remote && DiscordRemote::isAvailable()) {
        QAction *playInDiscord = menu->addAction(Theme::icon(QStringLiteral("share"), Theme::muted(), 16),
                                                 QCoreApplication::translate("TrackMenu", "Play in Discord"));
        QObject::connect(playInDiscord, &QAction::triggered, menu, [&context, remote, track, list, row] {
            remote->playFrom(track, list, context.playerController.shuffleEnabled(), row);
        });
    }
    // Picking a specific channel stays available once paired.
    if (DiscordBotClient *bot = context.backend.discordBot(); bot && bot->isPaired() && DiscordBotClient::isEnabled())
        addDiscordBotMenu(menu, bot, track);

    if (localPlaylistId >= 0) {
        QAction *removeAction = menu->addAction(QCoreApplication::translate("TrackMenu", "Remove from playlist"));
        QObject::connect(removeAction, &QAction::triggered, menu,
                         [&context, localPlaylistId, track] {
                             if (context.localLibrary.removeTrack(localPlaylistId, track))
                                 emit context.playerController.noticeShown(
                                     QCoreApplication::translate("TrackMenu", "Removed from playlist"));
                         });
        menu->addSeparator();
    }

    QMenu *playlists = menu->addMenu(QCoreApplication::translate("TrackMenu", "Add to playlist"));
    playlists->setIcon(Theme::icon(QStringLiteral("plus"), Theme::muted(), 16));
    // Local database playlists (created in Your Library). Filled when the
    // submenu opens, so the list is current and playlists that already hold
    // the track (the open one included) are not offered.
    QObject::connect(playlists, &QMenu::aboutToShow, playlists,
                     [&context, playlists, track, localPlaylistId,
                      guarded = QPointer<QWidget>(parent)] {
        playlists->clear();
        const QVector<LocalPlaylist> localPlaylists = context.localLibrary.playlists();
        int offered = 0;
        for (const LocalPlaylist &playlist : localPlaylists) {
            if (playlist.id == localPlaylistId
                || (playlist.trackCount > 0
                    && context.localLibrary.tracks(playlist.id).contains(track)))
                continue;
            ++offered;
            QAction *action = playlists->addAction(mnemonicSafe(playlist.name));
            QObject::connect(action, &QAction::triggered, playlists,
                             [&context, playlistId = playlist.id, name = playlist.name, track] {
                                 const bool added =
                                     context.localLibrary.addTrack(playlistId, track);
                                 emit context.playerController.noticeShown(
                                     added ? QCoreApplication::translate("TrackMenu", "Added to %1").arg(name)
                                           : QCoreApplication::translate("TrackMenu", "Already in %1").arg(name));
                             });
        }
        if (offered == 0) {
            QAction *noneAction = playlists->addAction(
                localPlaylists.isEmpty() ? QCoreApplication::translate("TrackMenu", "No playlists yet")
                                         : QCoreApplication::translate("TrackMenu", "Already in every playlist"));
            noneAction->setEnabled(false);
        }
        playlists->addSeparator();
        QAction *newPlaylistAction = playlists->addAction(QCoreApplication::translate("TrackMenu", "New playlist…"));
        QObject::connect(newPlaylistAction, &QAction::triggered, playlists,
                         [&context, guarded, track] {
                             bool ok = false;
                             const QString name = ModalDialog::getText(
                                 guarded.data(), QCoreApplication::translate("TrackMenu", "New playlist"),
                                 QCoreApplication::translate("TrackMenu", "Playlist name"), QCoreApplication::translate("TrackMenu", "My Playlist"),
                                 QCoreApplication::translate("TrackMenu", "Create"), &ok)
                                                    .trimmed();
                             if (!ok || name.isEmpty())
                                 return;
                             const int id = context.localLibrary.createPlaylist(name);
                             if (id > 0) {
                                 context.localLibrary.addTrack(id, track);
                                 emit context.playerController.noticeShown(
                                     QCoreApplication::translate("TrackMenu", "Added to %1").arg(name));
                             }
                         });
        playlists->addSeparator();
        QAction *likedAction = playlists->addAction(QCoreApplication::translate("TrackMenu", "Liked Songs"));
        QObject::connect(likedAction, &QAction::triggered, playlists, [&context, track] {
            context.playerController.toggleLike(track);
        });
    });

    const bool liked = context.playerController.isLiked(track);
    QAction *saveAction = menu->addAction(
        Theme::icon(liked ? QStringLiteral("heart-filled") : QStringLiteral("heart"),
                    liked ? Theme::green() : Theme::muted(), 16),
        liked ? QCoreApplication::translate("TrackMenu", "Remove from Liked Songs") : QCoreApplication::translate("TrackMenu", "Save to Liked Songs"));
    QObject::connect(saveAction, &QAction::triggered, menu, [&context, track] {
        context.playerController.toggleLike(track);
    });

    menu->addSeparator();

    const QString key = trackKey(track);
    const QString artistKey = track.artist.simplified().toLower();
    const bool hidden = context.localLibrary.hasTasteFeedback(TasteFeedbackKind::Hide, key);
    QAction *hideAction = menu->addAction(
        Theme::icon(QStringLiteral("close"), Theme::muted(), 16),
        hidden ? QCoreApplication::translate("TrackMenu", "Unhide this song") : QCoreApplication::translate("TrackMenu", "Hide this song"));
    QObject::connect(hideAction, &QAction::triggered, menu, [&context, key, hidden] {
        context.localLibrary.setTasteFeedback(TasteFeedbackKind::Hide, key, !hidden);
        emit context.playerController.noticeShown(
            hidden ? QCoreApplication::translate("TrackMenu", "Song unhidden") : QCoreApplication::translate("TrackMenu", "Song hidden"));
    });

    const bool disliked =
        context.localLibrary.hasTasteFeedback(TasteFeedbackKind::Dislike, key);
    QAction *dislikeAction = menu->addAction(
        Theme::icon(QStringLiteral("ban"), Theme::muted(), 16),
        disliked ? QCoreApplication::translate("TrackMenu", "Undo dislike") : QCoreApplication::translate("TrackMenu", "Dislike"));
    QObject::connect(dislikeAction, &QAction::triggered, menu, [&context, key, disliked] {
        context.localLibrary.setTasteFeedback(TasteFeedbackKind::Dislike, key, !disliked);
        emit context.playerController.noticeShown(
            disliked ? QCoreApplication::translate("TrackMenu", "Dislike removed") : QCoreApplication::translate("TrackMenu", "Got it — less like this"));
    });

    if (!artistKey.isEmpty()) {
        const bool banned = context.localLibrary.hasTasteFeedback(TasteFeedbackKind::BanArtist,
                                                                  artistKey);
        QAction *banAction = menu->addAction(
            banned ? QCoreApplication::translate("TrackMenu", "Allow this artist again")
                   : QCoreApplication::translate("TrackMenu", "Don't play this artist"));
        QObject::connect(banAction, &QAction::triggered, menu,
                         [&context, artistKey, banned, track] {
                             context.localLibrary.setTasteFeedback(TasteFeedbackKind::BanArtist,
                                                                   artistKey, !banned);
                             emit context.playerController.noticeShown(
                                 banned ? QCoreApplication::translate("TrackMenu", "Artist allowed again: %1")
                                              .arg(track.artist)
                                       : QCoreApplication::translate("TrackMenu", "Won't play %1 in radio or mixes")
                                             .arg(track.artist));
                         });
    }

    if (!track.localFile.isEmpty() && QFile::exists(track.localFile)
        && moodify::tagFormatForFile(track.localFile) != moodify::TagFormat::Unsupported) {
        QAction *editTagsAction = menu->addAction(
            Theme::icon(QStringLiteral("edit"), Theme::muted(), 16),
            QCoreApplication::translate("TrackMenu", "Edit tags…"));
        QObject::connect(editTagsAction, &QAction::triggered, menu,
                         [&context, parent, track] {
                             LocalTagDialog dialog(track.localFile, parent);
                             if (dialog.exec() == QDialog::Accepted && dialog.wasSaved()) {
                                 const moodify::AudioTags &tags = dialog.editedTags();
                                 context.localLibrary.updateLocalTrackMetadata(
                                     track.localFile, tags.title, tags.artist, tags.album);
                                 emit context.playerController.noticeShown(
                                     QCoreApplication::translate("TrackMenu", "Tags updated"));
                             }
                         });
    }

    menu->addSeparator();
    QAction *artistAction = menu->addAction(QCoreApplication::translate("TrackMenu", "Go to artist"));
    QObject::connect(artistAction, &QAction::triggered, menu, [&context, track] {
        context.navigation.openArtistRequested(track.artist);
    });
    QAction *albumAction = menu->addAction(QCoreApplication::translate("TrackMenu", "Go to album"));
    QObject::connect(albumAction, &QAction::triggered, menu, [&context, track] {
        context.navigation.openAlbumRequested(track.album);
    });

    menu->addSeparator();
    const QString link = shareUrl(track);
    QAction *copyAction = menu->addAction(QCoreApplication::translate("TrackMenu", "Copy link"));
    copyAction->setEnabled(!link.isEmpty());
    QObject::connect(copyAction, &QAction::triggered, menu, [&context, link] {
        QApplication::clipboard()->setText(link);
        emit context.playerController.noticeShown(QCoreApplication::translate("TrackMenu", "Link copied"));
    });
    // Universal link (song.link/Odesli landing page): one URL that
    // fans out to the recipient's own streaming service. Link-out only —
    // the Odesli public API was retired in 2026 (allowlist-only now),
    // so nothing here calls it.
    QAction *universalAction =
        menu->addAction(QCoreApplication::translate("TrackMenu", "Copy universal link (song.link)"));
    universalAction->setEnabled(!link.isEmpty());
    QObject::connect(universalAction, &QAction::triggered, menu, [&context, link] {
        QApplication::clipboard()->setText(QStringLiteral("https://song.link/%1").arg(link));
        emit context.playerController.noticeShown(QCoreApplication::translate("TrackMenu", "Universal link copied"));
    });

    if (track.source == TrackSource::Spotify && SpotifyTrackResolver::isTrackId(track.id)) {
        QAction *rematchAction = menu->addAction(QCoreApplication::translate("TrackMenu", "Wrong song? Find another match"));
        QObject::connect(rematchAction, &QAction::triggered, menu, [&context, track] {
            rematchSpotifyTrack(context, track);
        });
    }

    if (track.source == TrackSource::Spotify || track.source == TrackSource::YouTube) {
        menu->addSeparator();
        auto *downloader = moodify::Backend::instance()->downloader();
        const QString expected = moodify::SpotifyDownloader::outputPath(
            moodify::SpotifyDownloader::targetDir(), track);
        const bool alreadyOnDisk =
            !moodify::SpotifyDownloader::existingDownload(expected).isEmpty();
        QAction *downloadAction = menu->addAction(
            Theme::icon(QStringLiteral("download"), Theme::muted(), 16),
            alreadyOnDisk ? QCoreApplication::translate("TrackMenu", "Show downloaded mp3")
                          : QCoreApplication::translate("TrackMenu", "Download as mp3"));
        QObject::connect(downloadAction, &QAction::triggered, menu, [track, expected, downloader] {
            if (!moodify::SpotifyDownloader::existingDownload(expected).isEmpty()) {
                QDesktopServices::openUrl(
                    QUrl::fromLocalFile(QFileInfo(expected).absolutePath()));
                return;
            }
            downloader->enqueue(track);
            emit PlayerController::instance()->noticeShown(
                QCoreApplication::translate("TrackMenu", "Downloading \"%1\"…").arg(track.title));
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
