import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { createServer } from 'node:http';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { after, before, test } from 'node:test';
import { createApiHandler } from '../src/api.js';
import { BotError } from '../src/errors.js';
import { PairingStore } from '../src/pairing.js';

const ALLOWED = '111111111111111111';
const OTHER = '222222222222222222';
const CHANNEL = '333333333333333333';
const OWNER = '444444444444444444';

const calls = [];
const controller = {
  listChannels: (guildId) => (guildId === ALLOWED ? [{ id: CHANNEL, name: 'General' }] : []),
  listGuilds: () => [{ id: ALLOWED, name: 'Home', voiceChannels: [{ id: CHANNEL, name: 'General' }] }],
  join: async (guildId, channelId) => { calls.push(['join', guildId, channelId]); },
  play: async (guildId, track) => {
    if (track.title === 'fail') throw new BotError('No YouTube match for "fail".');
    calls.push(['play', guildId, track]);
  },
  enqueue: (guildId, track) => calls.push(['queue', guildId, track]),
  pause: (guildId) => calls.push(['pause', guildId]),
  resume: (guildId) => calls.push(['resume', guildId]),
  skip: async (guildId) => calls.push(['skip', guildId]),
  leave: (guildId) => calls.push(['leave', guildId]),
  state: (guildId) => ({ guildId, connected: true, status: 'idle', nowPlaying: null, queueLength: 0 }),
};

const meCalls = [];
const meState = { active: true, paused: false, guildId: ALLOWED, guildName: 'Home', channelId: CHANNEL, channelName: 'General', index: 0, total: 2, track: { title: 'Song', artist: 'Band' } };
let ownerKnown = true;
const me = {
  ownerStatus: () => ({ ownerKnown, ownerId: ownerKnown ? OWNER : null }),
  state: () => meState,
  play: async (tracks, startIndex, _channels, _color, shuffle) => {
    meCalls.push(['play', tracks, startIndex, shuffle]);
    if (tracks[0].title === 'unknown') throw new BotError('who?', { code: 'owner_unknown' });
    if (tracks[0].title === 'novoice') {
      throw new BotError('Join a voice channel in a server the bot is in.', { code: 'not_in_voice', details: { inviteUrl: 'https://discord.com/oauth2/authorize?client_id=1' } });
    }
    return meState;
  },
  pause: () => { meCalls.push(['pause']); return meState; },
  resume: () => { meCalls.push(['resume']); return meState; },
  skip: () => { meCalls.push(['skip']); return meState; },
  previous: () => { throw new BotError('Nothing is playing.', { code: 'no_play' }); },
  stop: () => { meCalls.push(['stop']); return { ...meState, active: false }; },
  setShuffle: (on) => { meCalls.push(['shuffle', on]); return { ...meState, shuffle: on }; },
  jumpTo: (trackIndex) => { meCalls.push(['jump', trackIndex]); return { ...meState, trackIndex }; },
};

const dir = mkdtempSync(join(tmpdir(), 'moodify-bot-api-'));
const pairing = new PairingStore({ file: join(dir, 'pairing.json') });
const server = createServer(createApiHandler({ pairing, controller, me, allowedGuildIds: new Set([ALLOWED]) }));
let base;
let token;

before(async () => {
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  base = `http://127.0.0.1:${server.address().port}`;
});
after(() => {
  server.close();
  rmSync(dir, { recursive: true, force: true });
});

async function call(method, path, { body, auth = token, headers = {} } = {}) {
  const res = await fetch(base + path, {
    method,
    headers: {
      ...(body !== undefined ? { 'Content-Type': 'application/json' } : {}),
      ...(auth ? { Authorization: `Bearer ${auth}` } : {}),
      ...headers,
    },
    body: body !== undefined ? JSON.stringify(body) : undefined,
  });
  return { status: res.status, json: await res.json() };
}

