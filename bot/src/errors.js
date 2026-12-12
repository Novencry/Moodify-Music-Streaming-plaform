// An expected failure whose message is safe to show in the Moodify app.
// `code` and `details` are optional machine-readable extras the API returns
// next to the message (for example code "not_in_voice" with an inviteUrl).
export class BotError extends Error {
  userFacing = true;

  constructor(message, { code, details } = {}) {
    super(message);
    this.code = code;
    this.details = details;
  }
}

// Too many wrong pairing codes in the rolling window; retry after the delay.
export class RateLimitError extends Error {
  constructor(retryAfterSec) {
    super(`Too many wrong pairing codes. Try again in ${retryAfterSec} seconds.`);
    this.retryAfterSec = retryAfterSec;
  }
}
