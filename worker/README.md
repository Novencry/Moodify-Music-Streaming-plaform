# Diagnostics ingest worker (GitHub via Cloudflare)

GitHub has no anonymous POST endpoint, so Moodify's always-on
diagnostics reports are relayed through this tiny free-tier
Cloudflare Worker: client → worker (Bearer shared secret) → GitHub
Issue (server-side fine-grained PAT). Reports then show up as issues
labelled `diagnostics` in the repo.

## Deploy (one time, ~5 minutes, free)

1. Create a free Cloudflare account, then **Workers & Pages →
   Create → Worker** with any name (e.g. `moodify-diagnostics`).
2. Replace the worker code with the full contents of
   [`diagnostics.js`](diagnostics.js), then **Deploy**. Note the
   worker URL (`https://moodify-diagnostics.<you>.workers.dev`).
3. In the worker's **Settings → Variables and Secrets**, add:
   - `GITHUB_TOKEN` (Secret): a GitHub **fine-grained personal access
     token** scoped to this repo only, **Issues: Read and write**.
   - `DIAGNOSTICS_SECRET` (Secret): a long random string you invent.
   - `GITHUB_REPO` (plain variable, optional): `owner/repo`.
4. In this repo's **Settings → Secrets and variables → Actions**, add:
   - `DIAGNOSTICS_ENDPOINT_URL` = the worker URL from step 2.
   - `DIAGNOSTICS_SHARED_SECRET` = the same random string as step 3.
5. Cut the next release. The release workflow bakes both values into
   the build (`MOODIFY_DIAGNOSTICS_URL` / `MOODIFY_DIAGNOSTICS_TOKEN`),
   and installs then flush their local outbox on next launch.

Until this is deployed, releases bake nothing and reports simply
queue locally in `<app-data>/diagnostics-outbox` (the behavior since
3.2.1). You can also test a worker URL today without a release via
the `MOODIFY_DIAGNOSTICS_ENDPOINT` environment variable.

## Abuse notes

The shared secret is baked into the installer (extractable), so the
worker's real protections are: payload shape check, 64 KB cap, and
per-IP rate limiting (6 reports/hour/isolate). Anyone extracting the
secret can still file some junk issues — rotate both secrets if that
happens. The GitHub token itself never ships in the binary.
