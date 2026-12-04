import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { beforeAll, afterAll, expect, test } from 'vitest';
let dir: string, binary: string, panelBinary: string, modBinary: string;
beforeAll(() => {
  dir = fs.mkdtempSync(path.join(os.tmpdir(), 'canopy-native-'));
  binary = path.join(dir, 'test');
  panelBinary = path.join(dir, 'panel');
  modBinary = path.join(dir, 'mod');
  const root = path.resolve(import.meta.dirname, '../../..');
  const src = path.join(root, 'runtime/platform/instrument-play/src/cf');
  execFileSync(
    'cc',
    [
      '-std=c11',
      '-Wall',
      '-Wextra',
      '-Werror',
      '-fsanitize=undefined',
      '-fno-pie',
      '-no-pie',
      '-I' + path.join(root, 'ports/bindings/include'),
      '-I' + path.join(root, 'sdk/include'),
      path.join(import.meta.dirname, 'canopy-native.c'),
      ...['src-state.c', 'src-display.c', 'src-lock-packed.c', 'status.c', 'preset.c'].map((p) => path.join(src, p)),
      path.join(root, 'runtime/platform/instrument-play/src/cf/src-pages.c'),
      '-o',
      binary,
    ],
    { timeout: 20000 },
  );
  execFileSync(
    'cc',
    [
      '-std=c11',
      '-Wall',
      '-Wextra',
      '-Werror',
      '-fsanitize=undefined',
      '-fno-pie',
      '-no-pie',
      path.join(import.meta.dirname, 'canopy-panel.c'),
      '-o',
      panelBinary,
    ],
    { timeout: 20000 },
  );
  execFileSync(
    'cc',
    [
      '-std=c11',
      '-Wall',
      '-Wextra',
      '-Werror',
      '-fsanitize=undefined',
      '-DDK_SERVICE',
      '-ffunction-sections',
      '-Wl,--gc-sections',
      path.join(import.meta.dirname, 'canopy-native-mod.c'),
      path.join(src, 'src-mod.c'),
      '-o',
      modBinary,
    ],
    { timeout: 20000 },
  );
});
test('the Fold MOD bank remaps only the last three CANOPY destinations on supported voices', () => {
  execFileSync(modBinary, { timeout: 2000 });
});
test('the KEYBOARD view gives CANOPY tracks to the track keyboard and records them through the stock note action', () => {
  expect(execFileSync(panelBinary, { encoding: 'utf8', timeout: 2000 }).trim()).toBe('ok');
});
afterAll(() => {
  if (dir) fs.rmSync(dir, { recursive: true, force: true });
});
test.each([
  'held-lock',
  'shared-keyboard',
  'shared-keyboard-queue',
  'lock-paint',
  'live-lock',
  'paint',
  'diagrams',
  'tone',
  'fm-envelope',
  'routing',
  'values',
  'delayed',
  'overflow',
  'alternate',
  'attach',
  'tick',
  'track',
  'header',
])('native SRC: %s', (scenario) => {
  expect(execFileSync(binary, [scenario], { encoding: 'utf8', timeout: 2000 }).trim()).toBe('ok');
});
