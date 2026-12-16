import { expect, test, vi } from 'vitest';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { DEVICE, bootLocks, locksCard, PATTERN_BYTES, PATTERNS, results, rig, seedHeld } from './locks-rig.ts';

// The stock track and pattern copy, paste and undo carry RATTLE's lanes (docs/plans/rattle-track-fx.md step 4f, finding 389). The
// locks are made first by the held turns of rattle-locks-held.device.test.ts (track 1: RAT 100 on step 5, DRIVE 100 on the trigless
// step 3, TONE 10 on step 9). Results: out/rattle-locks/pattern.json.
// No DSP (dsp: 'zero'): what this file checks is ColdFire state (lanes, records, the card), and so is what it makes; the SHARC is the
// emulator's heaviest part, and the files that need it (-held, -copies, -canopy) run beside this one.

describeOn('dt2', 'core/rattle parameter locks: track and pattern copies', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions(DEVICE, { fresh: true });
  const handle = withSession({ ...locksCard(options, 'rattle-locks-pattern-', ['fx', 'track-keyboard']), dsp: 'zero', restart: false });
  test('the track and pattern copy, paste and undo carry the lanes', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    const { report, save } = results('pattern');
    const { sym } = await bootLocks(session);
    const r = rig(session, sym, 'locks-pattern');
    try {
      await seedHeld(r, session);
      await r.tap('RECORD'); // grid recording on, as the trig copies of rattle-locks-copies leave it

      // ---- F. track copy, paste and undo: track 1 onto track 2 (FUNC + RECORD, FUNC + STOP)
      await r.hold('FUNC', 'RECORD');
      await r.selectTrack(2);
      await r.hold('FUNC', 'STOP');
      let lanes = await r.lanesOf();
      const trackPasted = { s5: lanes.locks(1, 4), s3: lanes.locks(1, 2), s9: lanes.locks(1, 8) };
      await r.hold('FUNC', 'STOP');
      lanes = await r.lanesOf();
      const trackUndone = { s5: lanes.locks(1, 4), lane0: lanes.lane(1, 0) };
      await r.tap('RECORD');
      await r.selectTrack(1);
      // ---- G. pattern copy, paste and undo: A01 onto A02 (FUNC + RECORD, PTN + TRIG 2, FUNC + STOP), back to A01
      await r.hold('FUNC', 'RECORD');
      await r.hold('PTN', 'TRIG 2');
      await pollEmulated(session, r.pattern, (p) => p === PATTERNS + PATTERN_BYTES, { emulatedMs: 5000, message: 'A02' });
      const a02Used = (await r.lanesOf()).used(); // the card's project has stock locks of its own
      await r.hold('FUNC', 'STOP');
      lanes = await r.lanesOf();
      const patternPasted = { s5: lanes.locks(0, 4), s9: lanes.locks(0, 8) };
      await r.hold('FUNC', 'STOP');
      lanes = await r.lanesOf();
      const patternUndone = { s5: lanes.locks(0, 4), used: lanes.used(), lane0: lanes.lane(0, 0) };
      await r.hold('PTN', 'TRIG 1');
      await pollEmulated(session, r.pattern, (p) => p === PATTERNS, { emulatedMs: 5000, message: 'A01 again' });
      report.copies = { trackPasted, trackUndone, patternPasted, patternUndone };
      save();
      expect(trackPasted, 'the track paste carries the lanes').toEqual({ s5: { rat: 100 }, s3: { drive: 100 }, s9: { tone: 10 } });
      expect(trackUndone, 'and its undo removes them').toEqual({ s5: {}, lane0: -1 });
      expect(patternPasted, 'the pattern paste carries them').toEqual({ s5: { rat: 100 }, s9: { tone: 10 } });
      expect(patternUndone, 'and its undo').toEqual({ s5: {}, used: a02Used, lane0: -1 });
      await session.expectNoFault('RATTLE locks: track and pattern copies');
    } finally {
      report.final = { info: await r.info().catch((e) => String(e)) };
      save();
    }
  });
});
