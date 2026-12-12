export const PROCESS_WATCH_MS = 3_000;

// `process.kill(pid, 0)` sends no signal: ESRCH means the process is gone,
// EPERM means it exists but belongs to someone else.
export function processExists(pid, kill = process.kill) {
  try {
    kill(pid, 0);
    return true;
  } catch (error) {
    return error?.code === 'EPERM';
  }
}

// Calls onGone once, the first time the watched process no longer exists.
// Returns a function that stops the watch.
export function watchProcess({
  pid,
  onGone,
  exists = processExists,
  intervalMs = PROCESS_WATCH_MS,
  timers = globalThis,
}) {
  const timer = timers.setInterval(() => {
    if (exists(pid)) return;
    timers.clearInterval(timer);
    onGone();
  }, intervalMs);
  timer.unref?.();
  return () => timers.clearInterval(timer);
}
