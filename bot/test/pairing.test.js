import assert from 'node:assert/strict';
import { mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { after, test } from 'node:test';
import { RateLimitError } from '../src/errors.js';
import { ATTEMPT_WINDOW_MS, MAX_WRONG_ATTEMPTS, PairingStore } from '../src/pairing.js';

const dir = mkdtempSync(join(tmpdir(), 'moodify-bot-pairing-'));
after(() => rmSync(dir, { recursive: true, force: true }));

test('a pairing code works once and the token persists as a hash', () => {
  const file = join(dir, 'a', 'pairing.json');
  const store = new PairingStore({ file });
  assert.equal(store.pair('000000'), null, 'no code issued yet');
  const code = store.issueCode();
  assert.match(code, /^\d{6}$/);
  const token = store.pair(code);
  assert.ok(token && token.length >= 40);
  assert.equal(store.pair(code), null, 'code is spent');
  assert.ok(store.verify(token));
  assert.ok(!store.verify('wrong'));
  assert.ok(!store.verify(''));

  const saved = readFileSync(file, 'utf8');
  assert.ok(!saved.includes(token), 'raw token is never written');
  assert.ok(new PairingStore({ file }).verify(token), 'reloads from disk');
});

test('wrong codes are rate limited per minute, the code survives and pairing recovers', () => {
  let now = 0;
  const store = new PairingStore({ file: join(dir, 'b.json'), now: () => now });
  const code = store.issueCode();
  const wrong = code === '111111' ? '222222' : '111111';
  for (let i = 0; i < MAX_WRONG_ATTEMPTS; i += 1) {
    assert.equal(store.pair(wrong), null);
    now += 1000;
  }
  assert.throws(() => store.pair(code), RateLimitError, 'even the right code is refused while limited');
  assert.throws(() => store.pair(wrong), RateLimitError);
  now += ATTEMPT_WINDOW_MS;
  assert.ok(store.pair(code), 'the code was not withdrawn: the real user pairs once the window passes');
});

test('refused attempts do not extend the lockout', () => {
  let now = 0;
  const store = new PairingStore({ file: join(dir, 'b2.json'), now: () => now });
  const code = store.issueCode();
  const wrong = code === '111111' ? '222222' : '111111';
  for (let i = 0; i < MAX_WRONG_ATTEMPTS; i += 1) store.pair(wrong);
  now += ATTEMPT_WINDOW_MS - 1;
  assert.throws(() => store.pair(wrong), RateLimitError);
  now += 1;
  assert.ok(store.pair(code));
});

test('revoke removes a token', () => {
  const store = new PairingStore({ file: join(dir, 'c.json') });
  const token = store.pair(store.issueCode());
  assert.ok(store.revoke(token));
  assert.ok(!store.verify(token));
  assert.ok(!store.revoke(token));
});

test('a pairing code expires after five minutes', () => {
  let now = 1_000_000;
  const store = new PairingStore({ file: join(dir, 'd.json'), now: () => now });
  const code = store.issueCode();
  now += 5 * 60 * 1000 - 1;
  const early = new PairingStore({ file: join(dir, 'e.json'), now: () => now });
  const earlyCode = early.issueCode();
  now += 5 * 60 * 1000 - 1;
  assert.ok(early.pair(earlyCode), 'still valid just before expiry');
  assert.equal(store.pair(code), null, 'expired');
});

test('trying to pair with no live code prints a fresh one, at most once a minute', () => {
  let now = 0;
  const printed = [];
  const store = new PairingStore({ file: join(dir, 'f.json'), now: () => now, onCode: (c) => printed.push(c) });
  assert.equal(store.pair('123456'), null);
  assert.equal(printed.length, 1, 'first try issues a code');
  const code = printed[0];
  now += 6 * 60 * 1000;
  assert.equal(store.pair(code), null, 'that code expired');
  assert.equal(printed.length, 2, 'and a new one was printed');
  now += 6 * 60 * 1000;
  assert.equal(store.pair('x'), null);
  now += 1000;
  assert.equal(store.pair('x'), null);
  assert.equal(printed.length, 3, 'no second reissue within a minute');
  assert.ok(store.pair(printed[2]));
});

test('the live code is mirrored to a file and removed once used or expired', async () => {
  const { existsSync } = await import('node:fs');
  let now = 0;
  const codeFile = join(dir, 'g', 'pairing-code');
  const store = new PairingStore({ file: join(dir, 'g.json'), codeFile, now: () => now });
  const code = store.issueCode();
  assert.equal(readFileSync(codeFile, 'utf8').split('\n')[0], code);
  assert.ok(store.pair(code));
  assert.ok(!existsSync(codeFile), 'used code is removed');

  store.issueCode();
  assert.ok(existsSync(codeFile));
  now += 5 * 60 * 1000;
  assert.equal(store.pair('000000'), null);
  assert.ok(!existsSync(codeFile) || readFileSync(codeFile, 'utf8').split('\n')[0] !== code, 'expired code is gone');
});
