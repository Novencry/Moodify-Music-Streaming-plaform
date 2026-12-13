// Duration rule ported from YtDlp::pickSearchMatch (src/player/YtDlp.cpp).
// The bot adds one step the desktop gets from its Spotify page lookup:
// results whose title names the song come first, so a same-length video of
// another song (a TV medley, the next album track) is never picked over it.
function pickByDuration(candidates, expectedDurationSec) {
  if (!(expectedDurationSec > 0)) return candidates.length === 0 ? -1 : 0;

  const tolerance = Math.max(15, expectedDurationSec * 0.1);
  let unmeasured = -1;
  for (let i = 0; i < candidates.length; i += 1) {
    const duration = candidates[i].durationSec;
    if (!(duration > 0)) {
      if (unmeasured < 0) unmeasured = i;
      continue;
    }
    if (Math.abs(duration - expectedDurationSec) <= tolerance) return i;
  }
  return unmeasured;
}

function normalize(text) {
  return String(text ?? '')
    .toLowerCase()
    .normalize('NFKD')
    .replace(/[̀-ͯ]/g, '')
    .replace(/[^\p{L}\p{N}]+/gu, ' ')
    .trim();
}

// "Song (Remastered 2011)" and "Song - Live" are matched as "song".
export function coreTitle(title) {
  return normalize(String(title ?? '').split(/\s[-–—]\s|\s*[([]/)[0]);
}

export function titleMatches(candidateTitle, wantedTitle) {
  const wanted = coreTitle(wantedTitle);
  if (!wanted) return false;
  return ` ${normalize(candidateTitle)} `.includes(` ${wanted} `);
}

// Words that mark a result as something other than the plain recording.
const VARIANT = /\b(video|live|medley|tonight show|loop|hours?|remix|slowed|sped|reverb|nightcore|8d|karaoke|instrumental|cover)\b|\//i;

function isVariant(candidateTitle, wantedTitle) {
  const match = VARIANT.exec(candidateTitle ?? '');
  return match !== null && !String(wantedTitle).toLowerCase().includes(match[0].toLowerCase());
}

// Tries, in order: results naming the song and nothing else, results naming
// the song, every result; each through the duration rule.
export function pickSearchMatch(candidates, expectedDurationSec, wantedTitle = '') {
  const tiers = [];
  if (coreTitle(wantedTitle)) {
    const named = candidates.map((_, i) => i).filter((i) => titleMatches(candidates[i].title, wantedTitle));
    tiers.push(named.filter((i) => !isVariant(candidates[i].title, wantedTitle)), named);
  }
  for (const tier of tiers) {
    const picked = pickByDuration(tier.map((i) => candidates[i]), expectedDurationSec);
    if (picked >= 0) return tier[picked];
  }
  return pickByDuration(candidates, expectedDurationSec);
}
