import fs from 'node:fs';
import path from 'node:path';
import { oledPng, repoRoot } from '@digi/test-support';
import { afterAll, beforeAll, expect, test } from 'vitest';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { memory } from '@digi/regression/runtime/memory.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';

// core/sound-watch and core/lock-watch under CANOPY's image part (docs/plans/rattle-track-fx.md step 4b) on the emulated DTII: an
// image with core/instrument-play and no service file, so CANOPY's Sound store (sound-persist.c, finding 351) runs and nothing else
// of CANOPY. Stock panel actions reach the moved hooks: trigs playing (the due paths), a track Sound copy and paste (whole-Sound
// copies), a machine change (the type write), a +Drive save and load (the writer and the loader), a pool save and load, and a project
// save. Each step checks its stock result (the Sounds of the live kit) and writes the counters of CANOPY's store (`ip_sa_info`: the
// store is made by the first Sound load) and of the hooks (`sw_info`, `lw_info`; absent before step 4b) to
// out/sound-watch/counters.json, so a run of the image before the move and one after compare.

/** the live kit (finding 61) and a track's Sound in it; a Sound's parameters and machine fields (+0x14, 71 halfwords) */
const LIVE_KIT = 0x80004704;
const sound = (kit: number, track: number) => kit + 0x34 + 0x450 * (track - 1);
const PARAMS = 0x14;
const TYPE = 0xa2;

