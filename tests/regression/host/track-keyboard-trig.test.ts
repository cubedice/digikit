import { execFileSync } from 'node:child_process';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'vitest';

test.each([
  [
    'scenes',
    [
      'scenes-model',
      'scenes-catalog',
      'scenes-control',
      'scenes-view',
      'mod-lanes',
      'track-pool-fw',
      'track-pool',
      'motion',
      'motion-store',
    ],
  ],
  ['scenes-draw', ['scenes-catalog', 'scenes-draw', 'mod-panel']],
] as const)(
  '%s uses the performance panel without changing the underlying sound',
  (name, sources) => {
    const temp = mkdtempSync(join(tmpdir(), 'digikit-scenes-'));
    try {
      const module = 'runtime/platform/track-keyboard';
      const binary = join(temp, name);
      execFileSync(
        'cc',
        [
          '-std=c11',
          '-ffunction-sections',
          '-Wl,--gc-sections',
          '-O2',
          '-Wall',
          '-Wextra',
          '-Werror',
          '-fsanitize=undefined',
          '-no-pie',
          '-Iports/bindings/include',
          '-Isdk/include',
          ...sources.map((source) => join(module, 'src', source + '.c')),
          join(module, 'tests', name + '.c'),
          '-o',
          binary,
        ],
        { timeout: 20_000 },
      );
      execFileSync(binary, { timeout: 10_000 });
    } finally {
      rmSync(temp, { recursive: true, force: true });
    }
  },
  30_000,
);

test('TRIG views keep stock controls separate from custom edits and held-step locks', () => {
  const temp = mkdtempSync(join(tmpdir(), 'digikit-track-keyboard-trig-'));
  try {
    const module = 'runtime/platform/track-keyboard';
    const binary = join(temp, 'trig');
    execFileSync(
      'cc',
      [
        '-std=c11',
        '-O2',
        '-Wall',
        '-Wextra',
        '-Werror',
        '-fsanitize=undefined',
        '-no-pie',
        '-Iports/bindings/include',
        join(module, 'src/track-keyboard.c'),
        join(module, 'src/performance.c'),
        join(module, 'src/performance-view.c'),
        join(module, 'src/split-view.c'),
        join(module, 'src/track-valid.c'),
        join(module, 'src/track-config.c'),
        join(module, 'src/trig-view.c'),
        join(module, 'src/chord-edit.c'),
        join(module, 'src/progression-view.c'),
        join(module, 'src/tonnetz.c'),
        join(module, 'src/tonnetz-draw.c'),
        join(module, 'src/progression-draw.c'),
        join(module, 'src/image.c'),
        join(module, 'tests/trig-view.c'),
        '-o',
        binary,
      ],
      { timeout: 20_000 },
    );
    execFileSync(binary, { timeout: 10_000 });
  } finally {
    rmSync(temp, { recursive: true, force: true });
  }
}, 30_000);

test('TRIG repaint reuses a current runtime poll and responds to same-block changes', () => {
  const temp = mkdtempSync(join(tmpdir(), 'digikit-track-keyboard-runtime-'));
  try {
    const binary = join(temp, 'runtime');
    execFileSync(
      'cc',
      [
        '-std=c11',
        '-O2',
        '-Wall',
        '-Wextra',
        '-Werror',
        '-fsanitize=undefined',
        '-ffunction-sections',
        '-fdata-sections',
        '-Wl,--gc-sections',
        '-Iruntime/core/include',
        '-Iruntime/platform/ui/include',
        '-Iports/bindings/include',
        '-Isdk/include',
        'runtime/platform/track-keyboard/tests/track-runtime.c',
        '-o',
        binary,
      ],
      { timeout: 20_000 },
    );
    execFileSync(binary, { timeout: 10_000 });
  } finally {
    rmSync(temp, { recursive: true, force: true });
  }
}, 30_000);
