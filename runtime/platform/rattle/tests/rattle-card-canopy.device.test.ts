import fs from 'node:fs';
import path from 'node:path';
import { Session } from '@digi/test-support';
import { expect, onTestFinished, test, vi } from 'vitest';
import { seedModules, seedServices } from '@digi/regression/runtime/card-seed.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { instrumentSymbols } from '@digi/regression/runtime/instrument-symbols.ts';
import { waitInstrumentReady } from '@digi/regression/runtime/instrument-ready.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { moduleArtifact } from '@digi/regression/runtime/module-artifact.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { overlayRecords } from '@digi/regression/runtime/write-safety.ts';
import { withSession } from '@digi/regression/session-handle.ts';
import { cardWith, out, rig, savedCard } from './rattle-card-rig.ts';

// CANOPY occupies the Sound payload positions. RATTLE uses a kit entry (RTKT) and +Drive preset trailer (RTPR).

describeOn('dt2', 'core/rattle values on the card: CANOPY tracks', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions('dt2', { fresh: true });
  const moduleFile = moduleArtifact('dt2', 'digikit/canopy');
  const handle = withSession({
    ...cardWith(
      options,
      'rattle-card-canopy-',
      async (dir) => {
        await seedModules(dir, 'dt2', [{ file: moduleFile, name: 'canopy.dkm', needs: ['machines', 'instrument', 'track-keyboard'] }]);
        await seedServices(dir, 'dt2', ['fx']);
      },
      ['modules/canopy.dkm'],
    ),
    dsp: 'sharc',
    restart: false,
  });
  test('the kit entry and the +Drive trailer: project save, kit reload, preset save and load, cold boot', { timeout: 3_600_000 }, async () => {
    let session = handle.session;
    const cold: Session[] = [];
    onTestFinished(async () => {
      for (const s of cold) await s.close();
    });
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'canopy.json'), `${JSON.stringify(report, null, 2)}\n`);
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['core/rattle', 'core/instrument-play', 'core/track-keyboard', 'core/health'],
    });
    const epoch = Number((await session.status()).epoch);
    await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath });
    await session.client.call('run.mode', { mode: 'free' });
    await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
    let sym = await instrumentSymbols(session, image.plan);
    let cf = async (name: string, index = 0) => (((await session.client.memPeek(sym(name) + 4 * index)) ?? 0) >>> 0);
    await waitInstrumentReady(cf);
    let r = rig(session, sym, 'canopy');
    const admitted = async () => Promise.all(Array.from({ length: 4 }, (_, i) => cf('ip_tracks', i)));
    try {
      await r.tap('NO'); // the stock FILE SYSTEM OK acknowledgement
      // CANOPY on track 1 (canopy-panel.ts chooseCanopy): MACHINE SEL, the last entry of the list, YES twice
      await r.selectTrack(1);
      await r.hold('FUNC', 'SRC');
      await r.keys('DOWN', 20);
      await r.tap('YES');
      await r.tap('YES');
      await pollEmulated(session, admitted, (t) => t.includes(0), { emulatedMs: 60_000, message: 'CANOPY admitted on track 1' });
      await r.shot('canopy-track');
      // RAT 100 and DRIVE 90 on track 1's Sound (kit 0), into the store directly
      await r.plant(0, 90, 100);
      expect(await r.kitSlot(0, 1)).toMatchObject({ drive: 90, rat: 100, set: 1 });

      // ---- 1. the project save: track 1's record is CANOPY's, so its values go into the kit record's tail (RTKT)
      const entries = (await r.info()).kitEntries!;
      await r.projectSave();
      report.save = { info: await r.info(), canopy: await cf('ip_sa_info', 3) };
      save();
      expect((await r.info()).kitEntries, 'the kit entry carries track 1').toBeGreaterThan(entries);

      // ---- 2. the kit reload from Temp (FUNC + NO): the entry restores the CANOPY track
      await r.plant(0, 90, 20);
      await r.patternReload();
      await pollEmulated(session, () => r.kitSlot(0, 1), (v) => v.rat === 100, { emulatedMs: 8000, message: 'the kit reload restored the CANOPY track' });
      report.kitReload = { info: await r.info(), t1: await r.kitSlot(0, 1) };
      save();

      // ---- 3. a +Drive preset of the CANOPY Sound: the trailer after its 0x45a bytes, in the slot's third sector on the card
      await r.selectTrack(1);
      await r.driveSave();
      const afterSave = await r.info();
      expect(afterSave.trailers, 'the preset went out with its trailer').toBeGreaterThan(0);
      const overlay = path.join(session.runDir, 'canopy-preset.overlay.bin');
      await session.client.call('card.overlay', { path: overlay });
      const trailerSectors = Array.from(overlayRecords(fs.readFileSync(overlay)))
        .filter((rec) => rec.data.subarray(0x5a, 0x5e).toString('latin1') === 'RTPR')
        .map((rec) => ({ sector: rec.sector, slot: Math.floor(rec.sector / 8) - 0x2400, values: [...rec.data.subarray(0x5a + 7, 0x5a + 14)] }));
      report.preset = { info: afterSave, trailerSectors };
      save();
      expect(trailerSectors.length, 'a sector with the trailer').toBeGreaterThan(0);
      const third = trailerSectors.at(-1)!;
      expect(third.sector % 8, "the slot's third sector").toBe(2);
      expect([third.values[0], third.values[6]], 'DRIVE and RAT in the trailer').toEqual([90, 100]);
      // the load onto track 2: the read keeps the trailer, the Sound load takes it (its seal holds)
      await r.selectTrack(2);
      await r.driveLoad(() =>
        pollEmulated(session, () => r.kitSlot(0, 2), (v) => v.rat === 100 && v.drive === 90, { emulatedMs: 8000, message: 'the +Drive load gave track 2 the values' }),
      );
      report.presetLoad = { info: await r.info(), t2: await r.kitSlot(0, 2), tracks: await admitted() };
      save();
      expect((await r.info()).trailerLoads, 'through the trailer').toBeGreaterThan(0);

      // ---- 3b. the trailer belongs to the load of its own read: track 2 back to the initial values (no values, so no kit entry for
      // it), a project save and a kit reload. Track 2's record is the preset's (same seal), and its load must not take the preset's
      // values again; track 1 keeps its values through the kit entry.
      await r.unplant(1);
      expect(await r.kitSlot(0, 2), 'track 2 without values').toMatchObject({ set: 0 });
      await r.projectSave();
      const beforeReload = await r.info();
      await r.patternReload();
      await pollEmulated(session, () => r.kitSlot(0, 1), (v) => v.rat === 100, { emulatedMs: 8000, message: 'the kit reload kept track 1' });
      const afterReload = await r.info();
      report.trailerOnce = { before: beforeReload, after: afterReload, t1: await r.kitSlot(0, 1), t2: await r.kitSlot(0, 2) };
      save();
      expect(await r.kitSlot(0, 2), "the kit reload did not take the preset's values for track 2").toMatchObject({ set: 0, rat: 0 });
      expect(afterReload.trailerLoads, 'no trailer applied by the kit reload').toBe(beforeReload.trailerLoads);
      await session.expectNoFault('RATTLE values of CANOPY tracks');

      // ---- 4. a fresh emulator on the written card and the stock project load: the entry restores the CANOPY track
      const saved = await savedCard(session, 'canopy-saved');
      session = await Session.start({ ...options, card: undefined, cardImage: undefined, dsp: 'sharc', env: { DIGI_COLD_RELAX_FS: '1' } });
      cold.push(session);
      const coldEpoch = Number((await session.status()).epoch);
      await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: saved.card });
      await session.client.call('run.mode', { mode: 'free' });
      sym = await instrumentSymbols(session, image.plan);
      cf = async (name: string, index = 0) => (((await session.client.memPeek(sym(name) + 4 * index)) ?? 0) >>> 0);
      await waitInstrumentReady(cf);
      await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: coldEpoch, emulatedMs: 180_000 });
      r = rig(session, sym, 'canopy-cold');
      await r.projectLoad();
      await pollEmulated(session, admitted, (t) => t.includes(0), { emulatedMs: 60_000, message: 'CANOPY admitted on track 1 after the load' });
      report.cold = { info: await r.info(), t1: await r.kitSlot(0, 1), tracks: await admitted() };
      save();
      expect(await r.kitSlot(0, 1), 'the CANOPY track after the cold boot and load').toMatchObject({ drive: 90, rat: 100, set: 1 });
      expect((await r.info()).kitApplied, 'through the kit entry').toBeGreaterThan(0);
      await session.expectNoFault('RATTLE values of CANOPY tracks after a cold boot');
    } finally {
      report.final = { info: await r.info().catch((e) => String(e)) };
      save();
    }
  });
});
