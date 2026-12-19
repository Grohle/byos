// The runner's life in its log (server.log next to the Windows program, or stderr): when it
// starts, every way it can end (an exception nobody caught, a signal, the exit itself) with the
// time and the exit code, and promise rejections nobody handled. The runner must never end
// without a line saying why: a window whose runner is gone silently can only show "Failed to
// fetch" (seen 19-12 on 0.10.0).
//
// Exit codes (the launcher, desktop/windows/launcher.c, writes them in the same log):
//   0   asked to stop (window closed, Ctrl+C, "Restart to Update")
//   70  an exception nobody caught
//   75  the listening socket closed by itself
//   76  the address the launcher asked for is taken (it then starts the runner on a new one)

import { appendFileSync, mkdirSync } from 'node:fs';
import path from 'node:path';

export const EXIT_CRASH = 70;
export const EXIT_SOCKET_CLOSED = 75;
export const EXIT_PORT_TAKEN = 76;

// One line: "2026-12-19T13:44:39.123Z [server 1234] text". Never throws: a log that cannot be
// written must not be the reason the runner stops.
export function lifeLogger(file, { pid = process.pid, now = () => new Date(), write } = {}) {
  const out = write ?? ((line) => {
    if (!file) { process.stderr.write(line); return; }
    try {
      appendFileSync(file, line);
    } catch (e) {
      if (e.code !== 'ENOENT') throw e;
      mkdirSync(path.dirname(file), { recursive: true }); // its folder was removed meanwhile
      appendFileSync(file, line);
    }
  });
  return (msg) => {
    const line = `${now().toISOString()} [server ${pid}] ${String(msg).replace(/\r?\n/g, '\n    ')}\n`;
    try { out(line); } catch { /* disk full, file gone: nothing better to do */ }
  };
}

function describe(e) {
  if (e instanceof Error) return e.stack || `${e.name}: ${e.message}`;
  try { return typeof e === 'string' ? e : JSON.stringify(e); } catch { return String(e); }
}

// Hooks the process' last moments to log(). stop(reason) is the runner's orderly stop (it
// ends with process.exit(0)). Returns a function that removes the hooks (tests).
export function installCrashLogging(proc, log, { stop, started = Date.now() } = {}) {
  const uptime = () => `${Math.round((Date.now() - started) / 1000)} s after the start`;
  const onUncaught = (e, origin) => {
    log(`stopping: ${origin === 'unhandledRejection' ? 'a promise rejection' : 'an exception'} nobody caught, ${uptime()}: ${describe(e)}`);
    proc.exit(EXIT_CRASH);
  };
  // Logged, and the runner keeps serving: one failed request must not take the window with it.
  const onRejection = (reason) => log(`a promise rejection nobody handled (the runner keeps running): ${describe(reason)}`);
  const onExit = (code) => log(`exit, code ${code}, ${uptime()}`);
  const signals = ['SIGINT', 'SIGTERM', 'SIGHUP', 'SIGBREAK'];
  const onSignal = (sig) => {
    log(`signal ${sig}: stopping`);
    if (stop) stop(sig); else proc.exit(0);
  };
  proc.on('uncaughtException', onUncaught);
  proc.on('unhandledRejection', onRejection);
  proc.on('exit', onExit);
  for (const s of signals) proc.on(s, onSignal);
  return () => {
    proc.off('uncaughtException', onUncaught);
    proc.off('unhandledRejection', onRejection);
    proc.off('exit', onExit);
    for (const s of signals) proc.off(s, onSignal);
  };
}
