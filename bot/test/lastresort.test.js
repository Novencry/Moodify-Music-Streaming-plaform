import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { test } from 'node:test';
import { installLastResort } from '../src/lastresort.js';

function setup({ failLeave = false, failDestroy = false } = {}) {
  const proc = new EventEmitter();
  const steps = [];
  installLastResort({
    proc,
    leaveAll: () => { steps.push('leaveAll'); if (failLeave) throw new Error('leave broke'); },
    destroyClient: async () => { steps.push('destroy'); if (failDestroy) throw new Error('destroy broke'); },
    exit: (code) => steps.push(`exit ${code}`),
    log: (line) => steps.push(`log: ${line}`),
  });
  return { proc, steps };
}

const settle = () => new Promise((resolve) => setImmediate(resolve));

test('an unhandled rejection logs one line, leaves voice, destroys the client and exits 1', async () => {
  const { proc, steps } = setup();
  proc.emit('unhandledRejection', new Error('boom\nsecond line with a stack'));
  await settle();
  assert.equal(steps.length, 4);
  assert.match(steps[0], /^log: \[bot\] Unhandled rejection: boom\. Leaving voice and exiting\.$/);
  assert.deepEqual(steps.slice(1), ['leaveAll', 'destroy', 'exit 1']);
});

test('an uncaught exception does the same, and only the first error acts', async () => {
  const { proc, steps } = setup();
  proc.emit('uncaughtException', new Error('first'));
  proc.emit('unhandledRejection', 'second');
  await settle();
  assert.deepEqual(steps.map((step) => step.split(':')[0]), ['log', 'leaveAll', 'destroy', 'exit 1']);
  assert.match(steps[0], /Uncaught exception: first/);
});

test('it still exits 1 when leaving or destroying throws', async () => {
  for (const options of [{ failLeave: true }, { failDestroy: true }]) {
    const { proc, steps } = setup(options);
    proc.emit('uncaughtException', 'non-error value');
    await settle();
    assert.equal(steps.at(-1), 'exit 1');
    assert.match(steps[0], /non-error value/);
  }
});