test('pairing hands out a token for the current code only', async () => {
  const wrong = await call('POST', '/pair', { body: { code: 'nope' }, auth: '' });
  assert.equal(wrong.status, 401);
  const ok = await call('POST', '/pair', { body: { code: pairing.issueCode() }, auth: '' });
  assert.equal(ok.status, 200);
  token = ok.json.token;
  assert.ok(token);
});

test('too many wrong pairing codes answer 429', async () => {
  const limited = new PairingStore({ file: join(dir, 'limited.json') });
  const limitedServer = createServer(createApiHandler({ pairing: limited, controller, me, allowedGuildIds: new Set([ALLOWED]) }));
  await new Promise((resolve) => limitedServer.listen(0, '127.0.0.1', resolve));
  try {
    const url = `http://127.0.0.1:${limitedServer.address().port}/pair`;
    const post = (code) => fetch(url, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ code }) });
    limited.issueCode();
    for (let i = 0; i < 5; i += 1) assert.equal((await post('nope')).status, 401);
    const refused = await post('nope');
    assert.equal(refused.status, 429);
    assert.ok((await refused.json()).retryAfterSec > 0);
  } finally {
    limitedServer.close();
  }
});

test('status answers paired apps only and says whether the owner is known', async () => {
  const known = await call('GET', '/status');
  assert.equal(known.status, 200);
  assert.deepEqual(known.json, { ok: true, ownerKnown: true, ownerId: OWNER });
  ownerKnown = false;
  assert.deepEqual((await call('GET', '/status')).json, { ok: true, ownerKnown: false, ownerId: null });
  ownerKnown = true;
  assert.equal((await call('GET', '/status', { auth: 'bogus' })).status, 401);
});

test('commands need the pairing token', async () => {
  assert.equal((await call('GET', '/guilds', { auth: '' })).status, 401);
  assert.equal((await call('GET', '/guilds', { auth: 'bogus' })).status, 401);
  const ok = await call('GET', '/guilds');
  assert.equal(ok.status, 200);
  assert.equal(ok.json.guilds[0].id, ALLOWED);
});

test('browser-origin requests are refused', async () => {
  const res = await call('GET', '/guilds', { headers: { Origin: 'https://evil.example' } });
  assert.equal(res.status, 403);
});

test('guilds outside the allowlist are refused before reaching Discord', async () => {
  calls.length = 0;
  for (const [path, body] of [
    ['/join', { guildId: OTHER, channelId: CHANNEL }],
    ['/play', { guildId: OTHER, track: { youtubeId: 'dQw4w9WgXcQ' } }],
    ['/pause', { guildId: OTHER }],
    ['/leave', { guildId: OTHER }],
  ]) {
    assert.equal((await call('POST', path, { body })).status, 403, path);
  }
  assert.equal((await call('GET', `/state?guildId=${OTHER}`)).status, 403);
  assert.equal((await call('GET', `/channels?guildId=${OTHER}`)).status, 403);
  assert.equal((await call('GET', `/nowplaying?guildId=${OTHER}`)).status, 403);
  assert.deepEqual(calls, []);
});

test('each command reaches the controller with validated input', async () => {
  calls.length = 0;
  const track = { youtubeId: 'dQw4w9WgXcQ', title: 'Song', artist: 'Band', durationSec: 213 };
  assert.equal((await call('POST', '/join', { body: { guildId: ALLOWED, channelId: CHANNEL } })).status, 200);
  assert.equal((await call('POST', '/play', { body: { guildId: ALLOWED, track } })).status, 200);
  assert.equal((await call('POST', '/queue', { body: { guildId: ALLOWED, track } })).status, 200);
  for (const command of ['pause', 'resume', 'skip', 'leave']) {
    assert.equal((await call('POST', `/${command}`, { body: { guildId: ALLOWED } })).status, 200, command);
  }
  const channels = await call('GET', `/channels?guildId=${ALLOWED}`);
  assert.deepEqual(channels.json.channels, [{ id: CHANNEL, name: 'General' }]);
  assert.equal((await call('GET', `/nowplaying?guildId=${ALLOWED}`)).json.guildId, ALLOWED);
  const state = await call('GET', `/state?guildId=${ALLOWED}`);
  assert.equal(state.json.guildId, ALLOWED);
  assert.deepEqual(calls.map((c) => c[0]), ['join', 'play', 'queue', 'pause', 'resume', 'skip', 'leave']);
  assert.deepEqual(calls[1][2], track);
});

