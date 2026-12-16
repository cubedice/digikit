import fs from 'node:fs';
import path from 'node:path';
import { oledPng, repoRoot } from '@digi/test-support';
import { afterAll, beforeAll, expect, test } from 'vitest';
import { seedServices } from '@digi/regression/runtime/card-seed.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { loadedServiceSymbols } from '@digi/regression/runtime/loaded-service-symbols.ts';
import { memory } from '@digi/regression/runtime/memory.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { w2f } from './record.ts';

// RATTLE's values with every Sound in RAM (docs/plans/rattle-track-fx.md step 4c) on the emulated DTII: the views edit the live kit's
// Sound of the track; a track Sound copy and paste (TRK + TRIG + RECORD and STOP) carries the copy-time values; a machine change keeps
// them; a pool save and a pool load onto another track carry them; a pattern copy, paste and undo carry each track's; the Track FX
// page's copy, paste and clear carry H and randomize leaves it; a +Drive load replaces them with the record's (its payload, step 4d).
// The DSP follows the track's Sound. Screenshots and results: out/rattle-values/.

const PATTERNS = 0x41776cb8;
const PATTERN_BYTES = 0x1db8c;
const SCHEDULED = 0x4316501c;
const EXTENSION_PAGE = 36;
const ENC = { DRIVE: 1, RAT: 8 } as const;
/** the store's slots (store.c): kit k track t is 16 k + t, pool Sound p is 16 * 129 + p, 8 bytes each */
const POOL_SLOT = 16 * 129;
/** the kit table (finding 351: `cf.project.site.kit_table_lit`) and the live kit's pointer (finding 61) */
const KITS = 0x426532b8;
const KIT_BYTES = 0x5574;
const LIVE_KIT = 0x80004704;

function valuesCard<T extends { firmware: string }>(options: T) {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, 'rattle-values-card-'));
  beforeAll(async () => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await seedServices(seed, 'dt2', ['fx']);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith('rattle-values-card-'))
      throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  return { ...options, cardImage: () => seededCard('dt2', options.firmware, seed) };
}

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

