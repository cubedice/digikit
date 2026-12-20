import { Session } from "@digi/test-support/device";
import { expect, onTestFinished, test, vi } from 'vitest';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { DEVICE, bootLocks, liveRecord, locksCard, OVER, results, rig, savedCard, seedHeld } from './locks-rig.ts';

// RATTLE's locks through a project save, a cold boot and the stock project load (docs/plans/rattle-track-fx.md step 4f, finding 389):
// the lanes are rebuilt from RTLK, and on track 1 only the lanes of OVER and RATTLE's indices come back (no lock of index 70 as an
// LFO1 SPEED lock). The locks are made first by the held turns of rattle-locks-held.device.test.ts and the live recording of
// rattle-locks-live.device.test.ts. Results: out/rattle-locks/cold.json.
// No DSP (dsp: 'zero'): what this file checks is ColdFire state (lanes, records, the card), and so is what it makes; the SHARC is the
// emulator's heaviest part, and the files that need it (-held, -copies, -canopy) run beside this one.

describeOn('dt2', 'core/rattle parameter locks: save, cold boot and load', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions(DEVICE, { fresh: true });
  const handle = withSession({ ...locksCard(options, 'rattle-locks-cold-', ['fx', 'track-keyboard']), dsp: 'zero', restart: false });
  test('a project save, a fresh emulator on the written card and the stock project load', { timeout: 3_600_000 }, async () => {
    let session = handle.session;
    const cold: Session[] = [];
    onTestFinished(async () => {
      for (const s of cold) await s.close();
    });
    const { report, save } = results('cold');
    const { image, sym } = await bootLocks(session);
    let r = rig(session, sym, 'locks-cold');
    try {
      await seedHeld(r, session);
      const live = await liveRecord(r, session);
      expect(live.ratSteps.length, 'the live-recorded RAT lock of track 3').toBeGreaterThan(0);
      await r.selectTrack(1);

      // ---- N. a project save, a fresh emulator on the written card and the stock project load: the lanes rebuilt from RTLK, and on
      // track 1 only the lanes of OVER and RATTLE's indices (no LFO1 SPEED lock came back from a lane of 70)
      await r.hold('FUNC', 'SETTINGS');
      await waitEmulated(session, 300);
      await r.tap('YES');
      await waitEmulated(session, 4000);
      const savedWork = await r.work();
      await session.expectNoFault('RATTLE locks before the cold boot');
      const card = await savedCard(session, 'locks-saved');
      session = await Session.start({ ...options, card: undefined, cardImage: undefined, dsp: 'zero', env: { DIGI_COLD_RELAX_FS: '1' } });
      cold.push(session);
      const epoch = Number((await session.status()).epoch);
      await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card });
      await session.client.call('run.mode', { mode: 'free' });
      await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
      r = rig(session, sym, 'locks-cold-boot');
      await r.tap('SETTINGS');
      await waitEmulated(session, 300);
      for (let i = 0; i < 3; i++) {
        await r.tap('YES');
        await waitEmulated(session, 500);
      }
      await r.tap('YES');
      await waitEmulated(session, 6000);
      await r.shot('project-loaded');
      const lanes = await r.lanesOf();
      const indices1 = Array.from({ length: 80 }, (_, l) => lanes.header(l)).filter((h) => h[1] === 0).map((h) => h[0]!).toSorted((a, b) => a - b);
      const loaded = { s5: lanes.locks(0, 4), s3: lanes.locks(0, 2), s9: lanes.locks(0, 8), track3: lanes.locks(2, live.ratSteps[0]!), indices1, savedWork, info: await r.info() };
      report.cold = loaded;
      save();
      expect(savedWork.track1Ids, "the saved record's entries of track 1: OVER's alone").toEqual([74]);
      expect(loaded, 'the locks after the cold boot and the project load').toMatchObject({ s5: { rat: 100 }, s3: { drive: 100 }, s9: { tone: 10 } });
      expect(loaded.track3.rat, "track 3's live-recorded lock").toBe(live.rats[0]);
      expect(loaded.indices1, "track 1's lanes: RATTLE's 0 and 69 and OVER's 67, nothing else").toEqual([0, OVER, 69]);
      await session.expectNoFault('RATTLE locks after a cold boot');
    } finally {
      report.final = { info: await r.info().catch((e) => String(e)) };
      save();
    }
  });
});
