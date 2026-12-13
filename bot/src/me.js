import { isGuildAllowed } from './config.js';
import { BotError } from './errors.js';

export const OWNER_WAIT_MS = 15_000;

const seconds = (since) => `${((Date.now() - since) / 1000).toFixed(1)} s`;
export const PAUSE_LIMIT_MS = 60_000;
// View Channel, Send Messages, Embed Links (now-playing messages), Connect, Speak.
const INVITE_PERMISSIONS = 3_165_184;

const INACTIVE = Object.freeze({
  active: false,
  paused: false,
  guildId: null,
  guildName: null,
  channelId: null,
  channelName: null,
  index: 0,
  trackIndex: 0,
  total: 0,
  shuffle: false,
  positionMs: 0,
  durationMs: 0,
  track: null,
});

// Fisher-Yates over a copy; `random` returns [0, 1).
export function shuffled(items, random = Math.random) {
  const out = [...items];
  for (let i = out.length - 1; i > 0; i -= 1) {
    const j = Math.floor(random() * (i + 1));
    [out[i], out[j]] = [out[j], out[i]];
  }
  return out;
}

// The order a play goes through its tracks: from startIndex to the end of
// the list, or startIndex then every other track shuffled.
export function playOrder(total, startIndex, shuffle, random = Math.random) {
  const all = [...Array(total).keys()];
  if (!shuffle) return all.slice(startIndex);
  return [startIndex, ...shuffled(all.filter((i) => i !== startIndex), random)];
}

// One "play" for the application owner: a track list started from Moodify,
// played in the voice channel the owner is in, followed when the owner moves
// and ended by the rules in docs/DISCORD_BOT_INSTALL_PLAN.md. At most one play
// exists; starting another replaces it. `controller` owns the voice
// connection and audio player; this class owns the list, the history and the
// timers.
export class MePlay {
  #client;
  #controller;
  #allowedGuildIds;
  #resolveOwner;
  #exitWhenDone;
  #shutdown;
  #timers;
  #log;
  #announce;
  #random;
  #ownerId = null;
  #play = null;
  #token = 0;

