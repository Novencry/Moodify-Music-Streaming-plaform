import assert from 'node:assert/strict';
import { test } from 'node:test';
import { ConfigError, loadConfig } from '../src/config.js';

const GUILD = '123456789012345678';

test('refuses to start without a bot token', () => {
  assert.throws(() => loadConfig({ ALLOWED_GUILD_IDS: GUILD }), ConfigError);
  assert.throws(() => loadConfig({ DISCORD_BOT_TOKEN: '  ', ALLOWED_GUILD_IDS: GUILD }), ConfigError);
});

test('an empty allowlist starts in setup mode, acting in no server', () => {
  assert.equal(loadConfig({ DISCORD_BOT_TOKEN: 't' }).allowedGuildIds.size, 0);
  assert.equal(loadConfig({ DISCORD_BOT_TOKEN: 't', ALLOWED_GUILD_IDS: ' , ' }).allowedGuildIds.size, 0);
});

test('rejects malformed guild ids', () => {
  assert.throws(() => loadConfig({ DISCORD_BOT_TOKEN: 't', ALLOWED_GUILD_IDS: `${GUILD},abc` }), /"abc"/);
});

test('defaults to localhost only', () => {
  const config = loadConfig({ DISCORD_BOT_TOKEN: 't', ALLOWED_GUILD_IDS: ` ${GUILD} ,223456789012345678` });
  assert.equal(config.host, '127.0.0.1');
  assert.equal(config.port, 7837);
  assert.deepEqual([...config.allowedGuildIds], [GUILD, '223456789012345678']);
});

test('rejects a bad port', () => {
  assert.throws(() => loadConfig({ DISCORD_BOT_TOKEN: 't', ALLOWED_GUILD_IDS: GUILD, BOT_PORT: '99999' }), /BOT_PORT/);
});