test('bad input is a 400 and never reaches the controller', async () => {
  calls.length = 0;
  const cases = [
    ['/join', { guildId: ALLOWED, channelId: 'x' }],
    ['/play', { guildId: ALLOWED, track: { youtubeId: '-o /tmp/x' } }],
    ['/play', { guildId: ALLOWED }],
    ['/play', { guildId: 'abc', track: { title: 't' } }],
  ];
  for (const [path, body] of cases) assert.equal((await call('POST', path, { body })).status, 400, JSON.stringify(body));
  assert.deepEqual(calls, []);
});

test('non-JSON, oversized and unknown requests are rejected', async () => {
  const text = await fetch(`${base}/pause`, {
    method: 'POST',
    headers: { Authorization: `Bearer ${token}`, 'Content-Type': 'text/plain' },
    body: 'x',
  });
  assert.equal(text.status, 415);
  const big = await call('POST', '/play', { body: { guildId: ALLOWED, track: { title: 'x'.repeat(20000) } } });
  assert.equal(big.status, 413);
  assert.equal((await call('GET', '/nope')).status, 404);
});

test('expected bot failures come back as 409 with a readable message', async () => {
  const res = await call('POST', '/play', { body: { guildId: ALLOWED, track: { title: 'fail' } } });
  assert.equal(res.status, 409);
  assert.match(res.json.error, /No YouTube match/);
});

test('with an empty allowlist every server is allowed', async () => {
  const open = new PairingStore({ file: join(dir, 'open.json') });
  const openServer = createServer(createApiHandler({ pairing: open, controller, me, allowedGuildIds: new Set() }));
  await new Promise((resolve) => openServer.listen(0, '127.0.0.1', resolve));
  try {
    const url = `http://127.0.0.1:${openServer.address().port}`;
    const paired = await fetch(`${url}/pair`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ code: open.issueCode() }),
    });
    const auth = { Authorization: `Bearer ${(await paired.json()).token}` };
    calls.length = 0;
    const join = await fetch(`${url}/join`, {
      method: 'POST',
      headers: { ...auth, 'Content-Type': 'application/json' },
      body: JSON.stringify({ guildId: OTHER, channelId: CHANNEL }),
    });
    assert.equal(join.status, 200);
    assert.deepEqual(calls, [['join', OTHER, CHANNEL]]);
    assert.equal((await fetch(`${url}/state?guildId=${OTHER}`, { headers: auth })).status, 200);
  } finally {
    openServer.close();
  }
});

test('me routes need the pairing token and refuse browser origins', async () => {
  assert.equal((await call('GET', '/me/state', { auth: '' })).status, 401);
  assert.equal((await call('POST', '/me/pause', { body: {}, auth: 'bogus' })).status, 401);
  assert.equal((await call('GET', '/me/state', { headers: { Origin: 'https://evil.example' } })).status, 403);
});

test('me play validates tracks and startIndex, then reaches the me service', async () => {
  meCalls.length = 0;
  const track = { youtubeId: 'dQw4w9WgXcQ', title: 'Song', artist: 'Band', durationSec: 213 };
  const ok = await call('POST', '/me/play', { body: { tracks: [track, { title: 'Other' }], startIndex: 1 } });
  assert.equal(ok.status, 200);
  assert.deepEqual(ok.json, meState);
  assert.equal((await call('POST', '/me/play', { body: { tracks: [track] } })).status, 200);
  assert.deepEqual(meCalls.map((c) => [c[0], c[2]]), [['play', 1], ['play', 0]]);
  assert.deepEqual(meCalls[0][1][0], track);

  meCalls.length = 0;
  for (const body of [
    {},
    { tracks: [] },
    { tracks: 'x' },
    { tracks: Array.from({ length: 201 }, () => track) },
    { tracks: [{ youtubeId: '-o /tmp/x' }] },
    { tracks: [track], startIndex: 1 },
    { tracks: [track], startIndex: -1 },
    { tracks: [track], startIndex: 'one' },
    { tracks: [track], shuffle: 'yes' },
  ]) {
    assert.equal((await call('POST', '/me/play', { body })).status, 400, JSON.stringify(body).slice(0, 80));
  }
  assert.deepEqual(meCalls, []);
});

