import fs from 'node:fs';
import path from 'node:path';
import { Session } from "@digi/test-support/device";
import { expect, onTestFinished, test, vi } from 'vitest';
import { seedServices } from '@digi/regression/runtime/card-seed.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { liveProtocol } from '@digi/regression/runtime/protocol.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { expectPollEmulated, pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { BOOT_RECORD_ONLY, ENC, LIVE_KIT, POOL_SLOT, WORK_KITS, cardWith, out, rig, savedCard } from './rattle-card-rig.ts';

// RATTLE's plain Sound payload through the working copy, boot record, +Drive preset, pool, Temp and cold project reload.

describeOn('dt2', 'core/rattle values on the card: plain tracks', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({
    ...cardWith(options, 'rattle-card-plain-', (dir) => seedServices(dir, 'dt2', ['fx'])),
    dsp: 'sharc',
    restart: false,
  });
  test('the payload: working copy, restart, +Drive, pool, project save, reloads, cold boot, an image without RATTLE', { timeout: 3_600_000 }, async () => {
    let session = handle.session;
    const cold: Session[] = [];
    onTestFinished(async () => {
      for (const s of cold) await s.close();
    });
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'plain.json'), `${JSON.stringify(report, null, 2)}\n`);
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT', 'DKRT_SAVE_MODE'], {
      modules: ['core/rattle', 'core/health'],
    });
    const sym = (name: string) => planSymbol(image.plan, name);
    const boot = async (s: Session, card?: string) => {
      const epoch = Number((await s.status()).epoch);
      await s.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: card ?? s.cardPath });
      await s.client.call('run.mode', { mode: 'free' });
      await expectRuntimeUi(s, image.plan, s.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
    };
    await boot(session);
    let r = rig(session, sym, 'plain');
    try {
      await r.tap('NO'); // the stock FILE SYSTEM OK acknowledgement
      report.boot = { info: await r.info(), kit: await r.liveKit() };
      save();
      expect(await r.liveKit(), 'A01 plays kit 0').toBe(0);

      // ---- 1. the views: track 1 RAT 100 and DRIVE 90, track 2 RAT 30; two quiet seconds later the working copy has the payloads
      await r.selectTrack(1);
      await r.extensionPage();
      await r.turnTo(ENC.RAT, 1, 'rat', 100);
      await r.tap('PUSH H');
      await r.turnTo(ENC.DRIVE, 1, 'drive', 90);
      await r.tap('NO');
      await r.selectTrack(2);
      await r.extensionPage();
      await r.turnTo(ENC.RAT, 2, 'rat', 30);
      const tag = [0xd2, 0x52, 0x54, 0x4c, 1];
      const { work1, work2 } = await expectPollEmulated(
        session,
        async () => ({
          work1: await r.payloadOf(WORK_KITS + 0x3c),
          work2: await r.payloadOf(WORK_KITS + 0x3c + 0x455),
        }),
        ({ work1, work2 }) => {
          expect(work1.slice(0, 5), "track 1's record in the working copy").toEqual(tag);
          expect(work2.slice(0, 5), "track 2's record in the working copy").toEqual(tag);
          expect([work1[5], work1[11]], 'DRIVE and RAT').toEqual([90, 100]);
          expect(work2[11], "track 2's RAT").toBe(30);
        },
        { emulatedMs: 6000, message: 'the working copy contains both edited Sounds' },
      );
      report.working = { info: await r.info(), track1: work1, track2: work2 };
      save();

      // ---- 2. DigiKit's restart with the boot record writer alone: the boot loads the working copy, and the payloads come back
      await session.client.call('mem.cf.poke', { addr: sym('DKRT_SAVE_MODE'), value: BOOT_RECORD_ONLY });
      {
        const epoch = Number((await session.status()).epoch);
        const dk = liveProtocol(session);
        await dk.restart();
        await dk.waitForBoot();
        await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
      }
      report.restart = { info: await r.info(), t1: await r.kitSlot(0, 1), t2: await r.kitSlot(0, 2) };
      save();
      expect(await r.kitSlot(0, 1), 'track 1 after the restart').toMatchObject({ drive: 90, rat: 100, set: 1 });
      expect(await r.kitSlot(0, 2), 'track 2 after the restart').toMatchObject({ rat: 30, set: 1 });

      // ---- 3. the pool: track 1 into pool Sound 001
      await r.selectTrack(1);
      await r.poolSave(() =>
        pollEmulated(session, () => r.slot(POOL_SLOT), (v) => v.rat === 100 && v.drive === 90, { emulatedMs: 5000, message: 'pool Sound 001 took the values' }),
      );

      // ---- 4. a +Drive preset of a plain Sound: track 1 saved, loaded onto track 3 (the record's payload)
      await r.selectTrack(1);
      await r.driveSave();
      const payloadLoads = (await r.info()).payloadLoads!;
      await r.selectTrack(3);
      await r.driveLoad(() =>
        pollEmulated(session, () => r.kitSlot(0, 3), (v) => v.rat === 100 && v.drive === 90, { emulatedMs: 5000, message: 'the +Drive load gave track 3 the values' }),
      );
      expect((await r.info()).payloadLoads, 'the load read the payload').toBeGreaterThan(payloadLoads);
      report.drive = { t3: await r.kitSlot(0, 3), info: await r.info() };
      save();

      // ---- 5. the project save writes the payloads into the project's slot and Temp
      const payloads = (await r.info()).payloads!;
      await r.projectSave();
      await r.shot('project-saved');
      expect((await r.info()).payloads, 'the save wrote payloads').toBeGreaterThan(payloads);
      const soundBytes = await r.at((await r.mem.cf(LIVE_KIT)) + 0x34, 0x450);

      // ---- 6. the stock reloads from Temp: the pattern's kit (FUNC + NO) and track 2's Sound (TRK + TRIG 2 + NO)
      await r.selectTrack(1);
      await r.extensionPage();
      await r.turnTo(ENC.RAT, 1, 'rat', 20);
      let loads = await r.soundLoads();
      await r.tap('NO');
      await r.patternReload();
      await r.shot('pattern-reload');
      await pollEmulated(session, () => r.kitSlot(0, 1), (v) => v.rat === 100, { emulatedMs: 5000, message: 'the kit reload restored track 1' });
      report.kitReload = { loads: (await r.soundLoads()) - loads, t1: await r.kitSlot(0, 1), t2: await r.kitSlot(0, 2) };
      save();
      expect(await r.kitSlot(0, 2), 'and track 2').toMatchObject({ rat: 30 });
      await r.selectTrack(2);
      await r.extensionPage();
      await r.turnTo(ENC.RAT, 2, 'rat', 60);
      loads = await r.soundLoads();
      await r.tap('NO');
      await r.soundReload(2);
      await r.shot('sound-reload');
      await pollEmulated(session, () => r.kitSlot(0, 2), (v) => v.rat === 30, { emulatedMs: 5000, message: 'the track sound reload restored track 2' });
      report.soundReload = { loads: (await r.soundLoads()) - loads, t2: await r.kitSlot(0, 2) };
      save();
      // the page reload (the page key and NO) copies the page's stock parameters a halfword at a time: RAT on the extension page and
      // the detail view's values are step 4g's (docs/plans/rattle-track-fx.md). Recorded only.
      await r.selectTrack(2);
      await r.extensionPage();
      await r.turnTo(ENC.RAT, 2, 'rat', 50);
      await r.hold('FX', 'NO');
      await r.shot('page-reload');
      report.pageReload = { t2: await r.kitSlot(0, 2), note: 'step 4g restores RAT here' };
      save();
      await session.expectNoFault('RATTLE values on the card, plain tracks');

      // ---- 7. a fresh emulator on the written card and the stock project load: the payloads come back, the pool's too
      const saved = await savedCard(session, 'plain-saved');
      const coldBoot = async (sessionImage: typeof image) => {
        const s = await Session.start({ ...options, card: undefined, cardImage: undefined, dsp: 'sharc', env: { DIGI_COLD_RELAX_FS: '1' } });
        cold.push(s);
        const epoch = Number((await s.status()).epoch);
        await s.client.firmwareLoad({ syx: sessionImage.syx, base_sha256: sessionImage.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: saved.card });
        await s.client.call('run.mode', { mode: 'free' });
        await expectRuntimeUi(s, sessionImage.plan, s.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
        return s;
      };
      session = await coldBoot(image);
      r = rig(session, sym, 'plain-cold');
      await r.projectLoad();
      await r.shot('project-loaded');
      report.cold = { info: await r.info(), t1: await r.kitSlot(0, 1), t2: await r.kitSlot(0, 2), t3: await r.kitSlot(0, 3), pool1: await r.slot(POOL_SLOT) };
      save();
      expect(await r.kitSlot(0, 1), 'track 1 after the cold boot and load').toMatchObject({ drive: 90, rat: 100, set: 1 });
      expect(await r.kitSlot(0, 2), 'track 2').toMatchObject({ rat: 30, set: 1 });
      expect(await r.kitSlot(0, 3), 'track 3 (the +Drive load)').toMatchObject({ drive: 90, rat: 100, set: 1 });
      expect(await r.slot(POOL_SLOT), 'pool Sound 001').toMatchObject({ drive: 90, rat: 100, set: 1 });
      const loaded = await r.at((await r.mem.cf(LIVE_KIT)) + 0x34, 0x450);
      await session.expectNoFault('RATTLE values after a cold boot');

      // ---- 8. the same card on an image without core/rattle: the project loads as stock, track 1's Sound as with RATTLE
      const stock = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], { modules: ['core/health'] });
      session = await coldBoot(stock);
      const stockRig = rig(session, (n) => planSymbol(stock.plan, n), 'stock');
      await stockRig.projectLoad();
      await stockRig.shot('stock-loaded');
      const stockBytes = await stockRig.at((await stockRig.mem.cf(LIVE_KIT)) + 0x34, 0x450);
      // the parameters (Sound + 0x14, 71 halfwords): parameter 0, the dummy that positions 4..32 load into, is 0 on both
      const params = (b: number[]) => b.slice(0x14, 0x14 + 0x8e);
      report.stock = {
        sameAsRattleRun: params(stockBytes).every((x, i) => x === params(loaded)[i]),
        sameAsBeforeSave: params(stockBytes).every((x, i) => x === params(soundBytes)[i]),
        param0: [stockBytes[0x14], stockBytes[0x15]],
      };
      save();
      expect(params(stockBytes), "track 1's parameters on the stock image").toEqual(params(loaded));
      expect([stockBytes[0x14], stockBytes[0x15]], 'parameter 0').toEqual([0, 0]);
      await stockRig.tap('PLAY');
      await waitEmulated(session, 1500);
      await stockRig.tap('STOP');
      await session.expectNoFault('the RATTLE project on a stock image');
    } finally {
      report.final = { info: await r.info().catch((e) => String(e)) };
      save();
    }
  });
});
