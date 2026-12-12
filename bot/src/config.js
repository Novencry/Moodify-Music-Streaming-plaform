const SNOWFLAKE = /^\d{17,20}$/;

export class ConfigError extends Error {}

export function loadConfig(env) {
  const token = (env.DISCORD_BOT_TOKEN ?? '').trim();
  if (!token) {
    throw new ConfigError('DISCORD_BOT_TOKEN is not set. Put it in bot/.env (see .env.example).');
  }

  const guildIds = (env.ALLOWED_GUILD_IDS ?? '')
    .split(',')
    .map((id) => id.trim())
    .filter(Boolean);
  const badId = guildIds.find((id) => !SNOWFLAKE.test(id));
  if (badId) {
    throw new ConfigError(`ALLOWED_GUILD_IDS contains an invalid id: "${badId}".`);
  }

  const port = Number(env.BOT_PORT ?? 7837);
  if (!Number.isInteger(port) || port < 1 || port > 65535) {
    throw new ConfigError(`BOT_PORT must be a port number, got "${env.BOT_PORT}".`);
  }

  return {
    token,
    allowedGuildIds: new Set(guildIds),
    host: (env.BOT_HOST ?? '127.0.0.1').trim() || '127.0.0.1',
    port,
    dataDir: (env.BOT_DATA_DIR ?? './data').trim() || './data',
    ytDlpPath: (env.YTDLP_PATH ?? 'yt-dlp').trim() || 'yt-dlp',
    ffmpegPath: (env.FFMPEG_PATH ?? 'ffmpeg').trim() || 'ffmpeg',
  };
}
