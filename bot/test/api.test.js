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

const dir = mkdtempSync(join(tmpdir(), 'moodify-bot-api-'));
const pairing = new PairingStore({ file: join(dir, 'pairing.json') });
const server = createServer(createApiHandler({ pairing, controller, allowedGuildIds: new Set([ALLOWED]) }));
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

test('status answers paired apps only', async () => {
  assert.equal((await call('GET', '/status')).status, 200);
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

test('unpair revokes the calling token', async () => {
  assert.equal((await call('POST', '/unpair', { body: {} })).json.revoked, true);
  assert.equal((await call('GET', '/guilds')).status, 401);
});
