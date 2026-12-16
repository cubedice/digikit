import { expect, test, vi } from 'vitest';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { DEVICE, bootLocks, lockStep5, locksCard, OVER, PATTERNS, results, rig } from './locks-rig.ts';

// The stock trig copy, paste and undo carries RATTLE's lane as it carries a stock OVER lock (docs/plans/rattle-track-fx.md step 4f,
// finding 389). The locks of step 5 of track 1 (RAT 100 and OVER) are made first by the held turns of rattle-locks-held.device.test.ts.
// Results: out/rattle-locks/copies.json. The SHARC core runs: without the DSP (dsp: 'zero') the held turn of OVER, the stock control
// here, recorded a lock of 0.

describeOn('dt2', 'core/rattle parameter locks: trig copies', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions(DEVICE, { fresh: true });
  const handle = withSession({ ...locksCard(options, 'rattle-locks-copies-', ['fx', 'track-keyboard']), dsp: 'sharc', restart: false });
  test('the trig copy, paste and undo carries the RATTLE lock as the stock OVER lock', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    const { report, save } = results('copies');
    const { sym } = await bootLocks(session);
    const r = rig(session, sym, 'locks-copies');
    try {
      await r.tap('NO');
      await r.selectTrack(1);
      expect(await r.pattern(), 'A01').toBe(PATTERNS);
      await lockStep5(r);
      await r.tap('RECORD'); // grid recording off, as rattle-locks-held leaves it

      // ---- E. trig copy, paste and undo (grid recording): step 5 onto step 7, and the paste repeated undoes it
      await r.tap('RECORD');
      await r.held('TRIG 5', () => r.tap('RECORD'));
      /** step 7's RATTLE locks and its stock OVER lock (the control) */
      const step7 = async () => {
        const l = await r.lanesOf();
        const over = l.lane(0, OVER);
        return { rattle: l.locks(0, 6), over: over < 0 ? -1 : l.value(over, 6) };
      };
      await r.held('TRIG 7', () => r.tap('STOP'));
      const trigPasted = await step7();
      await r.held('TRIG 7', () => r.tap('STOP'));
      const trigUndone = await step7();
      report.copies = { trigPasted, trigUndone };
      save();
      expect(trigPasted.rattle, 'the trig paste carries the RATTLE lock').toEqual({ rat: 100 });
      expect(trigPasted.over, 'as it carries the stock OVER lock').toBeGreaterThan(0);
      expect(trigUndone.rattle.rat !== undefined, "the paste repeated leaves the RATTLE lock as it leaves OVER's").toBe(trigUndone.over >= 0);
      await session.expectNoFault('RATTLE locks: trig copies');
    } finally {
      report.final = { info: await r.info().catch((e) => String(e)) };
      save();
    }
  });
});
