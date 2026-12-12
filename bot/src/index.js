import { existsSync } from 'node:fs';
import { createServer } from 'node:http';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Client, Events, GatewayIntentBits, Options } from 'discord.js';
import { createApiHandler } from './api.js';
import { createAudioSource } from './audio.js';
import { ConfigError, loadConfig } from './config.js';
import { DiscordController } from './controller.js';
import { PairingStore } from './pairing.js';
import { exitOnRevokedToken, loginOnce } from './startup.js';

const botRoot = resolve(fileURLToPath(new URL('..', import.meta.url)));
const envFile = join(botRoot, '.env');
if (existsSync(envFile)) process.loadEnvFile(envFile);

let config;
try {
  config = loadConfig(process.env);
} catch (error) {
  if (error instanceof ConfigError) {
    console.error(`[bot] Not starting: ${error.message}`);
    process.exit(1);
  }
  throw error;
}

const dataDir = resolve(botRoot, config.dataDir);
const pairing = new PairingStore({
  file: join(dataDir, 'pairing.json'),
  codeFile: join(dataDir, 'pairing-code'),
  onCode: (code) => console.log(`[bot] Pairing code: ${code} (enter it in Moodify Settings > Discord bot; single use)`),
});

// Only what voice playback needs is cached: guilds and channels (required by
// discord.js), voice states, and the members currently in a voice channel
// (to tell people from bots for the idle timer). Everything else is off.
const inVoice = (member) => Boolean(member.voice?.channelId);
const client = new Client({
  intents: [GatewayIntentBits.Guilds, GatewayIntentBits.GuildVoiceStates],
  makeCache: Options.cacheWithLimits({
    ApplicationCommandManager: 0,
    ApplicationEmojiManager: 0,
    AutoModerationRuleManager: 0,
    BaseGuildEmojiManager: 0,
    DMMessageManager: 0,
    EntitlementManager: 0,
    GuildBanManager: 0,
    GuildEmojiManager: 0,
    GuildForumThreadManager: 0,
    GuildInviteManager: 0,
    GuildMemberManager: { maxSize: 0, keepOverLimit: inVoice },
    GuildMessageManager: 0,
    GuildScheduledEventManager: 0,
    GuildStickerManager: 0,
    GuildTextThreadManager: 0,
    MessageManager: 0,
    PresenceManager: 0,
    ReactionManager: 0,
    ReactionUserManager: 0,
    StageInstanceManager: 0,
    ThreadManager: 0,
    ThreadMemberManager: 0,
    UserManager: 0,
  }),
  sweepers: {
    guildMembers: { interval: 900, filter: () => (member) => !inVoice(member) },
  },
});
const controller = new DiscordController({
  client,
  allowedGuildIds: config.allowedGuildIds,
  audio: createAudioSource(config),
});

const server = createServer(createApiHandler({ pairing, controller, allowedGuildIds: config.allowedGuildIds }));

client.once(Events.ClientReady, (ready) => {
  const allowedHere = ready.guilds.cache.filter((guild) => config.allowedGuildIds.has(guild.id)).size;
  console.log(`[bot] Logged in as ${ready.user.tag}; in ${allowedHere} allowed server(s).`);
  if (config.allowedGuildIds.size === 0) {
    console.log('[bot] Setup mode: ALLOWED_GUILD_IDS is empty, so the bot acts in no server. Pick servers in Moodify Settings.');
  }
  server.listen(config.port, config.host, () => {
    console.log(`[bot] API on http://${config.host}:${config.port} (${pairing.pairedCount} paired app(s)).`);
    pairing.issueCode();
  });
});

let stopping = false;
async function shutdown(signal) {
  if (stopping) return;
  stopping = true;
  console.log(`[bot] ${signal}: leaving voice and shutting down.`);
  controller.leaveAll();
  server.close();
  await client.destroy();
  process.exit(0);
}
process.on('SIGINT', () => shutdown('SIGINT'));
process.on('SIGTERM', () => shutdown('SIGTERM'));

client.on(Events.Error, (error) => console.error('[bot] Discord client error:', error.message));
exitOnRevokedToken({ client, exit: (code) => process.exit(code) });
await loginOnce({ client, token: config.token, exit: (code) => process.exit(code) });
