import assert from 'node:assert/strict';
import { test } from 'node:test';
import { startLatest } from '../src/start.js';

function deferred() {
  let resolve;
  const promise = new Promise((r) => { resolve = r; });
  return { promise, resolve };
}

function fakeSource(name, stopped) {
  return { name, stream: {}, inputType: 'webm', stop: () => stopped.push(name) };
}

function newSession() {
  return { current: null, loading: false, pendingStarts: 0, startGeneration: 0 };
}

test('two overlapping starts: the first source is stopped, the second wins, loading ends false', async () => {
  const session = newSession();
  const stopped = [];
  const played = [];
  const gates = { a: deferred(), b: deferred() };
  const audio = {
    resolveVideoId: async (track) => track.id,
    open: async (id) => { await gates[id].promise; return fakeSource(id, stopped); },
  };
  const start = (id) => startLatest({
    session,
    track: { id },
    audio,
    isAttached: () => true,
    play: (source) => played.push(source.name),
    onChange: () => {},
  });

  const first = start('a');
  await new Promise((resolve) => setImmediate(resolve));
  const second = start('b');
  await new Promise((resolve) => setImmediate(resolve));
  assert.equal(session.loading, true);

  gates.a.resolve();
  await first;
  assert.deepEqual(stopped, ['a'], 'the superseded source is stopped, not orphaned');
  assert.equal(session.loading, true, 'still loading until the last start settles');
  assert.equal(session.current, null);

  gates.b.resolve();
  await second;
  assert.deepEqual(played, ['b']);
  assert.equal(session.current.videoId, 'b');
  assert.equal(session.loading, false);
  assert.equal(session.pendingStarts, 0);
});

test('the first start finishing after the second still loses', async () => {
  const session = newSession();
  const stopped = [];
  const played = [];
  const gates = { a: deferred(), b: deferred() };
  const audio = {
    resolveVideoId: async (track) => track.id,
    open: async (id) => { await gates[id].promise; return fakeSource(id, stopped); },
  };
  const start = (id) => startLatest({
    session, track: { id }, audio, isAttached: () => true, play: (s) => played.push(s.name), onChange: () => {},
  });
  const first = start('a');
  await new Promise((resolve) => setImmediate(resolve));
  const second = start('b');
  await new Promise((resolve) => setImmediate(resolve));
  gates.b.resolve();
  await second;
  assert.equal(session.loading, true);
  gates.a.resolve();
  await first;
  assert.deepEqual(played, ['b']);
  assert.deepEqual(stopped, ['a']);
  assert.equal(session.current.videoId, 'b');
  assert.equal(session.loading, false);
});

test('a start whose session was left stops its source and plays nothing', async () => {
  const session = newSession();
  const stopped = [];
  const played = [];
  await startLatest({
    session,
    track: { id: 'a' },
    audio: { resolveVideoId: async () => 'a', open: async () => fakeSource('a', stopped) },
    isAttached: () => false,
    play: (s) => played.push(s.name),
    onChange: () => {},
  });
  assert.deepEqual(played, []);
  assert.equal(session.current, null);
  assert.equal(session.loading, false);
});

test('a failing start still clears loading', async () => {
  const session = newSession();
  await assert.rejects(startLatest({
    session,
    track: {},
    audio: { resolveVideoId: async () => { throw new Error('no match'); }, open: async () => null },
    isAttached: () => true,
    play: () => {},
    onChange: () => {},
  }), /no match/);
  assert.equal(session.loading, false);
});
