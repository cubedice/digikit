import { execFileSync } from 'node:child_process';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'vitest';

test('Relay preserves legacy Sound payloads and saves and recalls completed sample references', () => {
  const temp = mkdtempSync(join(tmpdir(), 'relay-sound-'));
  try {
    const exe = join(temp, 'sound');
    execFileSync('cc', [
      '-std=c11',
      '-O2',
      '-ffunction-sections',
      '-fdata-sections',
      '-Wl,--gc-sections',
      '-no-pie',
      '-Isdk/include',
      '-Iports/bindings/include',
      'runtime/platform/relay-track/tests/sound_harness.c',
      'runtime/platform/relay-track/src/image.c',
      '-o',
      exe,
    ]);
    execFileSync(exe);
  } finally {
    rmSync(temp, { recursive: true, force: true });
  }
});
