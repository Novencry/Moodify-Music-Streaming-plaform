const SNOWFLAKE = /^\d{17,20}$/;
const YOUTUBE_ID = /^[A-Za-z0-9_-]{11}$/;
const MAX_TEXT = 200;
const MAX_DURATION_SEC = 6 * 60 * 60;

export class ValidationError extends Error {}

export function requireSnowflake(value, field) {
  if (typeof value !== 'string' || !SNOWFLAKE.test(value)) {
    throw new ValidationError(`${field} must be a Discord id.`);
  }
  return value;
}

function optionalText(value, field) {
  if (value === undefined || value === null || value === '') return '';
  if (typeof value !== 'string') throw new ValidationError(`${field} must be a string.`);
  const text = value.replace(/[\u0000-\u001f\u007f]/g, ' ').trim();
  if (text.length > MAX_TEXT) throw new ValidationError(`${field} is longer than ${MAX_TEXT} characters.`);
  return text;
}

export function parseTrack(value) {
  if (!value || typeof value !== 'object' || Array.isArray(value)) {
    throw new ValidationError('track must be an object.');
  }

  let youtubeId = '';
  if (value.youtubeId !== undefined && value.youtubeId !== null && value.youtubeId !== '') {
    if (typeof value.youtubeId !== 'string' || !YOUTUBE_ID.test(value.youtubeId)) {
      throw new ValidationError('track.youtubeId must be an 11-character YouTube id.');
    }
    youtubeId = value.youtubeId;
  }

  const title = optionalText(value.title, 'track.title');
  const artist = optionalText(value.artist, 'track.artist');

  let durationSec = 0;
  if (value.durationSec !== undefined && value.durationSec !== null) {
    if (!Number.isFinite(value.durationSec) || value.durationSec < 0 || value.durationSec > MAX_DURATION_SEC) {
      throw new ValidationError('track.durationSec must be a number of seconds.');
    }
    durationSec = Math.round(value.durationSec);
  }

  if (!youtubeId && !title) {
    throw new ValidationError('track needs a youtubeId or a title.');
  }
  return { youtubeId, title, artist, durationSec };
}

export const MAX_PLAY_TRACKS = 200;

export function parseTracks(value) {
  if (!Array.isArray(value) || value.length < 1 || value.length > MAX_PLAY_TRACKS) {
    throw new ValidationError(`tracks must be a list of 1 to ${MAX_PLAY_TRACKS} tracks.`);
  }
  return value.map(parseTrack);
}

export function parseStartIndex(value, total) {
  if (value === undefined || value === null) return 0;
  if (!Number.isInteger(value) || value < 0 || value >= total) {
    throw new ValidationError('startIndex must be a position inside tracks.');
  }
  return value;
}