  constructor({
    client,
    controller,
    allowedGuildIds,
    resolveOwner,
    exitWhenDone = false,
    shutdown,
    timers = globalThis,
    log = console.log,
    announce = async () => {},
    random = Math.random,
  }) {
    this.#client = client;
    this.#controller = controller;
    this.#allowedGuildIds = allowedGuildIds;
    this.#resolveOwner = resolveOwner;
    this.#exitWhenDone = exitWhenDone;
    this.#shutdown = shutdown;
    this.#timers = timers;
    this.#log = log;
    this.#announce = announce;
    this.#random = random;
    client.on('voiceStateUpdate', (oldState, newState) => this.#onVoiceState(oldState, newState));
    controller.on('left', (guildId) => this.#onLeft(guildId));
  }

  ownerStatus() {
    return { ownerKnown: this.#ownerId !== null, ownerId: this.#ownerId };
  }

  async refreshOwner() {
    const id = await this.#resolveOwner();
    if (id) this.#ownerId = id;
    return this.#ownerId;
  }

  state() {
    const play = this.#play;
    if (!play) return { ...INACTIVE };
    const channel = this.#controller.sessionChannel(play.guildId);
    const trackIndex = play.order[play.index];
    const track = play.tracks[trackIndex];
    const { positionMs = 0, durationMs = 0 } = this.#controller.state(play.guildId);
    return {
      active: true,
      paused: play.userPaused || play.pausedByWait,
      guildId: play.guildId,
      guildName: this.#client.guilds.cache.get(play.guildId)?.name ?? '',
      channelId: channel?.channelId ?? null,
      channelName: channel?.channelName ?? '',
      index: play.index,
      trackIndex,
      total: play.order.length,
      shuffle: play.shuffle,
      positionMs,
      durationMs,
      track: track ? { title: track.title, artist: track.artist } : null,
    };
  }

  // A play that cannot start ends the bot too when Moodify started it for
  // this play (BOT_EXIT_WHEN_DONE): nothing is left running without a play.
  // announceChannels: { guildId: textChannelId } for now-playing messages.
  // announceColor: the message's bar colour (0xRRGGBB), null for the default.
  // shuffle: play the tracks after startIndex in random order.
  async play(tracks, startIndex = 0, announceChannels = {}, announceColor = null, shuffle = false) {
    this.#log(`[me] Play requested: ${tracks.length} track(s) from #${startIndex + 1}${shuffle ? ', shuffled' : ''}.`);
    try {
      return await this.#startPlay(tracks, startIndex, announceChannels, announceColor, shuffle);
    } catch (error) {
      this.#log(`[me] Play did not start: ${error?.message ?? error}`);
      if (this.#exitWhenDone && !this.#play) {
        this.#shutdown(0).catch((shutdownError) =>
          this.#log(`[me] Shutdown failed: ${shutdownError?.message ?? shutdownError}`));
      }
      throw error;
    }
  }

  async #startPlay(tracks, startIndex, announceChannels, announceColor, shuffle) {
    const ownerId = this.#ownerId ?? await this.refreshOwner();
    if (!ownerId) {
      throw new BotError(
        'The bot does not know whose voice channel to join. Enter your Discord user ID in Moodify Settings.',
        { code: 'owner_unknown' },
      );
    }
    const where = this.#locateOwner(ownerId);
    if (!where) {
      throw new BotError('Join a voice channel in a server the bot is in.', {
        code: 'not_in_voice',
        details: { inviteUrl: this.#inviteUrl() },
      });
    }

    const token = (this.#token += 1);
    const previous = this.#play;
    this.#play = null;
    if (previous) {
      this.#clearTimers(previous);
      if (previous.guildId !== where.guild.id) this.#controller.leave(previous.guildId);
    }

    const joinStarted = Date.now();
    await this.#controller.join(where.guild.id, where.channelId);
    this.#log(`[me] In voice in ${where.guild.name} after ${seconds(joinStarted)}.`);
    if (token !== this.#token) return this.state();

    const play = {
      tracks,
      order: playOrder(tracks.length, startIndex, shuffle, this.#random),
      shuffle,
      index: 0,
      announceChannels,
      announceColor,
      history: [],
      guildId: where.guild.id,
      seq: 0,
      userPaused: false,
      pausedByWait: false,
      waiting: false,
      pauseTimer: null,
      waitTimer: null,
      syncing: false,
      resync: false,
    };
    this.#play = play;
    this.#controller.watchTracks(play.guildId, () => this.#onTrackEnd(play));
    try {
      await this.#startFrom(play, 0);
    } catch (error) {
      await this.#finish(play, 'no track could be started', { exit: false });
      throw error;
    }
    return this.state();
  }

  pause() {
    const play = this.#requirePlay();
    if (!play.userPaused && this.#controller.pause(play.guildId)) {
      play.userPaused = true;
      play.pauseTimer = this.#timers.setTimeout(() => {
        play.pauseTimer = null;
        void this.#finish(play, 'paused for 1 minute');
      }, PAUSE_LIMIT_MS);
    }
    return this.state();
  }

  resume() {
    const play = this.#requirePlay();
    this.#clearPause(play);
    play.pausedByWait = false;
    this.#controller.resume(play.guildId);
    return this.state();
  }

  skip() {
    const play = this.#requirePlay();
    play.history.push(play.index);
    this.#goTo(play, play.index + 1);
    return this.state();
  }

  // Reorders the tracks not played yet; the current one keeps playing.
  // Off continues in list order from the current track, like Spotify.
  setShuffle(on) {
    const play = this.#requirePlay();
    const played = play.order.slice(0, play.index + 1);
    const seen = new Set(played);
    const current = play.order[play.index];
    const left = [...play.tracks.keys()].filter((i) => !seen.has(i) && (on || i > current));
    play.order = [...played, ...(on ? shuffled(left, this.#random) : left)];
    play.shuffle = Boolean(on);
    return this.state();
  }

  // Plays list track `trackIndex` now, keeping the play and its history:
  // with shuffle the tracks not played yet follow in random order,
  // without it the list continues from that track to its end.
  jumpTo(trackIndex) {
    const play = this.#requirePlay();
    if (!Number.isInteger(trackIndex) || trackIndex < 0 || trackIndex >= play.tracks.length) {
      throw new BotError('That track is not in the current play.', { code: 'bad_track' });
    }
    const played = play.order.slice(0, play.index + 1);
    const seen = new Set(played);
    const all = [...play.tracks.keys()];
    const next = play.shuffle
      ? [trackIndex, ...shuffled(all.filter((i) => i !== trackIndex && !seen.has(i)), this.#random)]
      : all.slice(trackIndex);
    play.order = [...played, ...next];
    play.history.push(play.index);
    this.#goTo(play, play.index + 1);
    return this.state();
  }

  previous() {
    const play = this.#requirePlay();
    this.#goTo(play, play.history.pop() ?? play.index);
    return this.state();
  }

  stop() {
    const play = this.#requirePlay();
    void this.#finish(play, 'stopped from Moodify');
    return this.state();
  }

  // Ends any play without exiting the process (the caller is shutting down).
  abort(reason) {
    const play = this.#play;
    if (play) void this.#finish(play, reason, { exit: false });
  }

  #requirePlay() {
    if (!this.#play) throw new BotError('Nothing is playing.', { code: 'no_play' });
    return this.#play;
  }

  #inviteUrl() {
    const id = this.#client.application?.id ?? this.#client.user?.id ?? '';
    return `https://discord.com/oauth2/authorize?client_id=${id}&scope=bot&permissions=${INVITE_PERMISSIONS}`;
  }

  // The owner's voice channel, found in the cached voice states of every
  // allowed server the bot is in.
  #locateOwner(ownerId) {
    for (const guild of this.#client.guilds.cache.values()) {
      if (!isGuildAllowed(this.#allowedGuildIds, guild.id)) continue;
      const channelId = guild.voiceStates.cache.get(ownerId)?.channelId;
      if (channelId) return { guild, channelId };
    }
    return null;
  }

  // Starts play.tracks[from], moving on to the next track when one cannot be
  // opened. A newer start supersedes this one (seq), which then stops quietly.
  async #startFrom(play, from) {
    const seq = (play.seq += 1);
    let lastError = null;
    for (let i = from; i < play.order.length; i += 1) {
      play.index = i;
      this.#clearPause(play);
      const started = Date.now();
      try {
        const track = play.tracks[play.order[i]];
        await this.#controller.play(play.guildId, track);
        if (this.#play === play && play.seq === seq) {
          this.#log(`[me] Playing #${play.order[i] + 1} (${i + 1} of ${play.order.length}) after ${seconds(started)}.`);
        }
        if (this.#play === play && play.seq === seq) this.#announceTrack(play, track);
        if (this.#play === play && play.waiting) play.pausedByWait = this.#controller.pause(play.guildId);
        return;
      } catch (error) {
        if (this.#play !== play || play.seq !== seq) return;
        lastError = error;
        this.#log(`[me] Could not start #${play.order[i] + 1} (${i + 1} of ${play.order.length}): ${error.message}`);
      }
    }
    throw lastError;
  }

  #announceTrack(play, track) {
    const channelId = play.announceChannels[play.guildId];
    if (!channelId) return;
    const videoId = this.#controller.state(play.guildId).nowPlaying?.youtubeId ?? '';
    this.#announce(play.guildId, channelId, track, videoId, play.announceColor ?? undefined)
      .catch((error) => this.#log(`[me] Now-playing message failed: ${error?.message ?? error}`));
  }

  #goTo(play, index) {
    if (index >= play.order.length) {
      void this.#finish(play, 'last track finished');
      return;
    }
    this.#startFrom(play, index).catch((error) => {
      if (this.#play !== play) return;
      this.#log(`[me] No playable track left: ${error.message}`);
      void this.#finish(play, 'no playable track left');
    });
  }

  #onTrackEnd(play) {
    if (this.#play !== play) return;
    play.history.push(play.index);
    this.#goTo(play, play.index + 1);
  }

  #onLeft(guildId) {
    const play = this.#play;
    if (play && play.guildId === guildId) void this.#finish(play, 'the voice session ended');
  }

  #onVoiceState(oldState, newState) {
    const play = this.#play;
    if (!play) return;
    if (newState.id === this.#ownerId) {
      this.#sync(play).catch((error) => this.#log(`[me] Following the owner failed: ${error?.message ?? error}`));
    }
    this.#endIfEmpty(play, oldState, newState);
  }

  // Everyone, owner included, left the bot's channel while the bot is not
  // already waiting for or following the owner.
  #endIfEmpty(play, oldState, newState) {
    if (play.waiting || play.syncing || newState.id === this.#client.user?.id) return;
    if (newState.guild?.id !== play.guildId) return;
    const channelId = this.#controller.sessionChannel(play.guildId)?.channelId;
    if (oldState.channelId !== channelId && newState.channelId !== channelId) return;
    if (this.#controller.listeners(play.guildId) === 0) void this.#finish(play, 'everyone left the channel');
  }

  // Brings the bot to where the owner is now. Moves arriving while one is in
  // progress are folded into a re-check afterwards.
  async #sync(play) {
    if (play.syncing) {
      play.resync = true;
      return;
    }
    play.syncing = true;
    try {
      do {
        play.resync = false;
        await this.#followOwner(play);
      } while (play.resync && this.#play === play);
    } finally {
      play.syncing = false;
    }
  }

  async #followOwner(play) {
    const where = this.#locateOwner(this.#ownerId);
    if (!where) {
      this.#startWait(play);
      return;
    }
    const here = this.#controller.sessionChannel(play.guildId);
    if (where.guild.id === play.guildId && where.channelId === here?.channelId) {
      this.#endWait(play);
      return;
    }
    try {
      if (where.guild.id === play.guildId) {
        await this.#controller.moveChannel(play.guildId, where.channelId);
      } else {
        await this.#controller.moveToGuild(play.guildId, where.guild.id, where.channelId);
        if (this.#play === play) play.guildId = where.guild.id;
      }
    } catch (error) {
      if (this.#play !== play) return;
      this.#log(`[me] Could not follow the owner: ${error.message}`);
      this.#startWait(play);
      return;
    }
    if (this.#play === play) this.#endWait(play);
  }

  #startWait(play) {
    if (play.waiting) return;
    play.waiting = true;
    play.pausedByWait = this.#controller.pause(play.guildId);
    play.waitTimer = this.#timers.setTimeout(() => {
      play.waitTimer = null;
      void this.#finish(play, 'the owner did not come back in 15 seconds');
    }, OWNER_WAIT_MS);
  }

  #endWait(play) {
    if (!play.waiting) return;
    play.waiting = false;
    this.#timers.clearTimeout(play.waitTimer);
    play.waitTimer = null;
    if (!play.pausedByWait) return;
    play.pausedByWait = false;
    this.#controller.resume(play.guildId);
  }

  #clearPause(play) {
    play.userPaused = false;
    if (play.pauseTimer === null) return;
    this.#timers.clearTimeout(play.pauseTimer);
    play.pauseTimer = null;
  }

  #clearTimers(play) {
    this.#clearPause(play);
    if (play.waitTimer === null) return;
    this.#timers.clearTimeout(play.waitTimer);
    play.waitTimer = null;
  }

  // Ends a play: stops the audio, leaves voice and, when the bot was started
  // by Moodify (BOT_EXIT_WHEN_DONE), shuts the process down.
  async #finish(play, reason, { exit = true } = {}) {
    if (this.#play !== play) return;
    this.#play = null;
    this.#clearTimers(play);
    this.#log(`[me] Play ended: ${reason}.`);
    this.#controller.leave(play.guildId);
    if (!exit || !this.#exitWhenDone) return;
    try {
      await this.#shutdown(0);
    } catch (error) {
      this.#log(`[me] Shutdown failed: ${error?.message ?? error}`);
    }
  }
}
