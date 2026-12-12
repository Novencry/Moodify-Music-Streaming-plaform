// Moodify diagnostics ingest shim (Cloudflare Worker, free tier).
//
// GitHub has no anonymous POST endpoint, so diagnostics_reports are
// relayed here: the Moodify client POSTs its snapshot JSON to this
// worker (with a shared Bearer secret), and the worker files it as a
// GitHub issue using a fine-grained PAT kept server-side. The PAT and
// the shared secret never ship in the app binary's repo history — the
// client only carries the worker URL + shared secret (baked at release
// time from GitHub Actions secrets, like the Groq key).
//
// Deploy: see README.md in this folder. Required secrets:
//   GITHUB_TOKEN        fine-grained PAT: this repo only, Issues RW
//   DIAGNOSTICS_SECRET  random string, must match the client's
//                       MOODIFY_DIAGNOSTICS_TOKEN bake value
// Optional vars:
//   GITHUB_REPO         "owner/repo" (default below)

const DEFAULT_REPO = "Novencry/Moodify-Music-Streaming-plaform";
const MAX_BODY_BYTES = 65536;
const MAX_ISSUE_BODY_CHARS = 60000;
const WINDOW_MS = 60 * 60 * 1000;
const MAX_PER_IP_PER_WINDOW = 6;

// Best-effort per-isolate rate limiting (resets on worker recycle;
// good enough to blunt spam from a leaked shared secret).
const hits = new Map();

export default {
  async fetch(request, env) {
    if (request.method !== "POST") {
      return new Response("Method Not Allowed", { status: 405 });
    }
    const secret = env.DIAGNOSTICS_SECRET || "";
    if (!secret || request.headers.get("Authorization") !== `Bearer ${secret}`) {
      return new Response("Unauthorized", { status: 401 });
    }

    const ip = request.headers.get("CF-Connecting-IP") || "unknown";
    const now = Date.now();
    const windowHits = (hits.get(ip) || []).filter((t) => now - t < WINDOW_MS);
    if (windowHits.length >= MAX_PER_IP_PER_WINDOW) {
      return new Response("Too Many Requests", { status: 429 });
    }
    windowHits.push(now);
    hits.set(ip, windowHits);

    const declaredLength = Number(request.headers.get("Content-Length"));
    if (Number.isFinite(declaredLength) && declaredLength > MAX_BODY_BYTES) {
      return new Response("Payload Too Large", { status: 413 });
    }
    const body = await request.text();
    if (new TextEncoder().encode(body).length > MAX_BODY_BYTES) {
      return new Response("Payload Too Large", { status: 413 });
    }

    let report;
    try {
      report = JSON.parse(body);
    } catch {
      return new Response("Bad JSON", { status: 400 });
    }
    // Shape-check against DiagnosticsReporter::collectSnapshot keys so
    // random payloads don't become issues.
    if (!report || typeof report !== "object" ||
        !("appVersion" in report && "os" in report && "installId" in report)) {
      return new Response("Unexpected payload shape", { status: 400 });
    }

    const repo = env.GITHUB_REPO || DEFAULT_REPO;
    const collectedSecs = Number(report.collectedSecs);
    const collected = new Date((Number.isFinite(collectedSecs) ? collectedSecs : 0) * 1000);
    const when = Number.isNaN(collected.getTime()) ? "unknown-time" : collected.toISOString();
    const appVersion = String(report.appVersion || "")
      .replace(/[^0-9.]/g, "")
      .slice(0, 20) || "?";
    const title = `Diagnostics ${appVersion} ${when}` +
      (report.crashedLastSession === true ? " (crashed last session)" : "");
    const prefix = "Automated diagnostics report from the Moodify crash reporter.\n\n```json\n";
    const suffix = "\n```\n";
    const room = MAX_ISSUE_BODY_CHARS - prefix.length - suffix.length;
    // Backticks are escaped so report text cannot close the code fence.
    const json = JSON.stringify(report, null, 2).replaceAll("`", "\\u0060");
    const ghBody = prefix + json.slice(0, room) + suffix;

    const ghResp = await fetch(
      `https://api.github.com/repos/${repo}/issues`,
      {
        method: "POST",
        headers: {
          "Authorization": `Bearer ${env.GITHUB_TOKEN}`,
          "Accept": "application/vnd.github+json",
          "Content-Type": "application/json",
          "User-Agent": "moodify-diagnostics-worker",
        },
        body: JSON.stringify({ title, body: ghBody, labels: ["diagnostics"] }),
      },
    );
    if (!ghResp.ok) {
      return new Response(`GitHub API ${ghResp.status}`, { status: 502 });
    }
    return new Response("Accepted", { status: 202 });
  },
};
