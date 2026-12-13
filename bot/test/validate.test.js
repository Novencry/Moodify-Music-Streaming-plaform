import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { PassThrough } from 'node:stream';
import { test } from 'node:test';
import { parseStartIndex, parseTrack, parseTracks, requireSnowflake, ValidationError } from '../src/validate.js';
import { pickSearchMatch } from '../src/match.js';
import { parseSearchOutput, searchQuery } from '../src/audio.js';

test('snowflakes must be numeric Discord ids', () => {
  assert.equal(requireSnowflake('123456789012345678', 'guildId'), '123456789012345678');
  for (const bad of [undefined, 123456789012345678, '12', '12345678901234567x', '../etc']) {
    assert.throws(() => requireSnowflake(bad, 'guildId'), ValidationError);
  }
});

test('track accepts a YouTube id or a title', () => {
  assert.deepEqual(parseTrack({ youtubeId: 'dQw4w9WgXcQ' }),
    { youtubeId: 'dQw4w9WgXcQ', title: '', artist: '', durationSec: 0 });
  assert.deepEqual(parseTrack({ title: ' Song ', artist: 'Band', durationSec: 212.6 }),
    { youtubeId: '', title: 'Song', artist: 'Band', durationSec: 213 });
});

test('track rejects unsafe or malformed input', () => {
  const bad = [
    null,
    [],
    {},
    { youtubeId: '--exec=calc' },
    { youtubeId: 'https://x.y' },
    { title: 42 },
    { title: 'x'.repeat(201) },
    { title: 'ok', durationSec: -1 },
    { title: 'ok', durationSec: 'long' },
  ];
  for (const value of bad) assert.throws(() => parseTrack(value), ValidationError, JSON.stringify(value));
});

test('control characters are stripped from titles', () => {
  assert.equal(parseTrack({ title: 'a\nb\u0000c' }).title, 'a b c');
});

test('pickSearchMatch mirrors the desktop rule', () => {
  assert.equal(pickSearchMatch([], 200), -1);
  assert.equal(pickSearchMatch([{ durationSec: 999 }], 0), 0);
  assert.equal(pickSearchMatch([{ durationSec: 400 }, { durationSec: 210 }], 200), 1);
  assert.equal(pickSearchMatch([{ durationSec: 400 }, { durationSec: 0 }, { durationSec: 500 }], 200), 1);
  assert.equal(pickSearchMatch([{ durationSec: 400 }], 200), -1);
  assert.equal(pickSearchMatch([{ durationSec: 615 }], 600), 0);
});

test('pickSearchMatch prefers results named after the song', () => {
  // Real results for "The Weeknd Open Hearts": a medley of another song and
  // the music video come before the song itself.
  const results = [
    { title: 'The Weeknd: Baptized In Fear/Open Hearts | The Tonight Show', durationSec: 304 },
    { title: 'The Weeknd - Baptized In Fear (Audio)', durationSec: 236 },
    { title: 'The Weeknd - Open Hearts (Official Video)', durationSec: 320 },
    { title: 'The Weeknd - Open Hearts (Audio)', durationSec: 236 },
  ];
  assert.equal(pickSearchMatch(results, 234, 'Open Hearts'), 3);
  assert.equal(pickSearchMatch(results, 0, 'Open Hearts'), 3, 'no length: the plain recording');
  assert.equal(pickSearchMatch(results.slice(0, 3), 0, 'Open Hearts'), 0, 'only variants: first one naming the song');
  assert.equal(pickSearchMatch([{ title: 'Song (Live)', durationSec: 200 }], 200, 'Song - Live'), 0);
  assert.equal(pickSearchMatch(results, 234, 'Open Hearts (Remastered)'), 3);
  assert.equal(pickSearchMatch(results, 234, 'Nothing Named Like This'), 1, 'no named result: duration rule');
  assert.equal(pickSearchMatch(results, 234, 'Hearts'), 3, 'whole words only');
  assert.equal(pickSearchMatch([{ title: 'Heartsick', durationSec: 234 }], 234, 'Hearts'), 0);
  assert.equal(pickSearchMatch([{ title: 'Beyoncé - Halo', durationSec: 0 }], 0, 'Halo'), 0);
});

test('search output parsing ignores junk lines', () => {
  const out = '{"id":"aaaaaaaaaaa","duration":201}\nnot json\n{"duration":5}\n{"id":"bbbbbbbbbbb"}\n';
  assert.deepEqual(parseSearchOutput(out), [
    { id: 'aaaaaaaaaaa', title: '', durationSec: 201 },
    { id: 'bbbbbbbbbbb', title: '', durationSec: 0 },
  ]);
  assert.equal(searchQuery({ artist: 'Band', title: 'Song' }), 'ytsearch5:Band - Song audio');
  assert.equal(searchQuery({ artist: '', title: 'Song' }), 'ytsearch5:Song audio');
});

test('search resolves through the shared match rule without shelling out', async () => {
  const { createAudioSource } = await import('../src/audio.js');
  const seen = [];
  const audio = createAudioSource({
    ytDlpPath: 'yt-dlp',
    ffmpegPath: 'ffmpeg',
    run: async (command, args) => {
      seen.push([command, args]);
      return '{"id":"aaaaaaaaaaa","duration":400}\n{"id":"bbbbbbbbbbb","duration":205}\n';
    },
  });
  assert.equal(await audio.resolveVideoId({ youtubeId: 'ccccccccccc' }), 'ccccccccccc');
  assert.equal(seen.length, 0, 'a known id needs no search');
  assert.equal(await audio.resolveVideoId({ title: 'Song', artist: 'Band', durationSec: 200 }), 'bbbbbbbbbbb');
  assert.equal(audio.durationOf('bbbbbbbbbbb'), 205, 'the match length is kept for tracks without one');
  assert.equal(audio.durationOf('ccccccccccc'), 0);
  assert.deepEqual(seen[0][1].slice(-2), ['--', 'ytsearch5:Band - Song audio']);

  const broken = createAudioSource({ ytDlpPath: 'x', ffmpegPath: 'y', run: async () => { throw new Error('ENOENT'); } });
  await assert.rejects(broken.resolveVideoId({ title: 'Song' }), (error) => error.userFacing === true);
});

