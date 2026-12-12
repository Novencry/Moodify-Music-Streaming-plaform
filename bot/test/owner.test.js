import assert from 'node:assert/strict';
import { test } from 'node:test';
import { resolveOwnerId } from '../src/owner.js';

const USER = '400000000000000001';
const TEAM_OWNER = '400000000000000002';
const OVERRIDE = '400000000000000003';

// discord.js: a user-owned application has a User as owner, a team-owned one
// a Team whose ownerId names the team's owner.
class FakeUser {
  constructor(id) {
    this.id = id;
  }
}
class FakeTeam {
  constructor(ownerId) {
    this.id = '400000000000000099';
    this.ownerId = ownerId;
  }
}

test('the owner of a user-owned application is that user', async () => {
  assert.equal(await resolveOwnerId({ fetchApplication: async () => ({ owner: new FakeUser(USER) }) }), USER);
});

test('a team-owned application is followed through the team owner, not the team id', async () => {
  assert.equal(await resolveOwnerId({ fetchApplication: async () => ({ owner: new FakeTeam(TEAM_OWNER) }) }), TEAM_OWNER);
});

test('OWNER_USER_ID overrides Discord and needs no fetch', async () => {
  let fetched = false;
  const id = await resolveOwnerId({
    override: OVERRIDE,
    fetchApplication: async () => { fetched = true; return { owner: new FakeUser(USER) }; },
  });
  assert.equal(id, OVERRIDE);
  assert.equal(fetched, false);
});

test('an unknown owner or a failed fetch gives null instead of throwing', async () => {
  const logs = [];
  const log = (line) => logs.push(line);
  assert.equal(await resolveOwnerId({ fetchApplication: async () => ({ owner: null }), log }), null);
  assert.equal(await resolveOwnerId({ fetchApplication: async () => ({ owner: new FakeTeam(null) }), log }), null);
  assert.equal(await resolveOwnerId({ fetchApplication: async () => { throw new Error('offline'); }, log }), null);
  assert.equal(logs.length, 1);
  assert.match(logs[0], /offline/);
});
