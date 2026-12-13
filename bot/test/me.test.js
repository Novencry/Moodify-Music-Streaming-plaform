import assert from 'node:assert/strict';
import { mock, test } from 'node:test';
import { AudioPlayerStatus } from '@discordjs/voice';
import { DiscordController } from '../src/controller.js';
import { OWNER_WAIT_MS, PAUSE_LIMIT_MS, MePlay } from '../src/me.js';
import {
  APP, BOT, FRIEND, OWNER,
  fakeAudio, fakeClient, fakeGuild, fakeVoice, flush, seatVoice, setVoice,
} from './support/fakes.js';

const A = '200000000000000001';
const B = '200000000000000002';
const C = '200000000000000003';
const A1 = '300000000000000001';
const A2 = '300000000000000002';
const B1 = '300000000000000003';

const songs = (...titles) => titles.map((title) => ({ youtubeId: '', title, artist: 'Band', durationSec: 100 }));

function setup({ allowed = new Set(), owner = OWNER, exitWhenDone = false, announced = [] } = {}) {
  mock.timers.reset();
  mock.timers.enable({ apis: ['setTimeout', 'setInterval'] });
  const guildA = fakeGuild(A, 'Alpha', [[A1, 'General'], [A2, 'Music']]);
  const guildB = fakeGuild(B, 'Beta', [[B1, 'Lounge']]);
  const guildC = fakeGuild(C, 'Gamma (no bot)', [['300000000000000009', 'Elsewhere']]);
  const client = fakeClient([guildA, guildB]);
  const voice = fakeVoice();
  const audio = fakeAudio();
  const controller = new DiscordController({ client, allowedGuildIds: allowed, audio, voice });
  const exits = [];
  const logs = [];
  const me = new MePlay({
    client,
    controller,
    allowedGuildIds: allowed,
    resolveOwner: async () => owner,
    exitWhenDone,
    shutdown: async (code) => { exits.push(code); },
    log: (line) => logs.push(line),
    announce: async (guildId, channelId, track, videoId, color) => {
      announced.push(color === undefined ? [guildId, channelId, track.title, videoId] : [guildId, channelId, track.title, videoId, color]);
    },
  });
  return { client, controller, me, voice, audio, exits, logs, guildA, guildB, guildC };
}

const done = (t) => t.after(() => mock.timers.reset());

test('play joins the owner channel, replaces the queue from startIndex and reports the me-state', async (t) => {
  done(t);
  const { me, client, guildA, voice, audio } = setup();
  seatVoice(guildA, OWNER, A2);

  const state = await me.play(songs('one', 'two', 'three'), 1);

  assert.equal(voice.connections.length, 1);
  assert.equal(voice.connections[0].config.guildId, A);
  assert.equal(voice.connections[0].config.channelId, A2);
  assert.deepEqual(audio.opened, ['id-two']);
  assert.deepEqual(state, {
    active: true,
    paused: false,
    guildId: A,
    guildName: 'Alpha',
    channelId: A2,
    channelName: 'Music',
    index: 1,
    total: 3,
    track: { title: 'two', artist: 'Band' },
  });
  assert.equal(client.application.id, APP);
});

test('play without a known owner is owner_unknown', async (t) => {
  done(t);
  const { me, voice } = setup({ owner: null });
  await assert.rejects(me.play(songs('one')), (error) => error.code === 'owner_unknown' && error.userFacing === true);
  assert.equal(voice.connections.length, 0);
});

test('play with the owner outside voice is not_in_voice with an invite link', async (t) => {
  done(t);
  const { me, guildC, voice } = setup();
  seatVoice(guildC, OWNER, '300000000000000009');
  await assert.rejects(me.play(songs('one')), (error) => {
    assert.equal(error.code, 'not_in_voice');
    assert.equal(error.message, 'Join a voice channel in a server the bot is in.');
    assert.equal(
      error.details.inviteUrl,
      `https://discord.com/oauth2/authorize?client_id=${APP}&scope=bot&permissions=3165184`,
    );
    return true;
  });
  assert.equal(voice.connections.length, 0);
  assert.equal(me.state().active, false);
});

