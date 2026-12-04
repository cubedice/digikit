// core/sound-watch's dispatch on the host (src/cf/sound-watch.c, docs/plans/rattle-track-fx.md step 4b): the stock Sound loader,
// writer, initializer and machine-type write reach CANOPY's clients as they did from core/instrument-play, and RATTLE's after
// them. Either may be missing from the image. The assembly entries are proved in the emulator (CANOPY's persistence tests).
import { buildCHarness } from '@digi/test-support/c-harness';
import { describe, expect, test } from 'vitest';

const harness = (defines: string[]) =>
  buildCHarness({
    sources: ['runtime/platform/sound-watch/tests/dispatch_harness.c'],
    includes: ['runtime/platform/sound-watch/src/cf'],
    defines,
    optimize: '-O2',
  });

const run = (h: ReturnType<typeof harness>, input: string[]) => h.run({ input }).lines;

const calls = ['begin 1000 2000', 'end 1000 1 7001', 'save 3000 1000 1', 'save dead 1000 1', 'init 1000', 'type 1000', 'info'];

describe('core/sound-watch dispatch', () => {
  test('CANOPY and RATTLE: CANOPY first, the instrument bracket outermost, RATTLE keeps its own 16 bytes and no type write', () => {
    expect(run(harness(['WITH_CANOPY', 'WITH_RATTLE']), calls)).toEqual([
      'ip_sa_load_begin 1000 2000 0',
      'rattle_sound_load_begin 1000 2000 52',
      'ip_sound_begin 1000 2000',
      '= 7001',
      'ip_sa_load_end 1000 1 0',
      'rattle_sound_load_end 1000 1 52',
      'ip_sound_end 7001',
      'ip_sa_saved 3000 1000 1',
      'rattle_sound_saved 3000 1000 101',
      '= 101',
      'ip_sa_saved dead 1000 1',
      'rattle_sound_saved dead 1000 0',
      '= 0',
      'ip_sa_reset 1000',
      'rattle_sound_init 1000',
      'ip_sa_reset 1000',
      'info 1 2 1 1',
    ]);
  });

  test('CANOPY alone: the calls of core/instrument-play’s former entries, in their order', () => {
    expect(run(harness(['WITH_CANOPY']), calls)).toEqual([
      'ip_sa_load_begin 1000 2000 0',
      'ip_sound_begin 1000 2000',
      '= 7001',
      'ip_sa_load_end 1000 1 0',
      'ip_sound_end 7001',
      'ip_sa_saved 3000 1000 1',
      '= 101',
      'ip_sa_saved dead 1000 1',
      '= 0',
      'ip_sa_reset 1000',
      'ip_sa_reset 1000',
      'info 1 2 1 1',
    ]);
  });

  test('RATTLE alone: no token, the stock result, and nothing on a machine change', () => {
    expect(run(harness(['WITH_RATTLE']), calls)).toEqual([
      'rattle_sound_load_begin 1000 2000 52',
      '= 0',
      'rattle_sound_load_end 1000 1 52',
      'rattle_sound_saved 3000 1000 1',
      '= 1',
      'rattle_sound_saved dead 1000 1',
      '= 1',
      'rattle_sound_init 1000',
      'info 1 2 1 1',
    ]);
  });

  test('no client: the stock result passes unchanged', () => {
    expect(run(harness([]), calls)).toEqual(['= 0', '= 1', '= 1', 'info 1 2 1 1']);
  });
});
