import { EventEmitter } from 'node:events';
import {
  AudioPlayerStatus,
  VoiceConnectionStatus,
  createAudioPlayer,
  createAudioResource,
  entersState,
  joinVoiceChannel,
} from '@discordjs/voice';
import { isGuildAllowed } from './config.js';
import { BotError } from './errors.js';
import { IdleWatch } from './idle.js';
import { startLatest, stopCurrent } from './start.js';

const READY_TIMEOUT_MS = 20_000;
const MAX_QUEUE = 100;

const realVoice = { createAudioPlayer, createAudioResource, entersState, joinVoiceChannel };

// Emits 'left' with the guild id whenever a voice session ends for any
// reason (leave, idle, kicked, disconnected). A session moved to another
// server by moveToGuild is not a 'left'.
export class DiscordController extends EventEmitter {
  #client;
  #allowedGuildIds;
  #audio;
  #voice;
  #sessions = new Map();

  constructor({ client, allowedGuildIds, audio, voice = realVoice }) {
    super();
    this.#client = client;
    this.#allowedGuildIds = allowedGuildIds;
    this.#audio = audio;
    this.#voice = voice;
    client.on('voiceStateUpdate', (oldState, newState) => this.#onVoiceStateUpdate(oldState, newState));
  }

  // Every server the bot is in, flagged with whether ALLOWED_GUILD_IDS lets
  // it act there, so the Moodify setup can offer the list as checkboxes.
  listGuilds() {
    return [...this.#client.guilds.cache.values()].map((guild) => {
      const allowed = isGuildAllowed(this.#allowedGuildIds, guild.id);
      return {
        id: guild.id,
        name: guild.name,
        allowed,
        voiceChannels: allowed ? this.listChannels(guild.id) : [],
        textChannels: allowed ? this.listTextChannels(guild.id) : [],
      };
    });
  }

  listChannels(guildId) {
    const guild = this.#client.guilds.cache.get(guildId);
    if (!guild) return [];
    return [...guild.channels.cache.values()]
      .filter((channel) => channel.isVoiceBased())
      .sort((a, b) => a.rawPosition - b.rawPosition)
      .map((channel) => ({ id: channel.id, name: channel.name }));
  }

  // Channels a now-playing message can go to (not voice channels' chat, not threads).
  listTextChannels(guildId) {
    const guild = this.#client.guilds.cache.get(guildId);
    if (!guild) return [];
    return [...guild.channels.cache.values()]
      .filter((channel) => channel.isTextBased?.() && !channel.isVoiceBased?.() && !channel.isThread?.())
      .sort((a, b) => a.rawPosition - b.rawPosition)
      .map((channel) => ({ id: channel.id, name: channel.name }));
  }

  async join(guildId, channelId) {
    const guild = this.#client.guilds.cache.get(guildId);
    if (!guild) throw new BotError('The bot is not in that server. Invite it first.');
    const channel = guild.channels.cache.get(channelId);
    if (!channel?.isVoiceBased()) throw new BotError('That channel is not a voice channel in this server.');

    const existing = this.#sessions.get(guildId);
    if (existing?.channelId === channelId
      && existing.connection.state.status === VoiceConnectionStatus.Ready) return;
    if (existing) this.leave(guildId);

    const connection = await this.#connect(guild, channelId);
    const player = this.#voice.createAudioPlayer();
    connection.subscribe(player);
    const session = {
      guildId,
      channelId,
      channelName: channel.name,
      connection,
      player,
      queue: [],
      current: null,
      loading: false,
      pendingStarts: 0,
      startGeneration: 0,
      onTrackEnd: null,
      idle: new IdleWatch({
        onIdle: () => {
          console.log(`[voice] Nothing to do for 5 minutes in ${session.channelName}; leaving voice.`);
          this.leave(session.guildId);
        },
      }),
    };
    this.#sessions.set(guildId, session);

    player.on('stateChange', (oldState, newState) => {
      if (oldState.status !== AudioPlayerStatus.Idle && newState.status === AudioPlayerStatus.Idle) {
        const finishedTrack = session.current !== null && !session.loading;
        stopCurrent(session);
        if (session.onTrackEnd) {
          if (finishedTrack) session.onTrackEnd();
        } else {
          this.#playNext(session.guildId).catch((error) => console.error('[voice] next track failed:', error.message));
        }
      }
      this.#refreshIdle(session.guildId);
    });
    player.on('error', (error) => console.error('[voice] player error:', error.message));
    this.#watchConnection(session, connection);

    this.#refreshIdle(guildId);
  }

  // Calls onEnd each time a track finishes or is skipped on this server's
  // player, instead of the built-in queue advancing. A track replaced by a
  // newer start is not an end.
  watchTracks(guildId, onEnd) {
    this.#requireSession(guildId).onTrackEnd = onEnd;
  }

  // Follows a listener to another channel of the same server: the voice
  // connection rejoins, the audio player is untouched so the song continues.
  async moveChannel(guildId, channelId) {
    const session = this.#requireSession(guildId);
    const channel = this.#client.guilds.cache.get(guildId)?.channels.cache.get(channelId);
    if (!channel?.isVoiceBased()) throw new BotError('That channel is not a voice channel in this server.');
    if (session.channelId === channelId) return;
    if (!session.connection.rejoin({ channelId })) throw new BotError('Could not move to the voice channel.');
    try {
      await this.#voice.entersState(session.connection, VoiceConnectionStatus.Ready, READY_TIMEOUT_MS);
    } catch {
      throw new BotError('Could not connect to the voice channel. Check the bot has Connect and Speak.');
    }
    session.channelId = channelId;
    session.channelName = channel.name;
    this.#refreshIdle(guildId);
  }

  // Follows a listener to a channel in another server the bot is in: the new
  // connection is made first, the SAME audio player is subscribed to it, then
  // the old connection is dropped, so playback continues. On failure the
  // session stays where it was.
  async moveToGuild(fromGuildId, toGuildId, channelId) {
    const session = this.#requireSession(fromGuildId);
    const guild = this.#client.guilds.cache.get(toGuildId);
    if (!guild) throw new BotError('The bot is not in that server. Invite it first.');
    const channel = guild.channels.cache.get(channelId);
    if (!channel?.isVoiceBased()) throw new BotError('That channel is not a voice channel in this server.');
    if (this.#sessions.has(toGuildId)) this.leave(toGuildId);

    const connection = await this.#connect(guild, channelId);
    if (this.#sessions.get(fromGuildId) !== session) {
      connection.destroy();
      throw new BotError('The bot left the voice channel before it could move.');
    }
    connection.subscribe(session.player);
    const previous = session.connection;
    this.#sessions.delete(fromGuildId);
    session.guildId = toGuildId;
    session.channelId = channelId;
    session.channelName = channel.name;
    session.connection = connection;
    this.#sessions.set(toGuildId, session);
    this.#watchConnection(session, connection);
    previous.destroy();
    this.#refreshIdle(toGuildId);
  }

  sessionChannel(guildId) {
    const session = this.#sessions.get(guildId);
    return session ? { channelId: session.channelId, channelName: session.channelName } : null;
  }

  // People (not bots) in the channel the bot is in on this server.
  listeners(guildId) {
    const session = this.#sessions.get(guildId);
    return session ? this.#humansIn(guildId, session.channelId) : 0;
  }

  async play(guildId, track) {
    const session = this.#requireSession(guildId);
    session.queue = [];
    await this.#start(session, track);
  }

  enqueue(guildId, track) {
    const session = this.#requireSession(guildId);
    if (session.queue.length >= MAX_QUEUE) throw new BotError('The queue is full.');
    session.queue.push(track);
    if (!session.current && !session.loading) {
      this.#playNext(guildId).catch((error) => console.error('[voice] queue start failed:', error.message));
    }
  }

  // True when a playing track was actually paused (or a paused one resumed).
  pause(guildId) {
    return this.#requireSession(guildId).player.pause();
  }

  resume(guildId) {
    return this.#requireSession(guildId).player.unpause();
  }

  async skip(guildId) {
    const session = this.#requireSession(guildId);
    if (session.current) session.player.stop(true);
    else await this.#playNext(guildId);
  }

  leave(guildId) {
    const session = this.#sessions.get(guildId);
    if (!session) return;
    this.#sessions.delete(guildId);
    session.idle.stop();
    session.queue = [];
    stopCurrent(session);
    session.player.removeAllListeners('stateChange');
    session.player.stop(true);
    if (session.connection.state.status !== VoiceConnectionStatus.Destroyed) session.connection.destroy();
    this.emit('left', guildId);
  }

  leaveAll() {
    for (const guildId of [...this.#sessions.keys()]) this.leave(guildId);
  }

  state(guildId) {
    const session = this.#sessions.get(guildId);
    const notInVoice = { guildId, connected: false, status: 'not_in_voice', nowPlaying: null, queueLength: 0 };
    if (!session) return notInVoice;
    // Kicked, moved away or reconnecting: never report playing without a
    // live voice connection.
    if (session.connection.state.status !== VoiceConnectionStatus.Ready) {
      return { ...notInVoice, queueLength: session.queue.length };
    }

    let status = 'idle';
    if (session.loading) status = 'loading';
    else if (session.player.state.status === AudioPlayerStatus.Paused
      || session.player.state.status === AudioPlayerStatus.AutoPaused) status = 'paused';
    else if (session.current) status = 'playing';

    const track = session.current?.track;
    // How far into the current track Discord has been sent.
    const positionMs = session.current && !session.loading
      ? Math.round(session.player.state.resource?.playbackDuration ?? 0)
      : 0;
    return {
      guildId,
      connected: true,
      channelId: session.channelId,
      channelName: session.channelName,
      status,
      nowPlaying: track ? { title: track.title, artist: track.artist, youtubeId: session.current.videoId } : null,
      queueLength: session.queue.length,
      positionMs,
      // The track's own length, else the matched video's; 0 when unknown.
      durationMs: track
        ? Math.round((track.durationSec || this.#audio.durationOf?.(session.current.videoId) || 0) * 1000)
        : 0,
    };
  }

  async #connect(guild, channelId) {
    const connection = this.#voice.joinVoiceChannel({
      guildId: guild.id,
      channelId,
      adapterCreator: guild.voiceAdapterCreator,
      selfDeaf: true,
    });
    try {
      await this.#voice.entersState(connection, VoiceConnectionStatus.Ready, READY_TIMEOUT_MS);
    } catch {
      connection.destroy();
      throw new BotError('Could not connect to the voice channel. Check the bot has Connect and Speak.');
    }
    return connection;
  }

  #watchConnection(session, connection) {
    connection.on(VoiceConnectionStatus.Disconnected, async () => {
      try {
        await Promise.race([
          this.#voice.entersState(connection, VoiceConnectionStatus.Signalling, 5_000),
          this.#voice.entersState(connection, VoiceConnectionStatus.Connecting, 5_000),
        ]);
      } catch {
        if (session.connection === connection) this.leave(session.guildId);
      }
    });
  }

  // Members are cached only while in voice, so a voice state without a
  // member counts as a person: the bot never leaves on a guess.
  #humansIn(guildId, channelId) {
    const guild = this.#client.guilds.cache.get(guildId);
    if (!guild) return 0;
    let humans = 0;
    for (const state of guild.voiceStates.cache.values()) {
      if (state.channelId !== channelId || state.id === this.#client.user?.id) continue;
      if (!state.member?.user?.bot) humans += 1;
    }
    return humans;
  }

  #refreshIdle(guildId) {
    const session = this.#sessions.get(guildId);
    if (!session) return;
    const playing = session.loading || session.player.state.status === AudioPlayerStatus.Playing;
    session.idle.update({ humans: this.#humansIn(guildId, session.channelId), playing });
  }

  #onVoiceStateUpdate(oldState, newState) {
    const guildId = newState.guild.id;
    const session = this.#sessions.get(guildId);
    if (!session) return;

    if (newState.id === this.#client.user?.id) {
      if (!newState.channelId) {
        console.log(`[voice] Removed from voice in ${newState.guild.name}; leaving.`);
        this.leave(guildId);
        return;
      }
      if (newState.channelId !== session.channelId) {
        session.channelId = newState.channelId;
        session.channelName = newState.channel?.name ?? '';
      }
    }
    // Someone joined or left a channel in this server: recount listeners.
    if (oldState.channelId === session.channelId || newState.channelId === session.channelId) {
      this.#refreshIdle(guildId);
    }
  }

  #requireSession(guildId) {
    const session = this.#sessions.get(guildId);
    if (!session) throw new BotError('The bot is not in a voice channel in that server. Join one first.');
    return session;
  }

  async #playNext(guildId) {
    const session = this.#sessions.get(guildId);
    if (!session || session.queue.length === 0) return;
    await this.#start(session, session.queue.shift());
  }

  #start(session, track) {
    return startLatest({
      session,
      track,
      audio: this.#audio,
      isAttached: () => this.#sessions.get(session.guildId) === session,
      play: (source) => {
        session.player.play(this.#voice.createAudioResource(source.stream, { inputType: source.inputType, inlineVolume: false }));
      },
      onChange: () => this.#refreshIdle(session.guildId),
    });
  }
}
