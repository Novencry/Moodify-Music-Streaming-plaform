import { EventEmitter } from 'node:events';
import { AudioPlayerStatus, VoiceConnectionStatus } from '@discordjs/voice';
import { BotError } from '../../src/errors.js';

export const BOT = '100000000000000001';
export const APP = '100000000000000002';
export const OWNER = '100000000000000003';
export const FRIEND = '100000000000000004';

export const flush = () => new Promise((resolve) => setImmediate(resolve));

export class FakePlayer extends EventEmitter {
  state = { status: AudioPlayerStatus.Idle };
  played = [];
  stopCalls = 0;

  #set(status) {
    const old = this.state;
    this.state = { ...old, status };
    this.emit('stateChange', old, this.state);
  }

  play(resource) {
    this.played.push(resource);
    this.#set(AudioPlayerStatus.Playing);
  }

  pause() {
    if (this.state.status !== AudioPlayerStatus.Playing) return false;
    this.#set(AudioPlayerStatus.Paused);
    return true;
  }

  unpause() {
    if (this.state.status !== AudioPlayerStatus.Paused) return false;
    this.#set(AudioPlayerStatus.Playing);
    return true;
  }

  stop() {
    this.stopCalls += 1;
    if (this.state.status === AudioPlayerStatus.Idle) return false;
    this.#set(AudioPlayerStatus.Idle);
    return true;
  }

  // The current track ended by itself.
  finishTrack() {
    this.#set(AudioPlayerStatus.Idle);
  }
}

export class FakeConnection extends EventEmitter {
  state = { status: VoiceConnectionStatus.Ready };
  subscribed = [];
  rejoined = [];
  destroyed = false;

  constructor(config) {
    super();
    this.config = config;
  }

  subscribe(player) {
    this.subscribed.push(player);
    return {};
  }

  rejoin(config) {
    this.rejoined.push(config);
    return true;
  }

  destroy() {
    this.destroyed = true;
    this.state = { status: VoiceConnectionStatus.Destroyed };
  }
}

export function fakeVoice() {
  const voice = {
    connections: [],
    players: [],
    joinVoiceChannel: (config) => {
      const connection = new FakeConnection(config);
      voice.connections.push(connection);
      return connection;
    },
    entersState: async () => {},
    createAudioPlayer: () => {
      const player = new FakePlayer();
      voice.players.push(player);
      return player;
    },
    createAudioResource: (stream) => ({ stream }),
  };
  return voice;
}

export function fakeAudio() {
  const audio = {
    opened: [],
    stopped: [],
    resolveVideoId: async (track) => {
      if (track.title === 'bad') throw new BotError('No YouTube match for "bad".');
      return track.youtubeId || `id-${track.title}`;
    },
    open: async (id) => {
      audio.opened.push(id);
      return { stream: {}, inputType: 'webm/opus', stop: () => audio.stopped.push(id) };
    },
  };
  return audio;
}

export function fakeGuild(id, name, channels) {
  return {
    id,
    name,
    voiceAdapterCreator: () => {},
    channels: {
      cache: new Map(channels.map(([channelId, channelName], position) => [
        channelId,
        { id: channelId, name: channelName, rawPosition: position, isVoiceBased: () => true },
      ])),
    },
    voiceStates: { cache: new Map() },
  };
}

export function fakeClient(guilds) {
  const client = new EventEmitter();
  client.user = { id: BOT };
  client.application = { id: APP };
  client.guilds = { cache: new Map(guilds.map((guild) => [guild.id, guild])) };
  return client;
}

// Moves a user (or takes them out of voice with channelId null) and emits
// the voiceStateUpdate the gateway would.
export function setVoice(client, guild, userId, channelId, { bot = false } = {}) {
  const old = guild.voiceStates.cache.get(userId) ?? { id: userId, channelId: null, guild };
  const next = { id: userId, channelId, guild, member: { user: { bot } } };
  if (channelId) guild.voiceStates.cache.set(userId, next);
  else guild.voiceStates.cache.delete(userId);
  client.emit('voiceStateUpdate', old, next);
}

// Puts a user in voice without any event (the state a fresh cache has).
export function seatVoice(guild, userId, channelId) {
  guild.voiceStates.cache.set(userId, { id: userId, channelId, guild, member: { user: { bot: false } } });
}