function fakeProcess({ output, exitCode = 0 }) {
  const child = new EventEmitter();
  child.stdout = new PassThrough();
  child.stdin = new PassThrough();
  child.killed = false;
  child.kill = () => { child.killed = true; };
  setImmediate(() => {
    if (output) child.stdout.write(output);
    else { child.stdout.end(); child.emit('close', exitCode); }
  });
  return child;
}

test('opus audio is passed through with one yt-dlp process and no ffmpeg', async () => {
  const { createAudioSource, OPUS_FORMAT } = await import('../src/audio.js');
  const spawned = [];
  const audio = createAudioSource({
    ytDlpPath: 'yt-dlp',
    ffmpegPath: 'ffmpeg',
    spawnProcess: (command, args) => {
      const child = fakeProcess({ output: Buffer.from('webm') });
      spawned.push({ command, args, child });
      return child;
    },
  });
  const source = await audio.open('dQw4w9WgXcQ');
  assert.equal(source.inputType, 'webm/opus');
  assert.equal(spawned.length, 1);
  assert.equal(spawned[0].command, 'yt-dlp');
  assert.equal(spawned[0].args[spawned[0].args.indexOf('-f') + 1], OPUS_FORMAT);
  assert.deepEqual(spawned[0].args.slice(-2), ['--', 'https://www.youtube.com/watch?v=dQw4w9WgXcQ']);
  source.stop();
  assert.ok(spawned[0].child.killed, 'stop kills the process');
});

test('without an opus format the bot falls back to ffmpeg', async () => {
  const { createAudioSource } = await import('../src/audio.js');
  const spawned = [];
  const audio = createAudioSource({
    ytDlpPath: 'yt-dlp',
    ffmpegPath: 'ffmpeg',
    spawnProcess: (command, args) => {
      const child = fakeProcess(spawned.length === 0 ? { output: null, exitCode: 1 } : { output: Buffer.from('x') });
      spawned.push({ command, args, child });
      return child;
    },
  });
  const source = await audio.open('dQw4w9WgXcQ');
  assert.equal(source.inputType, 'ogg/opus');
  assert.deepEqual(spawned.map((s) => s.command), ['yt-dlp', 'yt-dlp', 'ffmpeg']);
  source.stop();
  assert.ok(spawned[1].child.killed && spawned[2].child.killed);
});

function failingProcess() {
  const child = new EventEmitter();
  child.stdout = new PassThrough();
  child.stdin = new PassThrough();
  child.kill = () => {};
  setImmediate(() => child.emit('error', Object.assign(new Error('spawn yt-dlp ENOENT'), { code: 'ENOENT' })));
  return child;
}

test('a missing yt-dlp rejects open with a BotError instead of crashing', async () => {
  const { createAudioSource } = await import('../src/audio.js');
  const { BotError } = await import('../src/errors.js');
  const audio = createAudioSource({
    ytDlpPath: 'missing-yt-dlp',
    ffmpegPath: 'ffmpeg',
    spawnProcess: (command) => (command === 'ffmpeg' ? fakeProcess({ output: null, exitCode: 1 }) : failingProcess()),
  });
  await assert.rejects(audio.open('dQw4w9WgXcQ'), BotError);
});

test('a download that never writes times out and stops its processes', async () => {
  const { createAudioSource } = await import('../src/audio.js');
  const { BotError } = await import('../src/errors.js');
  const spawned = [];
  const audio = createAudioSource({
    ytDlpPath: 'yt-dlp',
    ffmpegPath: 'ffmpeg',
    firstOutputTimeoutMs: 20,
    spawnProcess: () => {
      const child = new EventEmitter();
      child.stdout = new PassThrough();
      child.stdin = new PassThrough();
      child.killed = false;
      child.kill = () => { child.killed = true; };
      spawned.push(child);
      return child;
    },
  });
  await assert.rejects(audio.open('dQw4w9WgXcQ'), BotError);
  assert.equal(spawned.length, 3);
  assert.ok(spawned.every((child) => child.killed), 'every stalled process is killed');
});

test('tracks must be a list of 1 to 200 valid tracks', () => {
  const track = { youtubeId: 'dQw4w9WgXcQ', title: 'Song' };
  assert.equal(parseTracks([track]).length, 1);
  assert.equal(parseTracks(Array.from({ length: 200 }, () => track)).length, 200);
  for (const bad of [undefined, 'x', {}, [], Array.from({ length: 201 }, () => track)]) {
    assert.throws(() => parseTracks(bad), ValidationError);
  }
  assert.throws(() => parseTracks([track, { youtubeId: '-o /tmp/x' }]), ValidationError);
});

test('startIndex defaults to 0 and must be an integer inside the list', () => {
  assert.equal(parseStartIndex(undefined, 3), 0);
  assert.equal(parseStartIndex(2, 3), 2);
  for (const bad of [3, -1, 1.5, '1', NaN]) assert.throws(() => parseStartIndex(bad, 3), ValidationError);
});