test('not_in_voice ends a bot that Moodify started for this play', async (t) => {
  done(t);
  const { me, exits } = setup({ exitWhenDone: true });
  await assert.rejects(me.play(songs('one')), (error) => error.code === 'not_in_voice');
  assert.deepEqual(exits, [0]);
});

test('a non-empty allowlist hides the owner in other servers; an empty one allows any', async (t) => {
  done(t);
  const restricted = setup({ allowed: new Set([B]) });
  seatVoice(restricted.guildA, OWNER, A1);
  await assert.rejects(restricted.me.play(songs('one')), (error) => error.code === 'not_in_voice');

  const open = setup();
  seatVoice(open.guildA, OWNER, A1);
  assert.equal((await open.me.play(songs('one'))).guildId, A);
  assert.deepEqual(open.controller.listGuilds().map((guild) => guild.allowed), [true, true]);
});

test('skip and previous keep a history; previous with none restarts the current track', async (t) => {
  done(t);
  const { me, guildA, audio } = setup();
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one', 'two', 'three'));

  assert.equal(me.previous().index, 0);
  await flush();
  assert.deepEqual(audio.opened, ['id-one', 'id-one'], 'no history: the current track restarts');

  assert.equal(me.skip().index, 1);
  await flush();
  assert.equal(me.skip().index, 2);
  await flush();
  assert.equal(me.previous().index, 1);
  await flush();
  assert.equal(me.previous().index, 0);
  await flush();
  assert.equal(me.previous().index, 0);
  await flush();
  assert.deepEqual(audio.opened, ['id-one', 'id-one', 'id-two', 'id-three', 'id-two', 'id-one', 'id-one']);
});

test('a track that cannot be opened is skipped; if none can be, play fails and leaves voice', async (t) => {
  done(t);
  const { me, guildA, voice, exits } = setup({ exitWhenDone: true });
  seatVoice(guildA, OWNER, A1);

  const state = await me.play(songs('bad', 'good'));
  assert.equal(state.index, 1);

  await assert.rejects(me.play(songs('bad', 'bad')), /No YouTube match/);
  assert.equal(me.state().active, false);
  assert.equal(voice.connections.at(-1).destroyed, true);
  assert.deepEqual(exits, [0], 'a failed start with nothing playing ends a bot started for this play');
});

test('tracks play in order, and the play ends after the last one finishes', async (t) => {
  done(t);
  const { me, guildA, voice, audio, exits } = setup({ exitWhenDone: true });
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one', 'two'));
  const [player] = voice.players;

  player.finishTrack();
  await flush();
  assert.deepEqual(audio.opened, ['id-one', 'id-two']);
  assert.equal(me.state().index, 1);
  assert.deepEqual(exits, []);

  player.finishTrack();
  await flush();
  assert.equal(me.state().active, false);
  assert.equal(voice.connections[0].destroyed, true);
  assert.deepEqual(audio.stopped.sort(), ['id-one', 'id-two']);
  assert.deepEqual(exits, [0], 'BOT_EXIT_WHEN_DONE exits with code 0');
});

test('without BOT_EXIT_WHEN_DONE the bot stays up after a play ends', async (t) => {
  done(t);
  const { me, guildA, voice, exits } = setup({ exitWhenDone: false });
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one'));
  voice.players[0].finishTrack();
  await flush();
  assert.equal(me.state().active, false);
  assert.deepEqual(exits, []);
});

test('stop ends the play and exits when asked to; every other command is no_play afterwards', async (t) => {
  done(t);
  const { me, guildA, voice, exits } = setup({ exitWhenDone: true });
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one', 'two'));

  assert.equal(me.stop().active, false);
  await flush();
  assert.equal(voice.connections[0].destroyed, true);
  assert.deepEqual(exits, [0]);
  for (const command of ['pause', 'resume', 'skip', 'previous', 'stop']) {
    assert.throws(() => me[command](), (error) => error.code === 'no_play', command);
  }
});

