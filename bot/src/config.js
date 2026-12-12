const SNOWFLAKE = /^\d{17,20}$/;

export class ConfigError extends Error {}

// An empty ALLOWED_GUILD_IDS means every server the bot is in is allowed.
export function isGuildAllowed(allowedGuildIds, guildId) {
  return allowedGuildIds.size === 0 || allowedGuildIds.has(guildId);
}

export function loadConfig(env) {
  const token = (env.DISCORD_BOT_TOKEN ?? '').trim();
  if (!token) {
    throw new ConfigError('DISCORD_BOT_TOKEN is not set. Start the bot from Moodify (Settings, Discord voice bot), which passes the saved token, or set DISCORD_BOT_TOKEN yourself (bot/.env or the environment).');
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

  const ownerUserId = (env.OWNER_USER_ID ?? '').trim();
  if (ownerUserId && !SNOWFLAKE.test(ownerUserId)) {
    throw new ConfigError(`OWNER_USER_ID must be a Discord user id, got "${ownerUserId}".`);
  }

  const pidText = (env.MOODIFY_PID ?? '').trim();
  let moodifyPid = null;
  if (pidText) {
    moodifyPid = Number(pidText);
    if (!Number.isInteger(moodifyPid) || moodifyPid < 1) {
      throw new ConfigError(`MOODIFY_PID must be a process id, got "${pidText}".`);
    }
  }

  return {
    token,
    allowedGuildIds: new Set(guildIds),
    ownerUserId: ownerUserId || null,
    moodifyPid,
    exitWhenDone: (env.BOT_EXIT_WHEN_DONE ?? '').trim() === '1',
    host: (env.BOT_HOST ?? '127.0.0.1').trim() || '127.0.0.1',
    port,
    dataDir: (env.BOT_DATA_DIR ?? './data').trim() || './data',
    ytDlpPath: (env.YTDLP_PATH ?? 'yt-dlp').trim() || 'yt-dlp',
    ffmpegPath: (env.FFMPEG_PATH ?? 'ffmpeg').trim() || 'ffmpeg',
  };
}