describeOn('dt2', 'core/rattle values with every Sound', () => {
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...valuesCard(options), dsp: 'sharc', restart: false });
  test('follow the Sounds: copies, the pool, a machine change, patterns, the page operations', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    const out = path.join(repoRoot(), 'out', 'rattle-values');
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'values.json'), `${JSON.stringify(report, null, 2)}\n`);
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['core/rattle', 'core/health'],
    });
    const epoch = Number((await session.status()).epoch);
    await session.client.firmwareLoad({
      syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath,
    });
    await session.client.call('run.mode', { mode: 'free' });
    await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
    const sym = await loadedServiceSymbols(session, image.plan, ['fx']);

    const { edge, tap, turn } = acknowledgedPanel(session);
    const mem = memory(session);
    let shots = 0;
    const shot = async (name: string) => {
      await waitEmulated(session, 200);
      const f = await session.client.framebufferGet({ hash: true, data: true });
      fs.writeFileSync(path.join(out, `${String(shots++).padStart(2, '0')}-${name}.png`), oledPng(new Uint8Array(Buffer.from(f.data_b64!, 'base64')), 4));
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
    const bytes = (w: number) => [w >>> 24, (w >>> 16) & 0xff, (w >>> 8) & 0xff, w & 0xff];
    const s8 = (b: number) => (b > 127 ? b - 256 : b);
    /** a slot of the store (all zero when its Sound has no values) */
    const slot = async (index: number): Promise<Values> => {
      const [a, b] = await mem.words(sym('rattle_store') + 8 * index, 2);
      const [drive, tone, sag, cab] = bytes(a!);
      const [o, rout, rat, set] = bytes(b!);
      return { drive: drive!, tone: tone!, sag: sag!, cab: cab!, out: s8(o!), rout: rout!, rat: rat!, set: set! };
    };
    const kitSlot = (kit: number, track: number) => slot(16 * kit + (track - 1));
    /** the index of the live kit in the kit table */
    const liveKit = async () => ((await mem.cf(LIVE_KIT)) - KITS) / KIT_BYTES;
    /** what the DSP has or gets: RattleSettings of a track (follow.c) */
    const live = async (track: number) => {
      const [a, b, c] = await mem.words(sym('rattle_settings') + 12 * (track - 1), 3);
      return { drive: a! >>> 24, rat: (b! >>> 8) & 0xff, flags: b! & 0xff, kit: c! >>> 24 };
    };
    const published = async (track: number) => {
      const w = await dspWords(session, planSymbol(image.plan, '_rt_rec') + 64 * (track - 1), 10);
      return { version: w[0]! >>> 24, mix: w2f(w[2]!), owner: w[8]! >>> 8 };
    };
    const debug = () => mem.words(sym('rattle_ui_debug'), 8);
    const info = async () => {
      const w = await mem.words(sym('rattle_store_info'), 10);
      const names = ['copies', 'clears', 'loads', 'inits', 'tempHits', 'tempStale', 'evictions', 'puts', 'passed', 'followed'];
      return Object.fromEntries(names.map((n, i) => [n, w[i]!]));
    };
    const selectTrack = (n: number) => hold('TRK', `TRIG ${n}`);
    const selectPattern = async (n: number) => {
      await tap('PTN');
      await tap(`TRIG ${n}`);
      await pollEmulated(session, () => mem.cf(SCHEDULED), (p) => p === PATTERNS + (n - 1) * PATTERN_BYTES, {
        emulatedMs: 5000,
        message: `pattern A0${n}`,
      });
      await waitEmulated(session, 500);
    };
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
    /** TRK + TRIG n + key: the stock track Sound copy (RECORD) and paste (STOP) */
    const trackSound = async (n: number, key: 'RECORD' | 'STOP') => {
      await edge('TRK', true);
      await edge(`TRIG ${n}`, true);
      try {
        await tap(key);
      } finally {
        await edge(`TRIG ${n}`, false);
        await edge('TRK', false);
      }
      await waitEmulated(session, 600);
    };

    try {
      await tap('NO'); // the stock FILE SYSTEM OK acknowledgement
      report.boot = { kit: await liveKit(), info: await info(), sw: await mem.words(planSymbol(image.plan, 'sw_info'), 4) };
      save();
      expect(await liveKit(), 'A01 plays kit 0').toBe(0);

      // ---- 1. the views edit the live kit's Sound of track 1: RAT 100, DRIVE 90
      await selectTrack(1);
      await tap('RECORD');
      for (const s of [1, 5, 9, 13]) await tap(`TRIG ${s}`);
      await tap('RECORD');
      await extensionPage();
      await turnTo(ENC.RAT, 1, 'rat', 100);
      await tap('PUSH H');
      await turnTo(ENC.DRIVE, 1, 'drive', 90);
      await shot('t1-detail');
      await tap('NO');
      expect(await kitSlot(0, 1)).toMatchObject({ drive: 90, rat: 100, set: 1 });
      expect(await live(1)).toMatchObject({ drive: 90, rat: 100, flags: 1, kit: 0 });
      await waitEmulated(session, 300);
      expect((await published(1)).mix, 'the DSP has track 1').toBeCloseTo(100 / 127, 5);

      // ---- 2. a track Sound copy and paste: the paste takes the copy-time values (a sealed temporary)
      await trackSound(1, 'RECORD');
      await extensionPage();
      await turnTo(ENC.RAT, 1, 'rat', 50); // after the copy
      await trackSound(2, 'STOP');
      await pollEmulated(session, () => kitSlot(0, 2), (v) => v.rat === 100 && v.drive === 90, { emulatedMs: 5000, message: 'track 2 took the copy' });
      expect(await kitSlot(0, 1), 'track 1 keeps its later edit').toMatchObject({ rat: 50, drive: 90 });
      await pollEmulated(session, () => live(2), (l) => l.rat === 100 && l.flags === 1, { emulatedMs: 3000, message: 'the DSP follows the paste' });
      report.trackSound = { t1: await kitSlot(0, 1), t2: await kitSlot(0, 2), info: await info() };
      save();

      // ---- 3. a machine change keeps the values (MACHINE SEL: FUNC + SRC, the next machine, YES twice)
      const typeOf = async (track: number) => {
        const sound = (await mem.cf(LIVE_KIT)) + 0x34 + 0x450 * (track - 1);
        return ((await mem.words(sound + 0xa0, 1))[0]! >>> 8) & 0xff;
      };
      const typeBefore = await typeOf(1);
      await selectTrack(1);
      await waitEmulated(session, 1000);
      await hold('FUNC', 'SRC');
      await tap('DOWN');
      await tap('YES');
      await tap('YES');
      await waitEmulated(session, 1500);
      await shot('t1-machine');
      const typeAfter = await typeOf(1);
      report.machine = { typeBefore, typeAfter, t1: await kitSlot(0, 1), sw: await mem.words(planSymbol(image.plan, 'sw_info'), 4) };
      save();
      expect(typeAfter, 'track 1 has another machine').not.toBe(typeBefore);
      expect(await kitSlot(0, 1), 'the machine change keeps RAT').toMatchObject({ rat: 50, drive: 90, set: 1 });
      expect(await live(1)).toMatchObject({ rat: 50, flags: 1 });

      // ---- 4. the pool: track 1 into pool slot 001 (SAVE TO HERE), track 1 changed, pool slot 001 onto track 3 (LOAD TO TRACK)
      await selectTrack(1);
      await presetMenu(3);
      await keys('UP', 8);
      await tap('RIGHT');
      await waitEmulated(session, 400);
      await shot('pool-save-actions');
      await tap('YES');
      await waitEmulated(session, 600);
      await confirmSave();
      await leaveMenus();
      await pollEmulated(session, () => slot(POOL_SLOT), (v) => v.rat === 50 && v.drive === 90, { emulatedMs: 5000, message: 'pool Sound 001 took the values' });
      await extensionPage();
      await turnTo(ENC.RAT, 1, 'rat', 20);
      await selectTrack(3);
      await presetMenu(3);
      await keys('UP', 8);
      await tap('RIGHT');
      await waitEmulated(session, 400);
      await tap('YES');
      await waitEmulated(session, 600);
      await shot('pool-load-confirm');
      await tap('YES');
      await waitEmulated(session, 1500);
      await leaveMenus();
      await pollEmulated(session, () => kitSlot(0, 3), (v) => v.rat === 50 && v.drive === 90, { emulatedMs: 5000, message: 'the pool load gave track 3 the values' });
      expect(await kitSlot(0, 1), 'track 1 keeps its own').toMatchObject({ rat: 20 });
      report.pool = { pool1: await slot(POOL_SLOT), t3: await kitSlot(0, 3), info: await info() };
      save();

      // ---- 5. a pattern copy, paste and undo: A01 onto A03 carries each track's values with the kit
      await selectPattern(1);
      await hold('FUNC', 'RECORD');
      await selectPattern(3);
      expect(await liveKit(), 'A03 plays kit 2').toBe(2);
      await hold('FUNC', 'STOP');
      await pollEmulated(session, () => kitSlot(2, 1), (v) => v.rat === 20 && v.drive === 90, { emulatedMs: 5000, message: 'the paste carried track 1' });
      expect(await kitSlot(2, 2)).toMatchObject({ rat: 100 });
      expect(await kitSlot(2, 3)).toMatchObject({ rat: 50 });
      // step 4e: selecting A03 while stopped changed nothing on the DSP (track 1 still follows A01's Sound, kit 0), nor does the undo
      // of the paste; a TRIG key then copies A03's Sound (none again), which the DSP follows from then on. (A key between the paste
      // and FUNC + STOP would end the undo: the trig comes after it.)
      expect(await live(1), 'the selection changed nothing').toMatchObject({ rat: 20, kit: 0 });
      await hold('FUNC', 'STOP');
      await pollEmulated(session, () => kitSlot(2, 1), (v) => v.set === 0, { emulatedMs: 5000, message: 'the undo: A03 has none again' });
      expect(await live(1), 'nor the undo').toMatchObject({ rat: 20, kit: 0, flags: 1 });
      await tap('TRIG 1');
      await pollEmulated(session, () => live(1), (l) => l.flags === 0, { emulatedMs: 3000, message: "the trig copied A03's Sound (none)" });
      await hold('FUNC', 'STOP');
      await pollEmulated(session, () => kitSlot(2, 2), (v) => v.rat === 100, { emulatedMs: 5000, message: 'the clipboard stays after the undo' });
      expect(await kitSlot(0, 1), 'A01 untouched').toMatchObject({ rat: 20, drive: 90 });
      report.patternOps = { info: await info() };
      save();

      // ---- 6. the Track FX page: copy H on track 1, paste on track 4 (RAT only), again undoes; clear sets RAT 0, again undoes;
      // randomize leaves the values
      await selectPattern(1);
      await selectTrack(1);
      await extensionPage();
      await hold('FX', 'RECORD');
      await selectTrack(4);
      await extensionPage();
      await hold('FX', 'STOP');
      await pollEmulated(session, () => kitSlot(0, 4), (v) => v.rat === 20 && v.drive === 40, { emulatedMs: 3000, message: 'page paste: H only' });
      await extensionPage();
      await hold('FX', 'STOP');
      await pollEmulated(session, () => kitSlot(0, 4), (v) => v.set === 0, { emulatedMs: 3000, message: 'page paste undone' });
      await selectTrack(1);
      await extensionPage();
      await hold('FX', 'PLAY');
      await pollEmulated(session, () => kitSlot(0, 1), (v) => v.rat === 0 && v.drive === 90, { emulatedMs: 3000, message: 'page clear: RAT 0' });
      await extensionPage();
      await hold('FX', 'PLAY');
      await pollEmulated(session, () => kitSlot(0, 1), (v) => v.rat === 20, { emulatedMs: 3000, message: 'page clear undone' });
      await extensionPage();
      const beforeRandom = await kitSlot(0, 1);
      await hold('FX', 'YES');
      await shot('page-randomize');
      await waitEmulated(session, 500);
      expect(await kitSlot(0, 1), 'randomize leaves RATTLE').toEqual(beforeRandom);
      report.pageOps = { ops: await mem.words(sym('rattle_page_ops'), 4) };
      save();

      // ---- 7. a +Drive save of track 1 and its load onto track 2: the load takes the record's values (the payload, step 4d)
      await selectTrack(1);
      await presetMenu(1);
      await keys('UP', 8);
      await tap('YES');
      await waitEmulated(session, 600);
      await confirmSave();
      await leaveMenus();
      const loadsBefore = (await info()).loads!;
      await selectTrack(2);
      await presetMenu(0);
      await waitEmulated(session, 900);
      await keys('UP', 8);
      await tap('YES');
      await waitEmulated(session, 1500);
      await leaveMenus();
      await pollEmulated(session, () => info(), (i) => i.loads! > loadsBefore, { emulatedMs: 5000, message: 'the +Drive load went through the Sound loader' });
      report.drive = { t2: await kitSlot(0, 2), info: await info(), sw: await mem.words(planSymbol(image.plan, 'sw_info'), 4) };
      save();
      expect(await kitSlot(0, 2), "the +Drive load carries the record's payload (step 4d)").toMatchObject({ rat: 20, drive: 90, set: 1 });
      expect(await kitSlot(0, 1), 'track 1 keeps its own').toMatchObject({ rat: 20, drive: 90 });
      await session.expectNoFault('RATTLE values with every Sound');
    } finally {
      report.final = { info: await info().catch((e) => String(e)) };
      save();
    }
  });
});
