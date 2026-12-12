// Port of YtDlp::pickSearchMatch (src/player/YtDlp.cpp) so the bot picks the
// same video the desktop app would.
export function pickSearchMatch(candidates, expectedDurationSec) {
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
