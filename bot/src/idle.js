export const IDLE_LEAVE_MS = 5 * 60 * 1000;

// Event-driven idle timer: callers report changes (someone joined or left,
// a track started or stopped) and a single timeout runs only while the bot
// is quiet, meaning no humans in its channel or nothing playing. Nothing
// polls.
export class IdleWatch {
  #timer = null;
  #onIdle;
  #limitMs;
  #timers;

  constructor({ onIdle, limitMs = IDLE_LEAVE_MS, timers = globalThis }) {
    this.#onIdle = onIdle;
    this.#limitMs = limitMs;
    this.#timers = timers;
  }

  get armed() {
    return this.#timer !== null;
  }

  update({ humans, playing }) {
    const quiet = humans === 0 || !playing;
    if (!quiet) {
      this.stop();
      return;
    }
    if (this.#timer !== null) return;
    this.#timer = this.#timers.setTimeout(() => {
      this.#timer = null;
      this.#onIdle();
    }, this.#limitMs);
    this.#timer.unref?.();
  }

  stop() {
    if (this.#timer === null) return;
    this.#timers.clearTimeout(this.#timer);
    this.#timer = null;
  }
}
