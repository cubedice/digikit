import fs from 'node:fs';
import path from 'node:path';
import { oledPng, repoRoot, Session } from '@digi/test-support';
import { afterAll, beforeAll, expect, onTestFinished, test, vi } from 'vitest';
import { seedModules, seedServices } from '@digi/regression/runtime/card-seed.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { instrumentSymbols } from '@digi/regression/runtime/instrument-symbols.ts';
import { waitInstrumentReady } from '@digi/regression/runtime/instrument-ready.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { memory } from '@digi/regression/runtime/memory.ts';
import { moduleArtifact } from '@digi/regression/runtime/module-artifact.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { liveProtocol } from '@digi/regression/runtime/protocol.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { expectPollEmulated, pollEmulated } from '@digi/regression/runtime/waits.ts';
import { cardAfter, overlayRecords } from '@digi/regression/runtime/write-safety.ts';
import { withSession } from '@digi/regression/session-handle.ts';

// RATTLE's values with the Sound on the card (docs/plans/rattle-track-fx.md step 4d, finding 387) on the emulated DTII:
// - plain tracks: the payload in the Sound record through the working copy and a restart that writes the boot record alone
//   (DKRT_SAVE_MODE 2), a +Drive preset, the pool, a project save, the stock reloads from Temp (FUNC + NO on the main screen reloads
//   the pattern's kit, TRK + TRIG + NO the track's Sound), a cold boot and the stock project load, then the same project on an image
//   without core/rattle;
// - CANOPY tracks: the kit entry RTKT through a project save, the kit reload and a cold boot, and a +Drive preset's trailer RTPR, with
//   the slot's third sector read back from the card.
// Results and screenshots: out/rattle-card/.

const EXTENSION_PAGE = 36;
const ENC = { DRIVE: 1, RAT: 8 } as const;
/** the store's slots (store.c): kit k track t is 16 k + t, pool Sound p is 16 * 129 + p, 8 bytes each */
const POOL_SLOT = 16 * 129;
const KITS = 0x426532b8;
const KIT_BYTES = 0x5574;
const LIVE_KIT = 0x80004704;
/** the firmware's working copy: the project file at arena + 0x110 (finding 374), kit k's record at + 0xae0200 + 0x5800 k */
const WORK_KITS = 0x4099d698 + 0xae0200;
/** DigiKit's restart with the boot record writer alone (finding 40) */
const BOOT_RECORD_ONLY = 2;

interface Values {
  drive: number;
  tone: number;
  sag: number;
  cab: number;
  out: number;
  rout: number;
  rat: number;
  set: number;
}

function cardWith<T extends { firmware: string }>(
  options: T,
  prefix: string,
  fill: (dir: string) => Promise<void>,
  selection: string[] = [],
) {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, prefix));
  beforeAll(async () => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await fill(seed);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith(prefix)) throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  return { ...options, cardImage: () => seededCard('dt2', options.firmware, seed, { selection }) };
}

const out = path.join(repoRoot(), 'out', 'rattle-card');
const bytes = (w: number) => [w >>> 24, (w >>> 16) & 0xff, (w >>> 8) & 0xff, w & 0xff];
const s8 = (b: number) => (b > 127 ? b - 256 : b);

