import { isGuildAllowed } from './config.js';
import { RateLimitError } from './errors.js';
import { parseAnnounceChannels, parseAnnounceColor, parseBoolean, parseStartIndex, parseTrackIndex, parseTrack, parseTracks, requireSnowflake, ValidationError } from './validate.js';

const MAX_BODY_BYTES = 16 * 1024;
// A play of up to 200 tracks carries far more than one track.
const BODY_LIMITS = { 'POST /me/play': 256 * 1024 };

class HttpError extends Error {
  constructor(status, message) {
    super(message);
    this.status = status;
  }
}

function send(res, status, body) {
  const payload = JSON.stringify(body);
  res.writeHead(status, {
    'Content-Type': 'application/json; charset=utf-8',
    'Content-Length': Buffer.byteLength(payload),
    'Cache-Control': 'no-store',
  });
  res.end(payload);
}

async function readJson(req, maxBytes) {
  const type = req.headers['content-type'] ?? '';
  if (!type.toLowerCase().startsWith('application/json')) {
    throw new HttpError(415, 'Content-Type must be application/json.');
  }
  const chunks = [];
  let size = 0;
  for await (const chunk of req) {
    size += chunk.length;
    if (size > maxBytes) throw new HttpError(413, 'Request body is too large.');
    chunks.push(chunk);
  }
  try {
    const parsed = JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}');
    if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) throw new Error();
    return parsed;
  } catch {
    throw new HttpError(400, 'Body must be a JSON object.');
  }
}

function bearer(req) {
  const header = req.headers.authorization ?? '';
  return header.startsWith('Bearer ') ? header.slice(7).trim() : '';
}

// Builds the request handler. `controller` owns the Discord side; this layer
// only authenticates, validates and enforces the guild allowlist (empty
// means every server the bot is in). `me` runs the owner's play.
export function createApiHandler({ pairing, controller, me, allowedGuildIds }) {
  const allowedGuild = (value) => {
    const guildId = requireSnowflake(value, 'guildId');
    if (!isGuildAllowed(allowedGuildIds, guildId)) throw new HttpError(403, 'This server is not in ALLOWED_GUILD_IDS.');
    return guildId;
  };

  const routes = {
    'GET /status': async () => ({ ok: true, ...me.ownerStatus() }),
    'GET /guilds': async () => ({ guilds: controller.listGuilds() }),
    'GET /channels': async (_body, url) => ({
      channels: controller.listChannels(allowedGuild(url.searchParams.get('guildId'))),
    }),
    'GET /nowplaying': async (_body, url) => controller.state(allowedGuild(url.searchParams.get('guildId'))),
    'GET /state': async (_body, url) => controller.state(allowedGuild(url.searchParams.get('guildId'))),
    'POST /join': async (body) => {
      const guildId = allowedGuild(body.guildId);
      await controller.join(guildId, requireSnowflake(body.channelId, 'channelId'));
      return controller.state(guildId);
    },
    'POST /play': async (body) => {
      const guildId = allowedGuild(body.guildId);
      await controller.play(guildId, parseTrack(body.track));
      return controller.state(guildId);
    },
    'POST /queue': async (body) => {
      const guildId = allowedGuild(body.guildId);
      controller.enqueue(guildId, parseTrack(body.track));
      return controller.state(guildId);
    },
    'POST /pause': async (body) => {
      const guildId = allowedGuild(body.guildId);
      controller.pause(guildId);
      return controller.state(guildId);
    },
    'POST /resume': async (body) => {
      const guildId = allowedGuild(body.guildId);
      controller.resume(guildId);
      return controller.state(guildId);
    },
    'POST /skip': async (body) => {
      const guildId = allowedGuild(body.guildId);
      await controller.skip(guildId);
      return controller.state(guildId);
    },
    'POST /leave': async (body) => {
      const guildId = allowedGuild(body.guildId);
      controller.leave(guildId);
      return controller.state(guildId);
    },
    'GET /me/state': async () => me.state(),
    'POST /me/play': async (body) => {
      const tracks = parseTracks(body.tracks);
      return me.play(
        tracks,
        parseStartIndex(body.startIndex, tracks.length),
        parseAnnounceChannels(body.announceChannels),
        parseAnnounceColor(body.announceColor),
        parseBoolean(body.shuffle, 'shuffle'),
      );
    },
    'POST /me/pause': async () => me.pause(),
    'POST /me/resume': async () => me.resume(),
    'POST /me/skip': async () => me.skip(),
    'POST /me/previous': async () => me.previous(),
    'POST /me/shuffle': async (body) => me.setShuffle(parseBoolean(body.on, 'on')),
    'POST /me/jump': async (body) => me.jumpTo(parseTrackIndex(body.trackIndex)),
    'POST /me/stop': async () => me.stop(),
    'POST /unpair': async (_body, _url, token) => ({ revoked: pairing.revoke(token) }),
  };

  return async function handle(req, res) {
    try {
      // Browsers attach Origin to cross-site requests; the desktop app never
      // does, so refusing it keeps web pages from driving a localhost bot.
      if (req.headers.origin) throw new HttpError(403, 'Browser requests are not accepted.');

      const url = new URL(req.url ?? '/', 'http://bot.local');
      const key = `${req.method} ${url.pathname}`;

      if (key === 'GET /health') return send(res, 200, { ok: true });

      if (key === 'POST /pair') {
        const body = await readJson(req, MAX_BODY_BYTES);
        const token = pairing.pair(body.code);
        if (!token) throw new HttpError(401, 'Pairing code is wrong or expired. Check the bot log for the current code.');
        return send(res, 200, { token });
      }

      const route = routes[key];
      if (!route) throw new HttpError(404, 'Not found.');

      const token = bearer(req);
      if (!pairing.verify(token)) throw new HttpError(401, 'Not paired.');

      const body = req.method === 'POST' ? await readJson(req, BODY_LIMITS[key] ?? MAX_BODY_BYTES) : {};
      return send(res, 200, await route(body, url, token));
    } catch (error) {
      if (error instanceof HttpError) return send(res, error.status, { error: error.message });
      if (error instanceof RateLimitError) return send(res, 429, { error: error.message, retryAfterSec: error.retryAfterSec });
      if (error instanceof ValidationError) return send(res, 400, { error: error.message });
      if (error?.userFacing) {
        return send(res, 409, { ...error.details, error: error.message, ...(error.code ? { code: error.code } : {}) });
      }
      console.error('[api] unexpected error:', error?.message ?? error);
      return send(res, 500, { error: 'Internal error.' });
    }
  };
}
