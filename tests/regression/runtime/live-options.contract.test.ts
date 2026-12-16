import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { afterEach, expect, test, vi } from 'vitest';
import { liveOptions } from './live-options.ts';

const fake = vi.hoisted(() => ({
  claim: vi.fn(() => ({ dir: 'kept', snapshotDir: 'snapshot' })),
  card: vi.fn(async () => 'prepared-card'),
  snapshots: vi.fn<() => string>(),
}));
vi.mock('./devices.ts', () => ({
  FIRMWARE: { dt2: 'test-firmware' },
  daemonBinary: () => 'test-binary',
  cachedRunDir: fake.claim,
  snapshotStore: fake.snapshots,
}));
vi.mock('./live-card.ts', () => ({ liveCard: fake.card }));
afterEach(() => {
  vi.clearAllMocks();
});

test('the cached session prepares the requested selection period only when the card is needed', async () => {
  const options = liveOptions('dt2', { stableBlocks: 0, patchSet: 'phrase' });
  expect(options).toMatchObject({ runDir: 'kept', snapshotDir: 'snapshot', patchSet: 'phrase' });
  expect(fake.card).not.toHaveBeenCalled();
  expect(await options.cardImage?.()).toBe('prepared-card');
  expect(fake.card).toHaveBeenCalledWith('dt2', 'test-firmware', 0);
});

test.each([{ mirror: true }, { fresh: true }])(
  'an isolated run %o shares snapshots and leaves blank card creation to the daemon',
  (mode) => {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'session-options-'));
    try {
      const snapshots = path.join(root, 'snapshots');
      fake.snapshots.mockReturnValue(snapshots);
      const options = liveOptions('dt2', { ...mode, blankCard: true });
      expect(options.runDir).toBeUndefined();
      expect(options.cardImage).toBeUndefined();
      expect(options.snapshotDir).toBe(snapshots);
      expect(fs.statSync(snapshots).isDirectory()).toBe(true);
      expect(fake.claim).not.toHaveBeenCalled();
    } finally {
      fs.rmSync(root, { recursive: true, force: true });
    }
  },
);
