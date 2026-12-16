import { expect, test, vi } from 'vitest';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { liveProtocol } from '@digi/regression/runtime/protocol.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { DEVICE, BOOT_RECORD_ONLY, bootLocks, LIVE_KIT, liveRecord, locksCard, OVER, results, rig, seedHeld } from './locks-rig.ts';

// RATTLE's locks in the stores (docs/plans/rattle-track-fx.md step 4f, finding 389): the preset save of a held trig gives the saved
// Sound its 0, 69 and 70 back and the trig's RATTLE values; the working copy after a lock change has RATTLE's entries unused and RTLK
// in the record's stream, and DigiKit's restart with the boot record writer alone (DKRT_SAVE_MODE 2) brings the locks back. The
// locks are made first by the held turns of
// rattle-locks-held.device.test.ts and the live recording of rattle-locks-live.device.test.ts. Results: out/rattle-locks/store.json.
// No DSP (dsp: 'zero'): what this file checks is ColdFire state (lanes, records, the card), and so is what it makes; the SHARC is the
// emulator's heaviest part, and the files that need it (-held, -copies, -canopy) run beside this one.

describeOn('dt2', 'core/rattle parameter locks: presets and the working copy', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions(DEVICE, { fresh: true });
  const handle = withSession({ ...locksCard(options, 'rattle-locks-store-', ['fx', 'track-keyboard']), dsp: 'zero', restart: false });
  test('the preset save of a held trig, the working copy, a restart with the boot record writer alone', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    const { report, save } = results('store');
    const { image, sym } = await bootLocks(session);
    const r = rig(session, sym, 'locks-store');
    const call = <T = unknown>(method: string, params: Record<string, unknown> = {}) => session.client.call<T>(method, params);
    try {
      await seedHeld(r, session);
      const live = await liveRecord(r, session);
      expect(live.ratSteps.length, 'the live-recorded RAT lock of track 3').toBeGreaterThan(0);
      await r.selectTrack(1);

      // ---- J. the preset save of held step 5 (SAVE P-LOCK AS PRESET into the first +Drive slot), loaded onto track 4: RAT 100 (the
      // lock) over the Sound's values, and the Sound's parameter 0 as it was (no lane code saved into it)
      const snapshots = (await r.info()).snapshots!;
      await r.tap('RECORD');
      await r.held('TRIG 5', async () => {
        await r.tap('PRESET');
        await waitEmulated(session, 600);
        for (let i = 0; i < 8; i++) await r.tap('UP');
        await r.shot('plock-preset-slots');
        await r.tap('YES');
        await waitEmulated(session, 800);
      });
      await r.shot('plock-preset-name');
      await r.tap('YES');
      await waitEmulated(session, 600);
      await r.tap('YES');
      await waitEmulated(session, 3500);
      for (let i = 0; i < 3; i++) await r.tap('NO');
      await r.tap('RECORD');
      await r.selectTrack(4);
      await r.tap('PRESET');
      await waitEmulated(session, 300);
      for (let i = 0; i < 4; i++) await r.tap('UP');
      await r.tap('YES');
      await waitEmulated(session, 900);
      for (let i = 0; i < 8; i++) await r.tap('UP');
      await r.tap('YES');
      await waitEmulated(session, 1500);
      for (let i = 0; i < 3; i++) await r.tap('NO');
      const kit = await r.mem.cf(LIVE_KIT);
      const param0 = await r.at(kit + 0x34 + 3 * 0x450 + 0x14, 2);
      const preset = { info: await r.info(), t4: await r.kitSlot(4), param0 };
      report.preset = preset;
      save();
      expect(preset.info.snapshots, 'the snapshot was fixed').toBeGreaterThan(snapshots);
      expect(preset.t4, "track 4 took the trig's values: RAT 100 over the Sound's").toMatchObject({ rat: 100, drive: 40, set: 1 });
      expect(param0, 'parameter 0 of the saved Sound as the Sound had it').toEqual([0, 0]);
      await r.selectTrack(1);

      // ---- K. the working copy after the lock changes: A01's record has RATTLE's lanes as unused entries and RTLK in its stream; no
      // entry of track 1 is index 0's id 0 or index 70's id 1 (LFO1 SPEED)
      await pollEmulated(session, r.work, (w) => w.tags.includes('RTLK'), { emulatedMs: 8000, message: "the working copy's record took RTLK" });
      const working = await r.work();
      report.working = working;
      save();
      expect(working.rtlkLanes, "RTLK carries track 1's lanes 0 and 69 and track 3's lane 0").toBe(3);
      expect(working.track1Ids, "track 1's only stock entry is OVER's (id 74)").toEqual([74]);

      // ---- L. DigiKit's restart with the boot record writer alone: the boot loads the working copy, the lanes come back
      await call('mem.cf.poke', { addr: sym('DKRT_SAVE_MODE'), value: BOOT_RECORD_ONLY });
      {
        const epoch = Number((await session.status()).epoch);
        const dk = liveProtocol(session);
        await dk.restart();
        await dk.waitForBoot();
        await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
      }
      const lanes = await r.lanesOf();
      const restarted = { s5: lanes.locks(0, 4), s3: lanes.locks(0, 2), s9: lanes.locks(0, 8), over: lanes.lane(0, OVER), info: await r.info() };
      report.restart = restarted;
      save();
      expect(restarted, 'the locks after the restart').toMatchObject({ s5: { rat: 100 }, s3: { drive: 100 }, s9: { tone: 10 } });
      expect(restarted.over, "and the stock OVER lock").toBeGreaterThanOrEqual(0);
      expect(restarted.info.rebuilt, 'rebuilt from RTLK').toBeGreaterThan(0);

      await session.expectNoFault('RATTLE locks: presets and the working copy');
    } finally {
      report.final = { info: await r.info().catch((e) => String(e)) };
      save();
    }
  });
});
