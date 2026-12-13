import { existsSync } from 'node:fs';
import { createServer } from 'node:http';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Client, Events, GatewayIntentBits, Options } from 'discord.js';
import { createAnnouncer } from './announce.js';
import { createApiHandler } from './api.js';
import { createAudioSource } from './audio.js';
import { ConfigError, loadConfig } from './config.js';
import { DiscordController } from './controller.js';
import { installLastResort } from './lastresort.js';
import { MePlay } from './me.js';
import { resolveOwnerId } from './owner.js';
import { PairingStore } from './pairing.js';
import { exitOnRevokedToken, exitOnServerError, loginOnce, warnIfExposed } from './startup.js';
import { watchProcess } from './watch.js';

// Every log line starts with the time, so .bot.log shows where startup and
// each song's wait go.
for (const name of ['log', 'error']) {
  const write = console[name].bind(console);
  console[name] = (...args) => write(new Date().toTimeString().slice(0, 8) + '.' + String(Date.now() % 1000).padStart(3, '0'), ...args);
}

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

const me = new MePlay({
  client,
  controller,
  allowedGuildIds: config.allowedGuildIds,
  resolveOwner: () => resolveOwnerId({
    fetchApplication: () => client.application.fetch(),
    override: config.ownerUserId,
  }),
  exitWhenDone: config.exitWhenDone,
  announce: createAnnouncer({ client }),
  // Scheduled, not awaited: the request that ended the play must get its
  // reply before the process exits.
  shutdown: async (code) => {
    setTimeout(() => shutdown(code), 300);
  },
});

const server = createServer(createApiHandler({ pairing, controller, me, allowedGuildIds: config.allowedGuildIds }));
exitOnServerError({ server, client, port: config.port, exit: (code) => process.exit(code) });

client.once(Events.ClientReady, async (ready) => {
  const scope = config.allowedGuildIds.size === 0
    ? 'any server it is in'
    : `${ready.guilds.cache.filter((guild) => config.allowedGuildIds.has(guild.id)).size} allowed server(s)`;
  console.log(`[bot] Logged in as ${ready.user.tag}; acting in ${scope}.`);
  await me.refreshOwner();
  console.log(me.ownerStatus().ownerKnown
    ? '[bot] Owner account known; Play in Discord follows it.'
    : '[bot] Owner account unknown: set OWNER_USER_ID so Play in Discord can find you.');
  server.listen(config.port, config.host, () => {
    console.log(`[bot] API on http://${config.host}:${config.port} (${pairing.pairedCount} paired app(s)).`);
    warnIfExposed({ host: config.host, port: config.port });
    pairing.issueCode();
  });
});

let stopping = false;
async function shutdown(code, label = 'shutting down') {
  if (stopping) return;
  stopping = true;
  console.log(`[bot] ${label}: leaving voice and exiting with ${code}.`);
  controller.leaveAll();
  server.close();
  await client.destroy();
  process.exit(code);
}
process.on('SIGINT', () => shutdown(0, 'SIGINT'));
process.on('SIGTERM', () => shutdown(0, 'SIGTERM'));

installLastResort({
  leaveAll: () => {
    stopping = true;
    controller.leaveAll();
    server.close();
  },
  destroyClient: () => client.destroy(),
  exit: (code) => process.exit(code),
});

if (config.moodifyPid) {
  watchProcess({
    pid: config.moodifyPid,
    onGone: () => {
      me.abort('Moodify closed');
      shutdown(0, 'Moodify closed');
    },
  });
}

client.on(Events.Error, (error) => console.error('[bot] Discord client error:', error.message));
exitOnRevokedToken({ client, exit: (code) => process.exit(code) });
await loginOnce({ client, token: config.token, exit: (code) => process.exit(code) });
