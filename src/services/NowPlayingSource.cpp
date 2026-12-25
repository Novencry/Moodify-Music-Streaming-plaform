#include "NowPlayingSource.h"

#include "AppContext.h"
#include "Backend.h"
#include "DiscordRemote.h"
#include "PlayerController.h"

#include <QObject>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>

namespace moodify {

bool discordPlaying(AppContext &context)
{
    const DiscordRemote *remote = context.backend.discordRemote();
    return remote && remote->isActive();
}

void followNowPlaying(AppContext &context, QObject *receiver, const NowPlayingHandlers &handlers)
{
    PlayerController *player = &context.playerController;
    AppContext *ctx = &context;

    if (handlers.track) {
        QObject::connect(player, &PlayerController::trackChanged, receiver, [ctx, handlers](const Track &track) {
            if (!discordPlaying(*ctx))
                handlers.track(track);
        });
    }
    if (handlers.playback) {
        QObject::connect(player, &PlayerController::playbackStateChanged, receiver, [ctx, handlers](bool playing) {
            if (!discordPlaying(*ctx))
                handlers.playback(playing);
        });
    }
    if (handlers.positionMs) {
        QObject::connect(player, &PlayerController::positionMillisecondsChanged, receiver,
                         [ctx, handlers](int positionMs, int durationMs) {
                             if (!discordPlaying(*ctx))
                                 handlers.positionMs(positionMs, durationMs);
                         });
    }

    DiscordRemote *remote = context.backend.discordRemote();
    if (!remote)
        return;
    if (handlers.track)
        QObject::connect(remote, &DiscordRemote::trackChanged, receiver, handlers.track);
    if (handlers.playback)
        QObject::connect(remote, &DiscordRemote::playbackStateChanged, receiver, handlers.playback);
    if (handlers.positionMs)
        QObject::connect(remote, &DiscordRemote::positionMillisecondsChanged, receiver, handlers.positionMs);
    // A view made while the bot already plays (lyrics, fullscreen, mini
    // player are created on first use) starts on the bot's song. Queued so
    // it lands after the view's constructor has shown the local track.
    QTimer::singleShot(0, receiver, [remote, handlers] {
        if (!remote->isActive())
            return;
        const Track track = remote->currentTrack();
        if (handlers.track && !track.title.isEmpty())
            handlers.track(track);
        if (handlers.playback)
            handlers.playback(!remote->state().paused);
        if (handlers.positionMs)
            handlers.positionMs(remote->positionMilliseconds(), remote->durationMilliseconds());
    });
    // Back to the local player once the bot stops.
    QObject::connect(remote, &DiscordRemote::activeChanged, receiver, [player, handlers](bool active) {
        if (active)
            return;
        if (handlers.track && player->hasTrack())
            handlers.track(player->currentTrack());
        if (handlers.playback)
            handlers.playback(player->isPlaying());
        if (handlers.positionMs && player->hasTrack())
            handlers.positionMs(player->positionMilliseconds(), player->currentTrack().durationSec * 1000);
    });
}

void nowPlayingTogglePlay(AppContext &context)
{
    if (discordPlaying(context))
        context.backend.discordRemote()->togglePause();
    else
        context.playerController.togglePlay();
}

void nowPlayingNext(AppContext &context)
{
    if (discordPlaying(context))
        context.backend.discordRemote()->next();
    else
        context.playerController.next();
}

void nowPlayingPrevious(AppContext &context)
{
    if (discordPlaying(context))
        context.backend.discordRemote()->previous();
    else
        context.playerController.previous();
}

void showProgress(QSlider *slider, int positionMs, int durationMs)
{
    const QSignalBlocker blocker(slider);
    if (slider->maximum() != durationMs)
        slider->setRange(0, durationMs);
    const int msPerPixel = durationMs / qMax(1, slider->width());
    if (positionMs != slider->value()
        && (positionMs == 0 || positionMs == durationMs
            || qAbs(positionMs - slider->value()) >= msPerPixel))
        slider->setValue(positionMs);
}

} // namespace moodify
