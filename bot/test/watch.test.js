import assert from 'node:assert/strict';
import { mock, test } from 'node:test';
import { PROCESS_WATCH_MS, processExists, watchProcess } from '../src/watch.js';

test('watchProcess checks every 3 s and calls onGone once when the process is gone', (t) => {
  mock.timers.enable({ apis: ['setInterval'] });
  t.after(() => mock.timers.reset());
  const checked = [];
  let alive = true;
  let gone = 0;
  watchProcess({
    pid: 4242,
    exists: (pid) => { checked.push(pid); return alive; },
    onGone: () => { gone += 1; },
  });

  assert.equal(PROCESS_WATCH_MS, 3000);
  mock.timers.tick(2999);
  assert.deepEqual(checked, []);
  mock.timers.tick(1);
  assert.deepEqual(checked, [4242]);
  mock.timers.tick(PROCESS_WATCH_MS);
  assert.equal(gone, 0);

  alive = false;
  mock.timers.tick(PROCESS_WATCH_MS);
  assert.equal(gone, 1);
  mock.timers.tick(PROCESS_WATCH_MS * 5);
  assert.equal(gone, 1, 'the watch stops after reporting');
});

test('the returned function stops the watch', (t) => {
  mock.timers.enable({ apis: ['setInterval'] });
  t.after(() => mock.timers.reset());
  let checks = 0;
  const stop = watchProcess({ pid: 1, exists: () => { checks += 1; return true; }, onGone: () => {} });
  mock.timers.tick(PROCESS_WATCH_MS);
  stop();
  mock.timers.tick(PROCESS_WATCH_MS * 3);
  assert.equal(checks, 1);
});

test('processExists treats ESRCH as gone and EPERM as alive', () => {
  const failing = (code) => () => { throw Object.assign(new Error(code), { code }); };
  assert.equal(processExists(1, () => true), true);
  assert.equal(processExists(1, failing('ESRCH')), false);
  assert.equal(processExists(1, failing('EPERM')), true);
});

test('processExists sees this very process', () => {
  assert.equal(processExists(process.pid), true);
});
