// An expected failure whose message is safe to show in the Moodify app.
export class BotError extends Error {
  userFacing = true;
}
