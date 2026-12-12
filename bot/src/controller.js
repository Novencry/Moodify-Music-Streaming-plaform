import {
  AudioPlayerStatus,
  VoiceConnectionStatus,
  createAudioPlayer,
  createAudioResource,
  entersState,
  joinVoiceChannel,
} from '@discordjs/voice';
import { BotError } from './errors.js';
import { IdleWatch } from './idle.js';

const READY_TIMEOUT_MS = 20_000;
const MAX_QUEUE = 100;

export class DiscordController {
  #client;
  #allowedGuildIds;
  #audio;
  #sessions = new Map();

  constructor({ client, allowedGuildIds, audio }) {
    this.#client = client;
    this.#allowedGuildIds = allowedGuildIds;
    this.#audio = audio;
    client.on('voiceStateUpdate', (oldState, newState) => this.#onVoiceStateUpdate(oldState, newState));
  }

  // Every server the bot is in, flagged with whether ALLOWED_GUILD_IDS lets
  // it act there, so the Moodify setup can offer the list as checkboxes.
  listGuilds() {
    return [...this.#client.guilds.cache.values()].map((guild) => {
      const allowed = this.#allowedGuildIds.has(guild.id);
      return {
        id: guild.id,
        name: guild.name,
        allowed,
        voiceChannels: allowed ? this.listChannels(guild.id) : [],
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

  async join(guildId, channelId) {
    const guild = this.#client.guilds.cache.get(guildId);
    if (!guild) throw new BotError('The bot is not in that server. Invite it first.');
    const channel = guild.channels.cache.get(channelId);
    if (!channel?.isVoiceBased()) throw new BotError('That channel is not a voice channel in this server.');

    const existing = this.#sessions.get(guildId);
    if (existing?.channelId === channelId
      && existing.connection.state.status === VoiceConnectionStatus.Ready) return;
    if (existing) this.leave(guildId);

    const connection = joinVoiceChannel({
      guildId,
      channelId,
      adapterCreator: guild.voiceAdapterCreator,
      selfDeaf: true,
    });
    try {
      await entersState(connection, VoiceConnectionStatus.Ready, READY_TIMEOUT_MS);
    } catch {
      connection.destroy();
      throw new BotError('Could not connect to the voice channel. Check the bot has Connect and Speak.');
    }

    const player = createAudioPlayer();
    connection.subscribe(player);
    const session = {
      channelId,
      channelName: channel.name,
      connection,
      player,
      queue: [],
      current: null,
      loading: false,
      idle: new IdleWatch({
        onIdle: () => {
          console.log(`[voice] Nothing to do for 5 minutes in ${session.channelName}; leaving voice.`);
          this.leave(guildId);
        },
      }),
    };
    this.#sessions.set(guildId, session);

    player.on('stateChange', (oldState, newState) => {
      if (oldState.status !== AudioPlayerStatus.Idle && newState.status === AudioPlayerStatus.Idle) {
        this.#stopCurrent(session);
        this.#playNext(guildId).catch((error) => console.error('[voice] next track failed:', error.message));
      }
      this.#refreshIdle(guildId);
    });
    player.on('error', (error) => console.error('[voice] player error:', error.message));

    connection.on(VoiceConnectionStatus.Disconnected, async () => {
      try {
        await Promise.race([
          entersState(connection, VoiceConnectionStatus.Signalling, 5_000),
          entersState(connection, VoiceConnectionStatus.Connecting, 5_000),
        ]);
      } catch {
        this.leave(guildId);
      }
    });

    this.#refreshIdle(guildId);
  }

  async play(guildId, track) {
    const session = this.#requireSession(guildId);
    session.queue = [];
    await this.#start(guildId, session, track);
  }

  enqueue(guildId, track) {
    const session = this.#requireSession(guildId);
    if (session.queue.length >= MAX_QUEUE) throw new BotError('The queue is full.');
    session.queue.push(track);
    if (!session.current && !session.loading) {
      this.#playNext(guildId).catch((error) => console.error('[voice] queue start failed:', error.message));
    }
  }

  pause(guildId) {
    this.#requireSession(guildId).player.pause();
  }

  resume(guildId) {
    this.#requireSession(guildId).player.unpause();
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
    this.#stopCurrent(session);
    session.player.removeAllListeners('stateChange');
    session.player.stop(true);
    if (session.connection.state.status !== VoiceConnectionStatus.Destroyed) session.connection.destroy();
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
    return {
      guildId,
      connected: true,
      channelId: session.channelId,
      channelName: session.channelName,
      status,
      nowPlaying: track ? { title: track.title, artist: track.artist, youtubeId: session.current.videoId } : null,
      queueLength: session.queue.length,
    };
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
    await this.#start(guildId, session, session.queue.shift());
  }

  async #start(guildId, session, track) {
    session.loading = true;
    this.#refreshIdle(guildId);
    try {
      const videoId = await this.#audio.resolveVideoId(track);
      this.#stopCurrent(session);
      const source = await this.#audio.open(videoId);
      if (this.#sessions.get(guildId) !== session) {
        source.stop();
        return;
      }
      session.current = { track, videoId, source };
      session.player.play(createAudioResource(source.stream, { inputType: source.inputType, inlineVolume: false }));
    } finally {
      session.loading = false;
      this.#refreshIdle(guildId);
    }
  }

  #stopCurrent(session) {
    session.current?.source.stop();
    session.current = null;
  }
}
