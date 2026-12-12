// Any error nothing else handled ends the bot cleanly instead of leaving a
// silent bot in a voice channel: log one line, leave voice, close the
// Discord client and exit with 1.
export function installLastResort({ proc = process, leaveAll, destroyClient, exit, log = console.error }) {
  let handling = false;
  const handle = async (label, error) => {
    if (handling) return;
    handling = true;
    const first = String(error?.message ?? error).split('\n')[0];
    log(`[bot] ${label}: ${first}. Leaving voice and exiting.`);
    try {
      leaveAll();
    } catch {
      // exiting anyway
    }
    try {
      await destroyClient();
    } catch {
      // exiting anyway
    }
    exit(1);
  };
  proc.on('unhandledRejection', (reason) => handle('Unhandled rejection', reason));
  proc.on('uncaughtException', (error) => handle('Uncaught exception', error));
}
