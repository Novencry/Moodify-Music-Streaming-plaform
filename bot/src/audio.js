import { spawn } from 'node:child_process';
import { pickSearchMatch } from './match.js';
import { BotError } from './errors.js';

const SEARCH_RESULTS = 5;

function runCapture(command, args, { timeoutMs = 30_000 } = {}) {
  return new Promise((resolve, reject) => {
    const child = spawn(command, args, { stdio: ['ignore', 'pipe', 'pipe'], windowsHide: true });
    let stdout = '';
    let stderr = '';
    const timer = setTimeout(() => child.kill(), timeoutMs);
    child.stdout.on('data', (chunk) => { stdout += chunk; });
    child.stderr.on('data', (chunk) => { stderr += chunk; });
    child.on('error', (error) => { clearTimeout(timer); reject(error); });
    child.on('close', (code) => {
      clearTimeout(timer);
      if (code === 0) resolve(stdout);
      else reject(new Error(`${command} exited with ${code}: ${stderr.trim().slice(0, 300)}`));
    });
  });
}

export function parseSearchOutput(stdout) {
  return stdout
    .split('\n')
    .map((line) => line.trim())
    .filter(Boolean)
    .flatMap((line) => {
      try {
        const entry = JSON.parse(line);
        if (typeof entry.id !== 'string') return [];
        return [{ id: entry.id, title: typeof entry.title === 'string' ? entry.title : '', durationSec: Number(entry.duration) || 0 }];
      } catch {
        return [];
      }
    });
}

// Same wording as the desktop's Spotify query (SpotifyTrackResolver::searchQuery):
// "audio" ranks the plain song above music videos with intros and TV medleys.
export function searchQuery(track) {
  const name = track.artist ? `${track.artist} - ${track.title}` : track.title;
  return `ytsearch${SEARCH_RESULTS}:${name} audio`;
}

export const OPUS_FORMAT = 'bestaudio[acodec=opus]';

const FIRST_OUTPUT_TIMEOUT_MS = 25_000;

// Resolves true once the process has written its first bytes (left unread
// in the stream), false if it exits, fails to start or stays silent past
// timeoutMs.
export function firstOutput(child, timeoutMs = FIRST_OUTPUT_TIMEOUT_MS) {
  return new Promise((resolve) => {
    let timer;
    const done = (value) => {
      clearTimeout(timer);
      child.stdout.off('readable', onReadable);
      child.off('close', onEnd);
      child.off('error', onEnd);
      resolve(value);
    };
    const onReadable = () => done(child.stdout.readableLength > 0);
    const onEnd = () => done(false);
    timer = setTimeout(onEnd, timeoutMs);
    child.stdout.once('readable', onReadable);
    child.once('close', onEnd);
    child.once('error', onEnd);
  });
}

function logSpawnError(name) {
  return (error) => console.error(`[audio] ${name} failed:`, error.message);
}

export function createAudioSource({
  ytDlpPath,
  ffmpegPath,
  run = runCapture,
  spawnProcess = spawn,
  firstOutputTimeoutMs = FIRST_OUTPUT_TIMEOUT_MS,
}) {
  // Lengths of matched videos, for tracks that came without one.
  const durations = new Map();
  const durationOf = (videoId) => durations.get(videoId) ?? 0;

  async function resolveVideoId(track) {
    if (track.youtubeId) return track.youtubeId;
    let stdout;
    try {
      stdout = await run(ytDlpPath, ['--dump-json', '--flat-playlist', '--no-warnings', '--', searchQuery(track)]);
    } catch (error) {
      console.error('[audio] search failed:', error.message);
      throw new BotError('The bot could not search YouTube (is yt-dlp installed and up to date?).');
    }
    const candidates = parseSearchOutput(stdout);
    const index = pickSearchMatch(candidates, track.durationSec, track.title);
    if (index < 0) throw new BotError(`No YouTube match for "${track.title}".`);
    const match = candidates[index];
    if (match.durationSec > 0) {
      if (durations.size > 500) durations.clear();
      durations.set(match.id, match.durationSec);
    }
    return match.id;
  }

  // Normal path: YouTube's own webm/opus stream goes straight to Discord
  // (StreamType.WebmOpus is demuxed, never decoded or re-encoded), so one
  // yt-dlp process is the whole pipeline. Only when a video has no opus
  // format does ffmpeg transcode to Ogg Opus.
  async function open(videoId) {
    const url = `https://www.youtube.com/watch?v=${videoId}`;
    const direct = spawnProcess(
      ytDlpPath,
      ['-f', OPUS_FORMAT, '--no-playlist', '--quiet', '--no-warnings', '--no-part', '-o', '-', '--', url],
      { stdio: ['ignore', 'pipe', 'ignore'], windowsHide: true },
    );
    direct.on('error', logSpawnError('yt-dlp'));
    if (await firstOutput(direct, firstOutputTimeoutMs)) {
      return { stream: direct.stdout, inputType: 'webm/opus', stop: () => direct.kill() };
    }
    direct.kill();
    console.log(`[audio] ${videoId}: no opus stream from yt-dlp, trying yt-dlp + FFmpeg.`);

    const ytdlp = spawnProcess(
      ytDlpPath,
      ['-f', 'bestaudio/best', '--no-playlist', '--quiet', '--no-warnings', '--no-part', '-o', '-', '--', url],
      { stdio: ['ignore', 'pipe', 'ignore'], windowsHide: true },
    );
    ytdlp.on('error', logSpawnError('yt-dlp'));
    const ffmpeg = spawnProcess(
      ffmpegPath,
      ['-loglevel', 'error', '-i', 'pipe:0', '-vn', '-c:a', 'libopus', '-b:a', '128k', '-f', 'ogg', 'pipe:1'],
      { stdio: ['pipe', 'pipe', 'ignore'], windowsHide: true },
    );
    ffmpeg.on('error', logSpawnError('ffmpeg'));
    ffmpeg.stdin.on('error', () => {});
    ytdlp.stdout.pipe(ffmpeg.stdin);
    const stop = () => {
      ytdlp.kill();
      ffmpeg.kill();
    };
    if (!(await firstOutput(ffmpeg, firstOutputTimeoutMs))) {
      stop();
      throw new BotError('The bot could not get audio for this song (is yt-dlp installed and up to date?).');
    }
    return { stream: ffmpeg.stdout, inputType: 'ogg/opus', stop };
  }

  return { resolveVideoId, open, durationOf };
}
