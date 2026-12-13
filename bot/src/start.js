export function stopCurrent(session) {
  session.current?.source.stop();
  session.current = null;
}

// Starts a track on a session. Starts overlap (a /play while the player went
// Idle and playNext ran), so each call takes a generation number and only the
// latest one may take over the player: a superseded start stops the source it
// opened and returns. `session.loading` stays true until the last pending
// start has settled.
export async function startLatest({ session, track, audio, isAttached, play, onChange, log = console.log }) {
  const generation = (session.startGeneration += 1);
  session.pendingStarts += 1;
  session.loading = true;
  onChange();
  const superseded = () => generation !== session.startGeneration || !isAttached();
  try {
    const searchStarted = Date.now();
    const videoId = await audio.resolveVideoId(track);
    const searchMs = Date.now() - searchStarted;
    if (superseded()) return;
    stopCurrent(session);
    const openStarted = Date.now();
    const source = await audio.open(videoId);
    log(`[audio] ${videoId}: match ${(searchMs / 1000).toFixed(1)} s, first audio ${((Date.now() - openStarted) / 1000).toFixed(1)} s (${source.inputType}).`);
    if (superseded()) {
      source.stop();
      return;
    }
    session.current = { track, videoId, source };
    play(source);
  } finally {
    session.pendingStarts -= 1;
    session.loading = session.pendingStarts > 0;
    onChange();
  }
}