test('me play passes shuffle on; me/shuffle toggles it and checks its body', async () => {
  meCalls.length = 0;
  assert.equal((await call('POST', '/me/play', { body: { tracks: [{ title: 'A' }], shuffle: true } })).status, 200);
  assert.equal(meCalls[0][3], true);
  const on = await call('POST', '/me/shuffle', { body: { on: true } });
  assert.equal(on.status, 200);
  assert.equal(on.json.shuffle, true);
  assert.equal((await call('POST', '/me/shuffle', { body: { on: 'off' } })).status, 400);
  assert.deepEqual(meCalls.slice(1), [['shuffle', true]]);

  meCalls.length = 0;
  assert.equal((await call('POST', '/me/jump', { body: { trackIndex: 3 } })).json.trackIndex, 3);
  for (const trackIndex of [-1, 1.5, '3', undefined]) {
    assert.equal((await call('POST', '/me/jump', { body: { trackIndex } })).status, 400);
  }
  assert.deepEqual(meCalls, [['jump', 3]]);
});

test('me play takes a full 200-track list that would not fit the normal body limit', async () => {
  const tracks = Array.from({ length: 200 }, (_, i) => ({
    youtubeId: 'dQw4w9WgXcQ',
    title: `Song number ${i} ${'t'.repeat(100)}`,
    artist: 'a'.repeat(100),
    durationSec: 200,
  }));
  assert.ok(JSON.stringify({ tracks }).length > 16 * 1024);
  assert.equal((await call('POST', '/me/play', { body: { tracks } })).status, 200);
});

test('me play failures are 409 with a code and extra fields', async () => {
  const unknown = await call('POST', '/me/play', { body: { tracks: [{ title: 'unknown' }] } });
  assert.equal(unknown.status, 409);
  assert.deepEqual(unknown.json, { error: 'who?', code: 'owner_unknown' });
  const novoice = await call('POST', '/me/play', { body: { tracks: [{ title: 'novoice' }] } });
  assert.equal(novoice.status, 409);
  assert.deepEqual(novoice.json, {
    error: 'Join a voice channel in a server the bot is in.',
    code: 'not_in_voice',
    inviteUrl: 'https://discord.com/oauth2/authorize?client_id=1',
  });
});

test('me pause, resume, skip, previous, stop and state', async () => {
  meCalls.length = 0;
  for (const command of ['pause', 'resume', 'skip']) {
    const res = await call('POST', `/me/${command}`, { body: {} });
    assert.equal(res.status, 200, command);
    assert.equal(res.json.active, true);
  }
  assert.equal((await call('POST', '/me/stop', { body: {} })).json.active, false);
  assert.deepEqual(meCalls.map((c) => c[0]), ['pause', 'resume', 'skip', 'stop']);

  const none = await call('POST', '/me/previous', { body: {} });
  assert.equal(none.status, 409);
  assert.equal(none.json.code, 'no_play');

  const state = await call('GET', '/me/state');
  assert.equal(state.status, 200);
  assert.deepEqual(Object.keys(state.json), ['active', 'paused', 'guildId', 'guildName', 'channelId', 'channelName', 'index', 'total', 'track']);
});

test('unpair revokes the calling token', async () => {
  assert.equal((await call('POST', '/unpair', { body: {} })).json.revoked, true);
  assert.equal((await call('GET', '/guilds')).status, 401);
});