/** The panel, the store and the card helpers of one emulator session. */
function rig(session: Session, sym: (name: string) => number, tag: string) {
  const { edge, tap, turn } = acknowledgedPanel(session);
  const mem = memory(session);
  let shots = 0;
  const shot = async (name: string) => {
    await waitEmulated(session, 200);
    const f = await session.client.framebufferGet({ hash: true, data: true });
    fs.writeFileSync(path.join(out, `${tag}-${String(shots++).padStart(2, '0')}-${name}.png`), oledPng(new Uint8Array(Buffer.from(f.data_b64!, 'base64')), 4));
  };
  const hold = async (modifier: string, key: string) => {
    await edge(modifier, true);
    try {
      await waitEmulated(session, 100);
      await tap(key);
    } finally {
      await edge(modifier, false);
    }
    await waitEmulated(session, 500);
  };
  const keys = async (key: string, n: number) => {
    for (let i = 0; i < n; i++) await tap(key);
  };
  const slot = async (index: number): Promise<Values> => {
    const [a, b] = await mem.words(sym('rattle_store') + 8 * index, 2);
    const [drive, tone, sag, cab] = bytes(a!);
    const [o, rout, rat, set] = bytes(b!);
    return { drive: drive!, tone: tone!, sag: sag!, cab: cab!, out: s8(o!), rout: rout!, rat: rat!, set: set! };
  };
  /** Values into a slot directly (DRIVE and RAT over the initial values): the CANOPY session sets them without the views. */
  const plant = async (index: number, drive: number, rat: number) => {
    await session.client.call('mem.cf.poke', { addr: sym('rattle_store') + 8 * index, value: ((drive << 24) | (64 << 16) | (20 << 8) | 1) >>> 0 });
    await session.client.call('mem.cf.poke', { addr: sym('rattle_store') + 8 * index + 4, value: ((rat << 8) | 1) >>> 0 });
  };
  /** A slot back to the initial values (no values), as the views leave a Sound whose seven values are the initial ones. */
  const unplant = async (index: number) => {
    await session.client.call('mem.cf.poke', { addr: sym('rattle_store') + 8 * index, value: 0 });
    await session.client.call('mem.cf.poke', { addr: sym('rattle_store') + 8 * index + 4, value: 0 });
  };
  const kitSlot = (kit: number, track: number) => slot(16 * kit + (track - 1));
  const liveKit = async () => ((await mem.cf(LIVE_KIT)) - KITS) / KIT_BYTES;
  const info = async () => {
    const w = await mem.words(sym('rattle_card_info'), 12);
    const names = ['payloads', 'payloadLoads', 'kitEntries', 'kitApplied', 'poolEntries', 'poolApplied', 'poolLeftOut', 'trailers', 'trailerReads', 'trailerLoads', 'workWrites', 'workRefusals'];
    return Object.fromEntries(names.map((n, i) => [n, w[i]!])) as Record<string, number>;
  };
  const soundLoads = async () => (await mem.words(sym('sw_info'), 1))[0]!;
  /** n bytes at any ColdFire address */
  const at = async (addr: number, n: number) => {
    const base = addr - (addr % 4);
    const words = await mem.words(base, Math.ceil((addr - base + n) / 4));
    return words.flatMap(bytes).slice(addr - base, addr - base + n);
  };
  /** the 14 bytes of a Sound record's positions 4..28 step 4 */
  const payloadOf = async (record: number) => {
    const b = await at(record + 0x24, 0x32);
    return Array.from({ length: 7 }, (_, i) => [b[8 * i]!, b[8 * i + 1]!]).flat();
  };
  const selectTrack = (n: number) => hold('TRK', `TRIG ${n}`);
  const debug = () => mem.words(sym('rattle_ui_debug'), 8);
  const extensionPage = async () => {
    for (let i = 0; i < 4 && (await debug())[6] !== EXTENSION_PAGE; i++) {
      await tap('FX');
      await waitEmulated(session, 400);
    }
    expect((await debug())[6], 'the Track FX extension page').toBe(EXTENSION_PAGE);
  };
  /** turn an encoder until the live kit's Sound of the track reaches `want` */
  const turnTo = async (encoder: number, track: number, field: keyof Values, want: number) => {
    for (let i = 0; i < 80; i++) {
      const v = await kitSlot(await liveKit(), track);
      const got = v.set ? v[field] : field === 'drive' ? 40 : 0;
      if (got === want) return;
      const far = Math.abs(want - got);
      await turn(encoder, (want > got ? 1 : -1) * (far > 12 ? 30 : far > 4 ? 8 : 2));
    }
    throw new Error(`encoder ${encoder}: ${field} did not reach ${want}`);
  };
  // the stock PRESET menu, left column: LOAD and SAVE (+Drive), MANAGE, POOL (as CANOPY's sound-transfer test drives it)
  const presetMenu = async (entry: number) => {
    await tap('PRESET');
    await waitEmulated(session, 300);
    await keys('UP', 4);
    await keys('DOWN', entry);
    await tap('YES');
    await waitEmulated(session, 600);
  };
  const leaveMenus = async () => {
    for (let i = 0; i < 3; i++) {
      await tap('NO');
      await waitEmulated(session, 250);
    }
  };
  const confirmSave = async () => {
    await tap('YES'); // the proposed name
    await waitEmulated(session, 600);
    await tap('YES'); // the tags page: SAVE
    await waitEmulated(session, 3500);
  };
  const driveSave = async () => {
    await presetMenu(1);
    await keys('UP', 8);
    await tap('YES');
    await waitEmulated(session, 600);
    await confirmSave();
    await leaveMenus();
  };
  const driveLoad = async () => {
    await presetMenu(0);
    await waitEmulated(session, 900);
    await keys('UP', 8);
    await tap('YES');
    await waitEmulated(session, 1500);
    await leaveMenus();
  };
  const poolSave = async () => {
    await presetMenu(3);
    await keys('UP', 8);
    await tap('RIGHT');
    await waitEmulated(session, 400);
    await tap('YES');
    await waitEmulated(session, 600);
    await confirmSave();
    await leaveMenus();
  };
  /** FUNC + SETTINGS, YES: the stock quick save into the project's slot and Temp */
  const projectSave = async () => {
    await hold('FUNC', 'SETTINGS');
    await waitEmulated(session, 300);
    await tap('YES');
    await waitEmulated(session, 4000);
  };
  /** SETTINGS, YES three times, YES: the stock project load of slot 001 (CANOPY's persistence test) */
  const projectLoad = async () => {
    await tap('SETTINGS');
    await waitEmulated(session, 300);
    for (let i = 0; i < 3; i++) {
      await tap('YES');
      await waitEmulated(session, 500);
    }
    await tap('YES');
    await waitEmulated(session, 6000);
  };
  /** FUNC + NO on the main screen: the stock reload of the pattern (sequence and kit) from Temp */
  const patternReload = () => hold('FUNC', 'NO');
  /** TRK + TRIG n + NO: the stock reload of track n's Sound from Temp */
  const soundReload = async (n: number) => {
    await edge('TRK', true);
    await edge(`TRIG ${n}`, true);
    try {
      await waitEmulated(session, 100);
      await tap('NO');
    } finally {
      await edge(`TRIG ${n}`, false);
      await edge('TRK', false);
    }
    await waitEmulated(session, 800);
  };
  return {
    edge, tap, turn, mem, shot, hold, keys, slot, plant, unplant, kitSlot, liveKit, info, soundLoads, at, payloadOf, selectTrack, extensionPage,
    turnTo, driveSave, driveLoad, poolSave, projectSave, projectLoad, patternReload, soundReload,
  };
}