test('a second play replaces the first without ending the process', async (t) => {
  done(t);
  const { me, guildA, guildB, voice, exits } = setup({ exitWhenDone: true });
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one', 'two'));

  guildA.voiceStates.cache.delete(OWNER);
  seatVoice(guildB, OWNER, B1);
  const state = await me.play(songs('x', 'y', 'z'), 2);

  assert.equal(state.guildId, B);
  assert.equal(state.track.title, 'z');
  assert.equal(voice.connections[0].destroyed, true, 'the old server connection is closed');
  assert.deepEqual(exits, []);
});

test('pause for one minute ends the play; resume cancels the limit', async (t) => {
  done(t);
  const { me, guildA, voice, exits } = setup({ exitWhenDone: true });
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one'));

  assert.equal(me.pause().paused, true);
  mock.timers.tick(PAUSE_LIMIT_MS - 1);
  assert.equal(me.state().active, true);
  assert.equal(me.resume().paused, false);
  mock.timers.tick(PAUSE_LIMIT_MS * 2);
  assert.equal(me.state().active, true, 'resuming cancelled the limit');

  me.pause();
  mock.timers.tick(PAUSE_LIMIT_MS - 1);
  assert.equal(me.state().active, true);
  mock.timers.tick(1);
  await flush();
  assert.equal(me.state().active, false);
  assert.equal(voice.connections[0].destroyed, true);
  assert.deepEqual(exits, [0]);
});

test('owner moves to another channel of the same server: the connection rejoins, the player is untouched', async (t) => {
  done(t);
  const { me, client, guildA, voice, audio } = setup();
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one', 'two'));
  const [connection] = voice.connections;
  const [player] = voice.players;

  setVoice(client, guildA, OWNER, A2);
  await flush();

  assert.deepEqual(connection.rejoined, [{ channelId: A2 }]);
  assert.equal(connection.destroyed, false);
  assert.equal(voice.connections.length, 1);
  assert.equal(player.stopCalls, 0, 'the song is not stopped');
  assert.equal(player.state.status, AudioPlayerStatus.Playing);
  assert.deepEqual(audio.stopped, []);
  const state = me.state();
  assert.equal(state.channelId, A2);
  assert.equal(state.index, 0);
});

test('owner moves to another server the bot is in: the same player moves to the new connection', async (t) => {
  done(t);
  const { me, client, guildA, guildB, voice, audio } = setup();
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one', 'two'));
  const [oldConnection] = voice.connections;
  const [player] = voice.players;

  setVoice(client, guildB, OWNER, B1);
  setVoice(client, guildA, OWNER, null);
  await flush();

  assert.equal(voice.connections.length, 2);
  const newConnection = voice.connections[1];
  assert.equal(newConnection.config.guildId, B);
  assert.equal(newConnection.config.channelId, B1);
  assert.deepEqual(newConnection.subscribed, [player], 'the same audio player is re-subscribed');
  assert.equal(oldConnection.destroyed, true);
  assert.equal(voice.players.length, 1, 'no new player was made');
  assert.equal(player.stopCalls, 0);
  assert.deepEqual(audio.stopped, []);
  assert.equal(player.state.status, AudioPlayerStatus.Playing);
  const state = me.state();
  assert.equal(state.guildId, B);
  assert.equal(state.channelId, B1);

  player.finishTrack();
  await flush();
  assert.equal(me.state().index, 1, 'the next track continues in the new server');
  assert.deepEqual(audio.opened, ['id-one', 'id-two']);
});

test('owner leaves voice: pause and wait 15 s; coming back in time follows and resumes', async (t) => {
  done(t);
  const { me, client, guildA, voice } = setup();
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one'));
  const [player] = voice.players;

  setVoice(client, guildA, OWNER, null);
  await flush();
  assert.equal(player.state.status, AudioPlayerStatus.Paused);
  assert.equal(me.state().paused, true);
  mock.timers.tick(OWNER_WAIT_MS - 1);
  assert.equal(me.state().active, true);

  setVoice(client, guildA, OWNER, A2);
  await flush();
  assert.equal(voice.connections[0].rejoined.length, 1);
  assert.equal(player.state.status, AudioPlayerStatus.Playing, 'playback resumed');
  assert.equal(me.state().paused, false);

  mock.timers.tick(OWNER_WAIT_MS * 4);
  assert.equal(me.state().active, true, 'the wait timer was cancelled');
});

