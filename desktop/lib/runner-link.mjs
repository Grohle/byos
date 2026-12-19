// The page and its runner (server.mjs): what a failed request means, and what to do when the
// runner comes back. Shared by the page (/runner-link.js) and the tests.
//
// A request that never got an answer (fetch rejects: "Failed to fetch") means the runner is not
// there: code "runner_unreachable", never "usage" (that is the runner refusing a request; seen
// 19-12 on 0.10.0: "This request is not valid" for a runner that had stopped).

export const UNREACHABLE = 'runner_unreachable';

// The code of a failed api() call: the runner's own code when it sent one, else from the status.
export function failureCode(e) {
  if (!e) return 'internal';
  if (e.unreachable) return UNREACHABLE;
  if (typeof e.code === 'string' && e.code) return e.code;
  const s = e.status;
  if (s === 503) return 'no_cli';
  if (s === 400 || s === 404 || s === 409 || s === 413) return 'usage';
  if (s === 401 || s === 403 || s === 421) return 'session';
  return 'internal';
}

// fetch() failed without an answer (network error, the runner gone). An AbortError is the page's
// own doing, not the runner's absence.
export function isUnreachable(err) {
  return !!err && err.name !== 'AbortError' && (err.name === 'TypeError' || err.unreachable === true);
}

// When /api/info answers again: the same runner (boot id unchanged) carries on; a new runner
// (the launcher started it again) has none of the old jobs, so the page loads again.
export function afterReconnect(knownBoot, info) {
  if (!info || typeof info.boot !== 'string') return 'resume';
  if (knownBoot && info.boot !== knownBoot) return 'reload';
  return 'resume';
}

// How long to wait before the next look for the runner (ms): quick at first, then every 3 s.
export function retryDelay(attempt) {
  return attempt < 5 ? 500 : attempt < 15 ? 1000 : 3000;
}
