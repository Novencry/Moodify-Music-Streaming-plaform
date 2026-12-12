// Discord close code for an invalid or reset bot token.
const INVALID_TOKEN_CLOSE = 4004;

export function describeLoginFailure(error) {
  const code = error?.code;
  if (code === 'TokenInvalid' || code === INVALID_TOKEN_CLOSE || /invalid token/i.test(error?.message ?? '')) {
    return 'Discord rejected DISCORD_BOT_TOKEN (invalid or reset). Copy a new token from the Developer Portal into bot/.env.';
  }
  if (code === 'DisallowedIntents' || code === 4014) {
    return 'Discord refused the requested gateway intents. Check the bot settings in the Developer Portal.';
  }
  return `Could not log in to Discord: ${error?.message ?? error}`;
}

// One login attempt. On failure the process exits with a clear message;
// there is deliberately no retry loop, so a bad token never hammers Discord.
export async function loginOnce({ client, token, exit, log = console.error }) {
  try {
    await client.login(token);
    return true;
  } catch (error) {
    log(`[bot] Not starting: ${describeLoginFailure(error)}`);
    exit(1);
    return false;
  }
}

// A token revoked while running closes the gateway with 4004: stop instead
// of reconnecting.
export function exitOnRevokedToken({ client, exit, log = console.error }) {
  client.on('shardDisconnect', (event) => {
    if (event?.code !== INVALID_TOKEN_CLOSE) return;
    log(`[bot] Stopping: ${describeLoginFailure({ code: INVALID_TOKEN_CLOSE })}`);
    exit(1);
  });
}

const LOOPBACK_HOSTS = new Set(['127.0.0.1', '::1', '[::1]', 'localhost']);

export function isLoopbackHost(host) {
  return LOOPBACK_HOSTS.has(String(host).trim().toLowerCase());
}

// The API is plain HTTP with a bearer token, so a non-loopback bind must be
// a conscious choice. Returns whether a warning was logged.
export function warnIfExposed({ host, port, log = console.warn }) {
  if (isLoopbackHost(host)) return false;
  log(`[api] WARNING: bound to ${host}, so the API is reachable from the network over plain HTTP. `
    + `Publish it only as 127.0.0.1:${port}:${port} (Docker: -p 127.0.0.1:${port}:${port}) or behind a TLS reverse proxy.`);
  return true;
}

// A listen failure (most often the port is taken because the bot is already
// running) ends the process with a clear line instead of an uncaught stack
// trace. The Discord client is destroyed first so the gateway session closes.
export function exitOnServerError({ server, client, port, exit, log = console.error }) {
  server.on('error', async (error) => {
    log(error?.code === 'EADDRINUSE'
      ? `[api] port ${port} is already in use: is the bot already running?`
      : `[api] could not start the HTTP server: ${error?.message ?? error}`);
    try {
      await client.destroy();
    } catch {
      // exiting anyway
    }
    exit(1);
  });
}
