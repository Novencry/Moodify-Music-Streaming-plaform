import assert from 'node:assert/strict';
import { mock, test } from 'node:test';
import { IDLE_LEAVE_MS, IdleWatch } from '../src/idle.js';

function setup() {
  mock.timers.enable({ apis: ['setTimeout'] });
  let fired = 0;
  const watch = new IdleWatch({ onIdle: () => { fired += 1; } });
  return { watch, fired: () => fired };
}

test('leaves five minutes after the last listener goes', (t) => {
  const { watch, fired } = setup();
  t.after(() => mock.timers.reset());
  watch.update({ humans: 2, playing: true });
  assert.equal(watch.armed, false, 'no timer while busy');
  watch.update({ humans: 0, playing: true });
  mock.timers.tick(IDLE_LEAVE_MS - 1);
  assert.equal(fired(), 0);
  mock.timers.tick(1);
  assert.equal(fired(), 1);
});

test('leaves after five minutes with nothing playing, even with people there', (t) => {
  const { watch, fired } = setup();
  t.after(() => mock.timers.reset());
  watch.update({ humans: 3, playing: false });
  mock.timers.tick(IDLE_LEAVE_MS);
  assert.equal(fired(), 1);
});

test('activity cancels the countdown and a new quiet spell starts fresh', (t) => {
  const { watch, fired } = setup();
  t.after(() => mock.timers.reset());
  watch.update({ humans: 1, playing: false });
  mock.timers.tick(4 * 60 * 1000);
  watch.update({ humans: 1, playing: true });
  assert.equal(watch.armed, false);
  mock.timers.tick(IDLE_LEAVE_MS * 2);
  assert.equal(fired(), 0);
  watch.update({ humans: 0, playing: true });
  watch.update({ humans: 0, playing: false });
  mock.timers.tick(IDLE_LEAVE_MS - 1);
  assert.equal(fired(), 0, 'repeated quiet updates do not restart the clock');
  mock.timers.tick(1);
  assert.equal(fired(), 1);
});

test('stop cancels without firing', (t) => {
  const { watch, fired } = setup();
  t.after(() => mock.timers.reset());
  watch.update({ humans: 0, playing: false });
  watch.stop();
  mock.timers.tick(IDLE_LEAVE_MS * 2);
  assert.equal(fired(), 0);
});
