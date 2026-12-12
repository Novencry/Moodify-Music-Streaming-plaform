import { createHash, randomBytes, randomInt, timingSafeEqual } from 'node:crypto';
import { mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { dirname } from 'node:path';

const MAX_ATTEMPTS = 5;
export const CODE_TTL_MS = 5 * 60 * 1000;
const REISSUE_GAP_MS = 60 * 1000;

function hashToken(token) {
  return createHash('sha256').update(token, 'utf8').digest('hex');
}

export class PairingStore {
  #file;
  #hashes;
  #code = null;
  #attemptsLeft = 0;
  #codeExpiresAt = 0;
  #lastIssuedAt = -Infinity;
  #onCode;
  #now;
  #codeFile;

  // codeFile: where the live code is also written, so Moodify on the same PC
  // (which can read the bot folder) pairs without the user copying it.
  constructor({ file, codeFile = null, onCode = () => {}, now = Date.now }) {
    this.#file = file;
    this.#codeFile = codeFile;
    this.#onCode = onCode;
    this.#now = now;
    this.#hashes = this.#load();
  }

  get pairedCount() {
    return this.#hashes.length;
  }

  issueCode() {
    this.#code = String(randomInt(0, 1_000_000)).padStart(6, '0');
    this.#attemptsLeft = MAX_ATTEMPTS;
    this.#lastIssuedAt = this.#now();
    this.#codeExpiresAt = this.#lastIssuedAt + CODE_TTL_MS;
    this.#writeCodeFile(this.#code);
    this.#onCode(this.#code);
    return this.#code;
  }

  pair(code) {
    if (this.#code !== null && this.#now() >= this.#codeExpiresAt) this.#withdrawCode();
    if (this.#code === null) {
      // A pairing try with no live code prints a fresh one on the bot's own
      // console (never in the reply), at most once a minute.
      if (this.#now() - this.#lastIssuedAt >= REISSUE_GAP_MS) this.issueCode();
      return null;
    }
    if (typeof code !== 'string') return null;
    const expected = Buffer.from(this.#code);
    const given = Buffer.from(code.trim());
    const ok = given.length === expected.length && timingSafeEqual(given, expected);
    if (!ok) {
      this.#attemptsLeft -= 1;
      if (this.#attemptsLeft <= 0) this.#withdrawCode();
      return null;
    }
    this.#withdrawCode();
    const token = randomBytes(32).toString('base64url');
    this.#hashes.push(hashToken(token));
    this.#save();
    return token;
  }

  verify(token) {
    if (typeof token !== 'string' || token.length === 0) return false;
    const given = Buffer.from(hashToken(token), 'hex');
    return this.#hashes.some((hash) => timingSafeEqual(Buffer.from(hash, 'hex'), given));
  }

  revoke(token) {
    const target = hashToken(token);
    const before = this.#hashes.length;
    this.#hashes = this.#hashes.filter((hash) => hash !== target);
    if (this.#hashes.length !== before) this.#save();
    return this.#hashes.length !== before;
  }

  #withdrawCode() {
    this.#code = null;
    this.#writeCodeFile(null);
  }

  #writeCodeFile(code) {
    if (!this.#codeFile) return;
    try {
      if (code === null) {
        rmSync(this.#codeFile, { force: true });
      } else {
        mkdirSync(dirname(this.#codeFile), { recursive: true });
        writeFileSync(this.#codeFile, `${code}\n${new Date(this.#codeExpiresAt).toISOString()}\n`, { mode: 0o600 });
      }
    } catch (error) {
      console.error('[pairing] could not update the pairing code file:', error.message);
    }
  }

  #load() {
    try {
      const parsed = JSON.parse(readFileSync(this.#file, 'utf8'));
      return Array.isArray(parsed.tokenHashes)
        ? parsed.tokenHashes.filter((hash) => /^[0-9a-f]{64}$/.test(hash))
        : [];
    } catch {
      return [];
    }
  }

  #save() {
    mkdirSync(dirname(this.#file), { recursive: true });
    writeFileSync(this.#file, JSON.stringify({ tokenHashes: this.#hashes }, null, 2), { mode: 0o600 });
  }
}
