import assert from 'node:assert/strict';
import { test } from 'node:test';
import { createAnnouncer, nowPlayingMessage } from '../src/announce.js';
import { parseAnnounceChannels, parseAnnounceColor, ValidationError } from '../src/validate.js';

const GUILD = '200000000000000001';
const TEXT = '400000000000000001';
const VOICE = '400000000000000002';

test('the message names and links the song, escaped, mentioning nobody', () => {
  const message = nowPlayingMessage({ title: 'Kailan?', artist: 'Maki' }, 'abcdefghijk');
  assert.equal(message.embeds[0].description,
    'Started playing [**Kailan? by Maki**](https://www.youtube.com/watch?v=abcdefghijk)');
  assert.deepEqual(message.allowedMentions, { parse: [] });
  assert.equal(message.embeds[0].color, 0xf4c2c2, 'baby pink unless Moodify sends a colour');
  assert.equal(nowPlayingMessage({ title: 'x' }, '', 0x123456).embeds[0].color, 0x123456);
  assert.equal(nowPlayingMessage({ title: '*Live* [x]', artist: '' }, '').embeds[0].description,
    'Started playing **\\*Live\\* \\[x\\]**');
});

function fakeGuildWith(channels) {
  return { guilds: { cache: new Map([[GUILD, { channels: { cache: new Map(channels.map((c) => [c.id, c])) } }]]) } };
}

test('announce posts once per track and warns once about an unusable channel', async () => {
  const sent = [];
  const logs = [];
  const client = fakeGuildWith([
    { id: TEXT, name: 'music', isTextBased: () => true, send: async (message) => { sent.push(message); } },
    { id: VOICE, name: 'Lounge', isTextBased: () => false },
  ]);
  const announce = createAnnouncer({ client, log: (line) => logs.push(line) });

  await announce(GUILD, TEXT, { title: 'Song', artist: 'Band' }, 'abcdefghijk');
  assert.equal(sent.length, 1);
  await announce(GUILD, VOICE, { title: 'Song', artist: 'Band' }, '');
  await announce(GUILD, VOICE, { title: 'Song', artist: 'Band' }, '');
  await announce('200000000000000009', TEXT, { title: 'Song', artist: 'Band' }, '');
  assert.equal(sent.length, 1, 'other servers and voice channels get nothing');
  assert.equal(logs.length, 2);
});

test('a refused send is logged, never thrown', async () => {
  const logs = [];
  const client = fakeGuildWith([
    { id: TEXT, name: 'music', isTextBased: () => true, send: async () => { throw new Error('Missing Permissions'); } },
  ]);
  const announce = createAnnouncer({ client, log: (line) => logs.push(line) });
  await announce(GUILD, TEXT, { title: 'Song', artist: '' }, '');
  assert.match(logs[0], /Missing Permissions/);
});

test('announceColor is an RGB number or absent', () => {
  assert.equal(parseAnnounceColor(undefined), null);
  assert.equal(parseAnnounceColor(0xf4c2c2), 0xf4c2c2);
  assert.throws(() => parseAnnounceColor('#f4c2c2'), ValidationError);
  assert.throws(() => parseAnnounceColor(0x1000000), ValidationError);
});

test('announceChannels must map server ids to channel ids', () => {
  assert.deepEqual(parseAnnounceChannels(undefined), {});
  assert.deepEqual(parseAnnounceChannels({ [GUILD]: TEXT }), { [GUILD]: TEXT });
  assert.throws(() => parseAnnounceChannels([]), ValidationError);
  assert.throws(() => parseAnnounceChannels({ [GUILD]: 'general' }), ValidationError);
  assert.throws(() => parseAnnounceChannels({ nope: TEXT }), ValidationError);
});