test('owner does not come back within 15 s: the play ends and the bot leaves', async (t) => {
  done(t);
  const { me, client, guildA, voice, exits } = setup({ exitWhenDone: true });
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one'));

  setVoice(client, guildA, OWNER, null);
  await flush();
  mock.timers.tick(OWNER_WAIT_MS - 1);
  assert.equal(me.state().active, true);
  mock.timers.tick(1);
  await flush();

  assert.equal(me.state().active, false);
  assert.equal(voice.connections[0].destroyed, true);
  assert.deepEqual(exits, [0]);
});

test('owner moves into a server without the bot: same wait, then the play ends', async (t) => {
  done(t);
  const { me, client, guildA, guildC, voice } = setup();
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one'));

  setVoice(client, guildA, OWNER, null);
  setVoice(client, guildC, OWNER, '300000000000000009');
  await flush();
  assert.equal(voice.players[0].state.status, AudioPlayerStatus.Paused);
  mock.timers.tick(OWNER_WAIT_MS);
  await flush();
  assert.equal(me.state().active, false);
});

test('a user pause is not undone when the owner returns from a wait', async (t) => {
  done(t);
  const { me, client, guildA, voice } = setup();
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one'));
  me.pause();

  setVoice(client, guildA, OWNER, null);
  await flush();
  setVoice(client, guildA, OWNER, A1);
  await flush();

  assert.equal(voice.players[0].state.status, AudioPlayerStatus.Paused);
  assert.equal(me.state().paused, true);
});

test('everyone, owner included, gone from the channel ends the play', async (t) => {
  done(t);
  const { me, client, guildA, voice, logs } = setup();
  seatVoice(guildA, OWNER, A1);
  seatVoice(guildA, FRIEND, A1);
  await me.play(songs('one'));

  guildA.voiceStates.cache.delete(OWNER);
  setVoice(client, guildA, FRIEND, null);
  await flush();

  assert.equal(me.state().active, false);
  assert.equal(voice.connections[0].destroyed, true);
  assert.ok(logs.some((line) => line.includes('everyone left the channel')));
});

test('being kicked from voice ends the play', async (t) => {
  done(t);
  const { me, client, guildA, voice, exits } = setup({ exitWhenDone: true });
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one'));

  setVoice(client, guildA, BOT, null);
  await flush();
  assert.equal(me.state().active, false);
  assert.equal(voice.connections[0].destroyed, true);
  assert.deepEqual(exits, [0]);
});

test('abort ends a play without exiting the process', async (t) => {
  done(t);
  const { me, guildA, voice, exits } = setup({ exitWhenDone: true });
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one'));
  me.abort('Moodify closed');
  assert.equal(me.state().active, false);
  assert.equal(voice.connections[0].destroyed, true);
  assert.deepEqual(exits, []);
});

test('each started track is announced in the channel chosen for the server it plays in', async (t) => {
  done(t);
  const announced = [];
  const { me, guildA, voice } = setup({ announced });
  seatVoice(guildA, OWNER, A1);
  const TEXT_A = '400000000000000001';

  await me.play(songs('bad', 'one', 'two'), 0, { [A]: TEXT_A, [B]: '400000000000000002' });
  assert.deepEqual(announced, [[A, TEXT_A, 'one', 'id-one']], 'a track that could not start is not announced');

  voice.players[0].finishTrack();
  await flush();
  assert.deepEqual(announced.at(-1), [A, TEXT_A, 'two', 'id-two']);
});

test('the colour sent with the play reaches every message', async (t) => {
  done(t);
  const announced = [];
  const { me, guildA } = setup({ announced });
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one'), 0, { [A]: '400000000000000001' }, 0xf4c2c2);
  assert.equal(announced[0][4], 0xf4c2c2);
});

test('no channel chosen for the server: nothing is announced', async (t) => {
  done(t);
  const announced = [];
  const { me, guildA } = setup({ announced });
  seatVoice(guildA, OWNER, A1);
  await me.play(songs('one'), 0, { [B]: '400000000000000002' });
  await me.play(songs('two'));
  assert.deepEqual(announced, []);
});
