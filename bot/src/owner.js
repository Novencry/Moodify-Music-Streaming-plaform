// Who the bot follows: the owner of its Discord application, or the user id
// pasted in OWNER_USER_ID, which wins. `fetchApplication` is
// `client.application.fetch()` (Discord GET /applications/@me); a team-owned
// application is followed through the team owner.
export async function resolveOwnerId({ fetchApplication, override = null, log = console.error }) {
  if (override) return override;
  let application;
  try {
    application = await fetchApplication();
  } catch (error) {
    log(`[bot] Could not ask Discord who owns this application: ${error?.message ?? error}`);
    return null;
  }
  const owner = application?.owner;
  const id = owner && 'ownerId' in owner ? owner.ownerId : owner?.id;
  return typeof id === 'string' && id ? id : null;
}
