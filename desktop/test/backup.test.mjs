// ByOS backups from the UI (backup.js, BackupCommands.kt): only checked arguments reach byos-cli;
// the fake CLI walks list, make, save, restore from a file and delete.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { existsSync, mkdtempSync, writeFileSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { backupName, buildArgs, MOCK_CLI, UsageError } from '../lib/cli.mjs';

const dir = path.resolve(os.tmpdir(), 'byos-backups');
const file = path.join(dir, 'x.tar');

test('backup arguments are checked', () => {
  assert.deepEqual(buildArgs('backup-list', { device: 'usb' }), ['--device', 'usb', 'backup-list']);
  assert.deepEqual(buildArgs('backup-create', { out: dir }), ['backup-create', '--pull', '--overwrite', '--out', dir]);
  assert.deepEqual(buildArgs('backup-create', {}), ['backup-create']);
  assert.deepEqual(buildArgs('backup-pull', { name: 'byos-backup-20261215-1042.tar', out: dir }),
    ['backup-pull', '--overwrite', '--out', dir, '--', 'byos-backup-20261215-1042.tar']);
  assert.deepEqual(buildArgs('backup-restore', { name: 'byos-backup-auto-20261208-2100.tar' }), ['backup-restore', '--', 'byos-backup-auto-20261208-2100.tar']);
  assert.deepEqual(buildArgs('backup-delete', { name: 'byos-backup-before-restore-20261214-1810-2.tar' }), ['backup-delete', '--', 'byos-backup-before-restore-20261214-1810-2.tar']);
  assert.deepEqual(buildArgs('backup-push', { file, restore: true }), ['backup-push', '--restore', '--', file]);
  assert.deepEqual(buildArgs('backup-show', { file }), ['backup-show', '--', file]);
  for (const bad of ['../byos-backup-20261215-1042.tar', 'byos-backup-20261215-1042.tar.tmp', 'Music/x.flac', 'byos-backup-2026-1042.tar', 42]) {
    assert.throws(() => backupName(bad), UsageError, String(bad));
  }
  assert.throws(() => buildArgs('backup-push', { file: 'relative.tar' }), UsageError);
  assert.throws(() => buildArgs('backup-pull', { name: 'byos-backup-20261215-1042.tar', out: 'rel' }), UsageError);
});

function mock(args, env = {}) {
  const r = spawnSync(process.execPath, [MOCK_CLI, ...args], { encoding: 'utf8', env: { ...process.env, BYOS_MOCK_CONFIRM_MS: '0', ...env } });
  return r.stdout.trim().split('\n').map((l) => JSON.parse(l));
}

test('the fake CLI walks the backup flows', () => {
  const cfg = mkdtempSync(path.join(os.tmpdir(), 'byos-bak-'));
  const g = ['--config', cfg];
  const list = mock([...g, 'backup-list']).at(-1);
  assert.equal(list.ok, true);
  assert.equal(list.backups.length, 2);
  const out = path.join(cfg, 'pc');
  const made = mock([...g, 'backup-create', '--pull', '--overwrite', '--out', out]).at(-1);
  assert.equal(made.ok, true);
  assert.ok(existsSync(made.file));
  assert.equal(mock([...g, 'backup-list']).at(-1).backups.length, 3);
  const saved = mock([...g, 'backup-pull', '--overwrite', '--out', out, '--', 'byos-backup-auto-20261208-2100.tar']).at(-1);
  assert.equal(saved.ok, true);
  assert.equal(saved.contents.podcasts, 2);
  // a good file goes up and the HiBy asks; a bad one never leaves the computer
  const pushed = mock([...g, 'backup-push', '--restore', '--', made.file]).at(-1);
  assert.equal(pushed.state, 'applied');
  const bad = path.join(cfg, 'bad.tar'); writeFileSync(bad, 'not a backup');
  assert.equal(mock([...g, 'backup-push', '--restore', '--', bad]).at(-1).code, 'invalid');
  assert.equal(mock([...g, 'backup-restore', '--', 'byos-backup-20261215-1042.tar'], { BYOS_MOCK_SCENARIO: 'companion_declined' }).at(-1).state, 'declined');
  assert.equal(mock([...g, 'backup-delete', '--', 'byos-backup-20261215-1042.tar']).at(-1).deleted, true);
  assert.equal(mock([...g, 'backup-list']).at(-1).backups.some((b) => b.name === 'byos-backup-20261215-1042.tar'), false);
});
