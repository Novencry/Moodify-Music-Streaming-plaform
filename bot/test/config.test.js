import assert from 'node:assert/strict';
import { test } from 'node:test';
import { ConfigError, isGuildAllowed, loadConfig } from '../src/config.js';

const GUILD = '123456789012345678';

test('refuses to start without a bot token', () => {
  assert.throws(() => loadConfig({ ALLOWED_GUILD_IDS: GUILD }), ConfigError);
  assert.throws(() => loadConfig({ DISCORD_BOT_TOKEN: '  ', ALLOWED_GUILD_IDS: GUILD }), ConfigError);
});

test('an empty allowlist allows every server; a non-empty one restricts', () => {
  for (const env of [{}, { ALLOWED_GUILD_IDS: ' , ' }]) {
    const { allowedGuildIds } = loadConfig({ DISCORD_BOT_TOKEN: 't', ...env });
    assert.equal(allowedGuildIds.size, 0);
    assert.equal(isGuildAllowed(allowedGuildIds, GUILD), true);
    assert.equal(isGuildAllowed(allowedGuildIds, '999999999999999999'), true);
  }
  const { allowedGuildIds } = loadConfig({ DISCORD_BOT_TOKEN: 't', ALLOWED_GUILD_IDS: GUILD });
  assert.equal(isGuildAllowed(allowedGuildIds, GUILD), true);
  assert.equal(isGuildAllowed(allowedGuildIds, '999999999999999999'), false);
});

test('owner, Moodify pid and exit-when-done are optional and validated', () => {
  const base = { DISCORD_BOT_TOKEN: 't' };
  const plain = loadConfig(base);
  assert.equal(plain.ownerUserId, null);
  assert.equal(plain.moodifyPid, null);
  assert.equal(plain.exitWhenDone, false);

  const set = loadConfig({ ...base, OWNER_USER_ID: ` ${GUILD} `, MOODIFY_PID: '4242', BOT_EXIT_WHEN_DONE: '1' });
  assert.equal(set.ownerUserId, GUILD);
  assert.equal(set.moodifyPid, 4242);
  assert.equal(set.exitWhenDone, true);
  assert.equal(loadConfig({ ...base, BOT_EXIT_WHEN_DONE: '0' }).exitWhenDone, false);

  assert.throws(() => loadConfig({ ...base, OWNER_USER_ID: 'me' }), /OWNER_USER_ID/);
  for (const pid of ['abc', '0', '-5', '1.5']) {
    assert.throws(() => loadConfig({ ...base, MOODIFY_PID: pid }), /MOODIFY_PID/, pid);
  }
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
