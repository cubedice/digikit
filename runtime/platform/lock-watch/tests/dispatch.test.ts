// core/lock-watch's dispatch on the host (src/cf/lock-watch.c, docs/plans/rattle-track-fx.md step 4b): every due event reaches
// CANOPY's lock capture with the event's lock list, as it did from core/instrument-play, and RATTLE's due client after it with the
// event record and the path. Either may be missing from the image. The assembly entries are proved in the emulator.
import { buildCHarness } from '@digi/test-support/c-harness';
import { describe, expect, test } from 'vitest';

const harness = (defines: string[]) =>
  buildCHarness({
    sources: ['runtime/platform/lock-watch/tests/dispatch_harness.c'],
    includes: ['runtime/platform/lock-watch/src/cf'],
    defines,
    optimize: '-O2',
  });

// a trigless lock on track 3 (the first path), a note with no lock list on track 0 (the second)
const calls = ['due 3 4300a000 43009fac 1', 'due 0 0 43009fac 2', 'info'];

describe('core/lock-watch dispatch', () => {
  test('CANOPY and RATTLE: CANOPY first with the lock list, RATTLE with the event and the path', () => {
    expect(harness(['WITH_CANOPY', 'WITH_RATTLE']).run({ input: calls }).lines).toEqual([
      'ip_lock_capture 3 4300a000',
      'rattle_due 3 43009fac 1',
      'ip_lock_capture 0 0',
      'rattle_due 0 43009fac 2',
      'info 1 1',
    ]);
  });

  test('CANOPY alone: every event, including one with no lock list', () => {
    expect(harness(['WITH_CANOPY']).run({ input: calls }).lines).toEqual(['ip_lock_capture 3 4300a000', 'ip_lock_capture 0 0', 'info 1 1']);
  });

  test('RATTLE alone, and no client', () => {
    expect(harness(['WITH_RATTLE']).run({ input: calls }).lines).toEqual(['rattle_due 3 43009fac 1', 'rattle_due 0 43009fac 2', 'info 1 1']);
    expect(harness([]).run({ input: calls }).lines).toEqual(['info 1 1']);
  });
});