/** The guest's card writes so far over the session's card: the card a fresh emulator powers up with. */
async function savedCard(session: Session, name: string) {
  const overlay = path.join(session.runDir, `${name}.overlay.bin`);
  await session.client.call('card.overlay', { path: overlay });
  if (!session.cardPath) throw new Error('No source card');
  return { card: cardAfter(session.cardPath, overlay, path.join(session.runDir, name)), overlay };
}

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
      await r.poolSave();
      await pollEmulated(session, () => r.slot(POOL_SLOT), (v) => v.rat === 100 && v.drive === 90, { emulatedMs: 5000, message: 'pool Sound 001 took the values' });

      // ---- 4. a +Drive preset of a plain Sound: track 1 saved, loaded onto track 3 (the record's payload)
      await r.selectTrack(1);
      await r.driveSave();
      const payloadLoads = (await r.info()).payloadLoads!;
      await r.selectTrack(3);
      await r.driveLoad();
      await pollEmulated(session, () => r.kitSlot(0, 3), (v) => v.rat === 100 && v.drive === 90, { emulatedMs: 5000, message: 'the +Drive load gave track 3 the values' });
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
      await r.driveLoad();
      await pollEmulated(session, () => r.kitSlot(0, 2), (v) => v.rat === 100 && v.drive === 90, { emulatedMs: 8000, message: 'the +Drive load gave track 2 the values' });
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
