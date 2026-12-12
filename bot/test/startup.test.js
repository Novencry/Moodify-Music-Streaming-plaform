import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { test } from 'node:test';
import { describeLoginFailure, exitOnRevokedToken, loginOnce } from '../src/startup.js';

test('an invalid token exits once with a clear message and no retry', async () => {
  let attempts = 0;
  const exits = [];
  const logs = [];
  const client = { login: async () => { attempts += 1; const e = new Error('An invalid token was provided.'); e.code = 'TokenInvalid'; throw e; } };
  const ok = await loginOnce({ client, token: 'bad', exit: (c) => exits.push(c), log: (m) => logs.push(m) });
  assert.equal(ok, false);
  assert.equal(attempts, 1);
  assert.deepEqual(exits, [1]);
  assert.match(logs[0], /DISCORD_BOT_TOKEN/);
});

test('a good login does not exit', async () => {
  const exits = [];
  assert.equal(await loginOnce({ client: { login: async () => 'tok' }, token: 't', exit: (c) => exits.push(c), log: () => {} }), true);
  assert.deepEqual(exits, []);
});

test('a token revoked while running stops the bot', () => {
  const client = new EventEmitter();
  const exits = [];
  exitOnRevokedToken({ client, exit: (c) => exits.push(c), log: () => {} });
  client.emit('shardDisconnect', { code: 1006 });
  assert.deepEqual(exits, [], 'normal drops reconnect');
  client.emit('shardDisconnect', { code: 4004 });
  assert.deepEqual(exits, [1]);
});

test('other failures still say what happened', () => {
  assert.match(describeLoginFailure(new Error('getaddrinfo ENOTFOUND')), /ENOTFOUND/);
  assert.match(describeLoginFailure({ code: 'DisallowedIntents' }), /intents/);
});
