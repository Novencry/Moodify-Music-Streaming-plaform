#pragma once

#include "Track.h"

#include <functional>

class QObject;
class QSlider;

namespace moodify {

struct AppContext;

// What a view shows as "now playing": the local player, or the Discord bot
// while it plays for you (the local player is paused then). When the
// Discord play ends the view is refreshed from the local player. Handlers
// left empty are not called.
struct NowPlayingHandlers {
    std::function<void(const Track &track)> track;
    std::function<void(bool playing)> playback;
    std::function<void(int positionMs, int durationMs)> positionMs;
};

void followNowPlaying(AppContext &context, QObject *receiver, const NowPlayingHandlers &handlers);

// True while the Discord bot plays for you.
bool discordPlaying(AppContext &context);

// Moves a progress slider once the position is a visible pixel away. Every
// setValue() repaints the slider and what is behind it, moved or not.
void showProgress(QSlider *slider, int positionMs, int durationMs);

// Transport for whichever is playing: the bot during a Discord play, the
// local player otherwise.
void nowPlayingTogglePlay(AppContext &context);
void nowPlayingNext(AppContext &context);
void nowPlayingPrevious(AppContext &context);

} // namespace moodify