describeOn('dt2', 'core/sound-watch and core/lock-watch under CANOPY’s image part', () => {
  const options = liveOptions('dt2', { fresh: true });
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, 'sound-watch-card-'));
  beforeAll(() => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith('sound-watch-card-'))
      throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  const handle = withSession({ ...options, cardImage: () => seededCard('dt2', options.firmware, seed), dsp: 'sharc', restart: false });

  test('stock Sound and due events reach CANOPY’s store through the hooks', { timeout: 1_800_000 }, async () => {
    const { session } = handle;
    const out = path.join(repoRoot(), 'out', 'sound-watch');
    fs.mkdirSync(out, { recursive: true });
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['core/instrument-play', 'core/health'],
    });
    const epoch = Number((await session.status()).epoch);
    await session.client.firmwareLoad({
      syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath,
    });
    await session.client.call('run.mode', { mode: 'free' });
    await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
    const { edge, tap } = acknowledgedPanel(session);
    const mem = memory(session);
    const has = (name: string) => {
      try {
        planSymbol(image.plan, name);
        return true;
      } catch {
        return false;
      }
    };
    const words = async (name: string, n: number) => (has(name) ? mem.words(planSymbol(image.plan, name), n) : null);
    /** a track's parameters (71 halfwords as words) and machine type in the live kit */
    const params = async (track: number) => mem.words(sound(await mem.cf(LIVE_KIT), track) + PARAMS, 36);
    const type = async (track: number) => ((await mem.words(sound(await mem.cf(LIVE_KIT), track) + TYPE - 2, 1))[0]! >>> 8) & 0xff;
    const counters = async () => ({
      info: await words('ip_sa_info', 8),
      sw: await words('sw_info', 4),
      lw: await words('lw_info', 2),
      types: await Promise.all([1, 2, 3, 4].map(type)),
    });
    const report: Record<string, unknown> = { moved: has('sw_load_entry') };
    const step = async (name: string) => {
      await waitEmulated(session, 500);
      report[name] = await counters();
      fs.writeFileSync(path.join(out, 'counters.json'), `${JSON.stringify(report, null, 2)}\n`);
      const f = await session.client.framebufferGet({ hash: true, data: true });
      fs.writeFileSync(path.join(out, `${name}.png`), oledPng(new Uint8Array(Buffer.from(f.data_b64!, 'base64')), 4));
      return report[name] as Awaited<ReturnType<typeof counters>>;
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
    const selectTrack = (n: number) => hold('TRK', `TRIG ${n}`);
    const keys = async (key: string, n: number) => {
      for (let i = 0; i < n; i++) await tap(key);
    };
    // the stock PRESET menu, left column: LOAD and SAVE (+Drive), MANAGE, POOL (canopy-panel.ts of CANOPY's tests)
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

    await tap('NO'); // the stock FILE SYSTEM OK acknowledgement
    const boot = await step('boot');

    // trigs on track 1 and a trigless lock trig on step 3 (FUNC and the TRIG key in grid recording), played for two seconds
    await selectTrack(1);
    await tap('RECORD');
    for (const s of [1, 5, 9, 13]) await tap(`TRIG ${s}`);
    await hold('FUNC', 'TRIG 3');
    await tap('RECORD');
    await tap('PLAY');
    await waitEmulated(session, 2000);
    await tap('STOP');
    const played = await step('played');

    // a track Sound copy (TRK + TRIG 1 + RECORD) and paste onto track 2 (TRK + TRIG 2 + STOP)
    for (const [t, key] of [
      [1, 'RECORD'],
      [2, 'STOP'],
    ] as const) {
      await edge('TRK', true);
      await edge(`TRIG ${t}`, true);
      try {
        await tap(key);
      } finally {
        await edge(`TRIG ${t}`, false);
        await edge('TRK', false);
      }
      await waitEmulated(session, 500);
    }
    const pasted = await step('pasted');
    expect(await params(2), 'the paste copied track 1’s Sound').toEqual(await params(1));

    // a machine change on track 2: MACHINE SEL (FUNC + SRC), the next machine, YES twice
    await selectTrack(2);
    await waitEmulated(session, 1000);
    await hold('FUNC', 'SRC');
    await tap('DOWN');
    await tap('YES');
    await tap('YES');
    await waitEmulated(session, 1500);
    const machine = await step('machine');
    expect(machine.types[1], 'track 2 has another machine').not.toBe(pasted.types[1]);
    const track1 = await params(1);
    /** the words of a track that differ from track 1's (the stock load leaves some fields of the target) */
    const against1 = async (track: number) => {
      const p = await params(track);
      return { words: p, differ: p.flatMap((w, i) => (w === track1[i] ? [] : [i])) };
    };
    const t3before = await params(3);

    // track 1 to +Drive slot A:001, then A:001 onto track 3
    await selectTrack(1);
    await presetMenu(1);
    await keys('UP', 8);
    await tap('YES');
    await waitEmulated(session, 600);
    await confirmSave();
    await leaveMenus();
    const driveSaved = await step('drive-saved');
    await selectTrack(3);
    await presetMenu(0);
    await waitEmulated(session, 900);
    await keys('UP', 8);
    await tap('YES');
    await waitEmulated(session, 1500);
    await leaveMenus();
    const driveLoaded = await step('drive-loaded');
    report.driveLoad = { track1, track3: await against1(3) };
    expect(await params(3), 'the +Drive load changed track 3').not.toEqual(t3before);
    const t4before = await params(4);

    // track 1 into pool slot 001 (SAVE TO HERE), then pool slot 001 onto track 4 (LOAD TO TRACK, CONFIRM)
    await selectTrack(1);
    await presetMenu(3);
    await keys('UP', 8);
    await tap('RIGHT');
    await waitEmulated(session, 400);
    await tap('YES');
    await waitEmulated(session, 600);
    await confirmSave();
    await leaveMenus();
    await selectTrack(4);
    await presetMenu(3);
    await keys('UP', 8);
    await tap('RIGHT');
    await waitEmulated(session, 400);
    await tap('YES');
    await waitEmulated(session, 600);
    await tap('YES');
    await waitEmulated(session, 1500);
    await leaveMenus();
    const pool = await step('pool');
    report.poolLoad = { track4before: t4before, track4: await against1(4) };

    // the project save (FUNC + SETTINGS, YES)
    await hold('FUNC', 'SETTINGS');
    await waitEmulated(session, 300);
    await tap('YES');
    await waitEmulated(session, 6000);
    const saved = await step('saved');
    await session.expectNoFault('core/sound-watch and core/lock-watch under CANOPY’s image part');

    // CANOPY's store was made by the first Sound load (ip_sa_load_begin) and follows the long copies and fills
    expect(boot.info![0], 'CANOPY’s store').toBe(1);
    expect(saved.info![5], 'long copies and fills').toBeGreaterThan(boot.info![5]!);
    if (report.moved) {
      // the hooks themselves: the due paths while playing, the loader, the writer and the type write
      expect(played.lw![1], 'note due events (the second path)').toBeGreaterThan(boot.lw![1]!);
      expect(machine.sw![3], 'the machine-type write').toBeGreaterThan(pasted.sw![3]!);
      expect(driveSaved.sw![1], 'the +Drive save goes through the Sound writer').toBeGreaterThan(machine.sw![1]!);
      expect(driveLoaded.sw![0], 'the +Drive load goes through the Sound loader').toBeGreaterThan(driveSaved.sw![0]!);
      expect(saved.sw![1], 'the project save writes every Sound').toBeGreaterThan(pool.sw![1]!);
    }
  });
});
