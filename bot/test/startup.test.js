import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { test } from 'node:test';
import { describeLoginFailure, exitOnRevokedToken, exitOnServerError, isLoopbackHost, loginOnce, warnIfExposed } from '../src/startup.js';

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

test('a taken port logs one clear line, destroys the client, then exits non-zero', async () => {
  const order = [];
  const server = new EventEmitter();
  const client = { destroy: async () => { order.push('destroy'); } };
  const logs = [];
  exitOnServerError({ server, client, port: 7837, exit: (c) => order.push(`exit ${c}`), log: (m) => logs.push(m) });
  const error = Object.assign(new Error('listen EADDRINUSE: address already in use 127.0.0.1:7837'), { code: 'EADDRINUSE' });
  server.emit('error', error);
  await new Promise((resolve) => setImmediate(resolve));
  assert.deepEqual(logs, ['[api] port 7837 is already in use: is the bot already running?']);
  assert.deepEqual(order, ['destroy', 'exit 1']);
});

test('other listen errors also exit non-zero, even if destroy fails', async () => {
  const server = new EventEmitter();
  const exits = [];
  const logs = [];
  exitOnServerError({
    server,
    client: { destroy: async () => { throw new Error('boom'); } },
    port: 7837,
    exit: (c) => exits.push(c),
    log: (m) => logs.push(m),
  });
  server.on('error', () => {});
  server.emit('error', Object.assign(new Error('listen EACCES'), { code: 'EACCES' }));
  await new Promise((resolve) => setImmediate(resolve));
  assert.match(logs[0], /could not start the HTTP server: listen EACCES/);
  assert.deepEqual(exits, [1]);
});

test('a non-loopback bind logs a network exposure warning, loopback stays quiet', () => {
  for (const host of ['127.0.0.1', '::1', '[::1]', 'localhost', 'LOCALHOST']) assert.ok(isLoopbackHost(host), host);
  const logs = [];
  assert.equal(warnIfExposed({ host: '127.0.0.1', port: 7837, log: (m) => logs.push(m) }), false);
  assert.deepEqual(logs, []);
  assert.equal(warnIfExposed({ host: '0.0.0.0', port: 7837, log: (m) => logs.push(m) }), true);
  assert.equal(logs.length, 1);
  assert.match(logs[0], /reachable from the network/);
  assert.match(logs[0], /127\.0\.0\.1:7837:7837/);
});
