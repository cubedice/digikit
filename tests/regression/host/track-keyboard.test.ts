import { execFileSync } from 'node:child_process';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { test } from 'vitest';

test('tracks own chord notes independently and schedule direct and arpeggiated playback', () => {
  const directory = mkdtempSync(join(tmpdir(), 'digikit-track-keyboard-'));
  const root = resolve(import.meta.dirname, '../../..');
  const module = join(root, 'runtime/platform/track-keyboard');
  const binary = join(directory, 'keys');
  try {
    execFileSync(
      'cc',
      [
        '-std=c11',
        '-O2',
        '-Wall',
        '-Wextra',
        '-Werror',
        '-fsanitize=undefined',
        join(module, 'src/track-keyboard.c'),
        join(module, 'src/performance.c'),
        join(module, 'src/live-chord.c'),
        join(module, 'src/split-play.c'),
        join(module, 'src/track-valid.c'),
        join(module, 'src/track-config.c'),
        join(module, 'src/track-service.c'),
        join(module, 'src/tonnetz.c'),
        join(module, 'tests/track-capture-host.c'),
        join(module, 'src/track-pattern.c'),
        join(module, 'src/track-record.c'),
        join(module, 'src/track-native.c'),
        join(module, 'src/track-pool.c'),
        join(module, 'src/track-pool-fw.c'),
        join(module, 'tests/track-keyboard.c'),
        join(module, 'tests/track-native.c'),
        join(module, 'tests/track-pool.c'),
        '-o',
        binary,
      ],
      // A guard against a compiler that hangs, not a speed check: thirteen files take 4 s on an idle machine, 13 s beside
      // twice as many busy loops as cores, and passed 20 s in a merge gate run.
      { timeout: 120_000 },
    );
    execFileSync(binary, { timeout: 10_000 });
  } finally {
    rmSync(directory, { recursive: true, force: true });
  }
}, 150_000);

function testStorage(source: string, flags: string[] = []) {
  const directory = mkdtempSync(join(tmpdir(), 'digikit-track-storage-'));
  const root = resolve(import.meta.dirname, '../../..');
  const module = join(root, 'runtime/platform/track-keyboard');
  const binary = join(directory, 'storage');
  try {
    execFileSync(
      'cc',
      [
        '-std=c11',
        '-O2',
        '-Wall',
        '-Wextra',
        '-Werror',
        '-fsanitize=undefined',
        ...flags,
        '-I',
        join(root, 'runtime/core/include'),
        '-I',
        join(root, 'ports/bindings/include'),
        join(module, 'src/track-valid.c'),
        join(module, 'src/track-config.c'),
        join(module, 'src/track-pattern.c'),
        join(module, 'src/track-record.c'),
        join(module, 'tests', source),
        '-o',
        binary,
      ],
      { timeout: 20_000 },
    );
    execFileSync(binary, { timeout: 10_000 });
  } finally {
    rmSync(directory, { recursive: true, force: true });
  }
}

test('pattern storage preserves unreadable keyboard data and clipboard attachments without allocating for RATTLE-only loads', () => {
  testStorage('track-pattern-fw.c');
}, 30_000);

test('trig copy and undo preserve sparse locks and recorded chords within the clipboard heap budget', () => {
  // The firmware addresses a native pattern with a 32-bit pointer.
  testStorage('track-step-fw.c', ['-no-pie']);
}, 30_000);

test('native One Shot chords can reattack their helpers through sample tails', () => {
  const directory = mkdtempSync(join(tmpdir(), 'digikit-track-pool-admission-'));
  const root = resolve(import.meta.dirname, '../../..');
  const module = join(root, 'runtime/platform/track-keyboard');
  const binary = join(directory, 'pool-admission');
  try {
    execFileSync(
      'cc',
      [
        '-std=c11',
        '-O2',
        '-Wall',
        '-Wextra',
        '-Werror',
        '-fsanitize=undefined',
        '-I',
        join(root, 'runtime/core/include'),
        '-I',
        join(root, 'sdk/include'),
        join(module, 'src/track-keyboard.c'),
        join(module, 'src/performance.c'),
        join(module, 'src/track-valid.c'),
        join(module, 'src/track-config.c'),
        join(module, 'src/track-native.c'),
        join(module, 'src/track-pool.c'),
        join(module, 'src/track-pool-fw.c'),
        join(module, 'tests/track-pool-admission.c'),
        '-o',
        binary,
      ],
      { timeout: 20_000 },
    );
    execFileSync(binary, { timeout: 10_000 });
  } finally {
    rmSync(directory, { recursive: true, force: true });
  }
}, 30_000);
