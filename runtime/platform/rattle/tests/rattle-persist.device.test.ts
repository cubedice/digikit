import fs from 'node:fs';
import path from 'node:path';
import { oledPng, repoRoot, Session } from '@digi/test-support';
import { afterAll, beforeAll, expect, test } from 'vitest';
import { seedServices } from '@digi/regression/runtime/card-seed.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { dspWords, frames } from '@digi/regression/runtime/dsp-state.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { loadedServiceSymbols } from '@digi/regression/runtime/loaded-service-symbols.ts';
import { memory } from '@digi/regression/runtime/memory.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { readFloatWav } from '@digi/regression/runtime/pcm-files.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { liveProtocol } from '@digi/regression/runtime/protocol.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol, type RuntimePlan } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { cardAfter } from '@digi/regression/runtime/write-safety.ts';
import { withSession } from '@digi/regression/session-handle.ts';
import { w2f } from './record.ts';

// RATTLE's values per pattern (docs/plans/rattle-track-fx.md step 4, finding 384) on the emulated DTII with core/track-keyboard's
// pattern storage: a project without RATTLE entries loads with the initial values; the values follow the pattern a track plays,
// stopped and through a queued switch while playing (the published record changes at the switch, not before); pattern copy, paste,
// undo and clear; track copy, paste, clear and undo; the Track FX page's copy, paste and clear carrying H, randomize leaving it; the
// working copy after a restart with the boot record alone; a project save and its load on a cold boot. Screenshots and results:
// out/rattle-persist/.

const PATTERNS = 0x41776cb8;
const PATTERN_BYTES = 0x1db8c;
const SCHEDULED = 0x4316501c;
const EXTENSION_PAGE = 36;
/** the firmware's boot record writer alone (DKRT_SAVE_MODE bit 1, finding 40): its power-off path, no serialization of the project */
const BOOT_RECORD_ONLY = 2;
/** the working copy's records (core/track-keyboard's WORK_ARENA + WORK_RECORDS) */
const WORK_RECORDS = 0x4099d588 + 0x310;
const TAIL = 0x15acc;
const ENC = { DRIVE: 1, RAT: 8 } as const;

function persistCard<T extends { firmware: string }>(options: T) {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, 'rattle-persist-card-'));
  beforeAll(async () => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await seedServices(seed, 'dt2', ['fx', 'track-keyboard']);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith('rattle-persist-card-'))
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

describeOn('dt2', 'core/rattle values per pattern', () => {
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...persistCard(options), dsp: 'sharc', restart: false });
  test('follow the patterns, their copies and clears, the working copy and the project', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    const out = path.join(repoRoot(), 'out', 'rattle-persist');
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'persist.json'), `${JSON.stringify(report, null, 2)}\n`);
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT', 'DKRT_SAVE_MODE'], {
      modules: ['core/rattle', 'core/track-keyboard', 'core/health'],
    });
    const boot = async (target: Session, card: string | undefined) => {
      const epoch = Number((await target.status()).epoch);
      await target.client.firmwareLoad({
        syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card,
      });
      await target.client.call('run.mode', { mode: 'free' });
      await expectRuntimeUi(target, image.plan, target.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
      return loadedServiceSymbols(target, image.plan, ['fx', 'track-keyboard']);
    };

    /** the panel and the reads of one session */
    const rig = (target: Session, sym: (name: string) => number, plan: RuntimePlan) => {
      const { edge, tap, turn } = acknowledgedPanel(target);
      const mem = memory(target);
      let shots = 0;
      const shot = async (name: string) => {
        await waitEmulated(target, 200);
        const f = await target.client.framebufferGet({ hash: true, data: true });
        fs.writeFileSync(path.join(out, `${String(shots++).padStart(2, '0')}-${name}.png`), oledPng(new Uint8Array(Buffer.from(f.data_b64!, 'base64')), 4));
      };
      const hold = async (modifier: string, key: string) => {
        await edge(modifier, true);
        try {
          await waitEmulated(target, 100);
          await tap(key);
        } finally {
          await edge(modifier, false);
        }
        await waitEmulated(target, 500);
      };
      const bytes = (w: number) => [w >>> 24, (w >>> 16) & 0xff, (w >>> 8) & 0xff, w & 0xff];
      const s8 = (b: number) => (b > 127 ? b - 256 : b);
      /** a pattern's track in the store (all zero when it has no values) */
      const stored = async (pattern: number, track: number): Promise<Values> => {
        const base = await mem.cf(sym('rattle_store'));
        const [a, b] = base ? await mem.words(base + pattern * 128 + track * 8, 2) : [0, 0];
        const [drive, tone, sag, cab] = bytes(a!);
        const [o, rout, rat, set] = bytes(b!);
        return { drive: drive!, tone: tone!, sag: sag!, cab: cab!, out: s8(o!), rout: rout!, rat: rat!, set: set! };
      };
      /** what the DSP has: RattleSettings of a track (link.c) */
      const live = async (track: number) => {
        const [a, b, c] = await mem.words(sym('rattle_settings') + 12 * track, 3);
        return { drive: a! >>> 24, rat: (b! >>> 8) & 0xff, flags: b! & 0xff, pattern: c! >>> 24 };
      };
      const published = async (track: number) => {
        const w = await dspWords(target, planSymbol(plan, '_rt_rec') + 64 * track, 10);
        return { version: w[0]! >>> 24, mix: w2f(w[2]!), owner: w[8]! >>> 8 };
      };
      const debug = () => mem.words(sym('rattle_ui_debug'), 8);
      const info = async () => {
        const w = await mem.words(sym('rattle_store_info'), 9);
        return { saved: w[0]!, loaded: w[1]!, invalid: w[2]!, full: w[3]!, copies: w[4]!, clears: w[5]!, followed: w[6]!, work: w[7]!, noStore: w[8]! };
      };
      const selectTrack = async (n: number) => {
        await edge('TRK', true);
        try {
          await tap(`TRIG ${n}`);
        } finally {
          await edge('TRK', false);
        }
        await waitEmulated(target, 300);
      };
      const selectPattern = async (n: number) => {
        await tap('PTN');
        await tap(`TRIG ${n}`);
        await pollEmulated(target, () => mem.cf(SCHEDULED), (p) => p === PATTERNS + (n - 1) * PATTERN_BYTES, {
          emulatedMs: 5000,
          message: `pattern A0${n}`,
        });
        await waitEmulated(target, 500);
      };
      const extensionPage = async () => {
        for (let i = 0; i < 4 && (await debug())[6] !== EXTENSION_PAGE; i++) {
          await tap('FX');
          await waitEmulated(target, 400);
        }
        expect((await debug())[6], 'the Track FX extension page').toBe(EXTENSION_PAGE);
      };
      /** turn an encoder until the shown pattern's value reaches `want` */
      const turnTo = async (encoder: number, pattern: number, track: number, field: keyof Values, want: number) => {
        for (let i = 0; i < 80; i++) {
          const got = (await stored(pattern, track))[field] || (field === 'drive' ? 40 : 0);
          if (got === want) return;
          const far = Math.abs(want - got);
          await turn(encoder, (want > got ? 1 : -1) * (far > 12 ? 30 : far > 4 ? 8 : 2));
        }
        throw new Error(`encoder ${encoder}: ${field} did not reach ${want}`);
      };
      const trigs = async (steps: number[]) => {
        await tap('RECORD');
        for (const s of steps) await tap(`TRIG ${s}`);
        await tap('RECORD');
      };
      return { edge, tap, turn, mem, shot, hold, stored, live, published, debug, info, selectTrack, selectPattern, extensionPage, turnTo, trigs };
    };

    try {
      let sym = await boot(session, session.cardPath);
      let ui = rig(session, sym, image.plan);
      await ui.tap('NO'); // the stock FILE SYSTEM OK acknowledgement

      // ---- 1. a project without RATTLE entries: no store, the initial values
      report.boot = { store: await ui.mem.cf(sym('rattle_store')), info: await ui.info(), tkEntry: await ui.mem.words(sym('tk_entry_info'), 3) };
      save();
      expect(report.boot).toMatchObject({ store: 0, info: { loaded: 0, invalid: 0 } });

      // ---- 2. A01 and A02 with trigs on track 1 (the 220 Hz sine) and different values
      await ui.selectTrack(1);
      await ui.trigs([1, 5, 9, 13]);
      await ui.extensionPage();
      await ui.turnTo(ENC.RAT, 0, 0, 'rat', 100);
      await ui.tap('PUSH H');
      await ui.turnTo(ENC.DRIVE, 0, 0, 'drive', 90);
      await ui.shot('a01-detail');
      await ui.tap('NO');
      expect(await ui.stored(0, 0)).toMatchObject({ drive: 90, rat: 100, set: 1 });
      expect(await ui.live(0)).toMatchObject({ drive: 90, rat: 100, flags: 1, pattern: 0 });

      await ui.selectPattern(2);
      await pollEmulated(session, () => ui.live(0), (l) => l.flags === 0, { emulatedMs: 3000, message: 'A02 has no values: the record is cleared' });
      await ui.trigs([1, 5, 9, 13]);
      await ui.extensionPage();
      await ui.shot('a02-page-initial');
      await ui.turnTo(ENC.RAT, 1, 0, 'rat', 30);
      expect(await ui.stored(1, 0)).toMatchObject({ drive: 40, rat: 30, set: 1 });
      expect(await ui.stored(0, 0), 'A01 keeps its values').toMatchObject({ drive: 90, rat: 100 });
      await ui.selectPattern(1);
      await pollEmulated(session, () => ui.live(0), (l) => l.rat === 100 && l.drive === 90, { emulatedMs: 3000, message: 'back on A01' });
      await ui.shot('a01-page');
      await waitEmulated(session, 300);
      report.a01Published = await ui.published(0);
      expect((await ui.published(0)).mix, 'the DSP has A01 track 1').toBeCloseTo(100 / 127, 5);

      // ---- 3. a queued switch while playing: A01 plays, A02 is queued; the published record follows the playing pattern
      const ppPosition = planSymbol(image.plan, 'pp_position');
      const before = await ui.mem.words(sym('rattle_stats'), 6);
      await ui.tap('PLAY');
      await waitEmulated(session, 1500);
      const wav = path.join(session.runDir, 'rattle-persist-switch.wav');
      await session.client.call('pcm.tap', { action: 'capture', path: wav });
      const samples: { frame: number; playing: number; owner: number; mix: number }[] = [];
      try {
        await ui.tap('PTN');
        await ui.tap('TRIG 2');
        // sample the playing pattern (core/pattern-position's committed boundary) and the published record for up to 30 s (DSP
        // frames are blocks, 1500 a second; the boot project's A01 is 128 steps long), until 20 samples after the DSP took A02
        const start = await frames(session);
        for (let frame = start; frame - start < 45_000; ) {
          const playing = Math.round(((await ui.mem.cf(ppPosition + 24)) - PATTERNS) / PATTERN_BYTES);
          const rec = await ui.published(0);
          frame = await frames(session);
          samples.push({ frame, playing, owner: rec.owner, mix: rec.mix });
          if (samples.filter((s) => s.owner === 1).length > 20) break;
        }
      } finally {
        await session.client.call('pcm.tap', { action: 'capture_stop' });
      }
      await ui.tap('STOP');
      const after = await ui.mem.words(sym('rattle_stats'), 6);
      const firstPlaying = samples.find((s) => s.playing === 1);
      const firstOwner = samples.find((s) => s.owner === 1);
      const early = samples.filter((s) => s.owner === 1 && s.playing === 0);
      const pcm = readFloatWav(wav);
      let peak = 0;
      for (const x of pcm) peak = Math.max(peak, Math.abs(x));
      report.queued = {
        samples: samples.length,
        transitions: samples.filter((s, i) => !i || s.playing !== samples[i - 1]!.playing || s.owner !== samples[i - 1]!.owner),
        firstPlaying,
        firstOwner,
        lagFrames: firstPlaying && firstOwner ? firstOwner.frame - firstPlaying.frame : null,
        early: early.length,
        mixAfter: firstOwner?.mix,
        stats: { before, after },
        pcm: { frames: pcm.length / 2, peak, finite: pcm.every(Number.isFinite) },
      };
      save();
      expect(firstPlaying, 'A02 started playing').toBeDefined();
      expect(firstOwner, 'the DSP took A02 track 1').toBeDefined();
      expect(firstOwner!.mix).toBeCloseTo(30 / 127, 5);
      // The stock tick moves a track to the new pattern when it schedules the track's first step of it, ahead of the audio; the
      // committed boundary of core/pattern-position belongs to the frame that carries that step. The record follows the stock tick.
      const lag = firstOwner!.frame - firstPlaying!.frame;
      expect(lag, 'the DSP took A02 within 50 ms of the boundary').toBeGreaterThanOrEqual(-75);
      expect(lag).toBeLessThanOrEqual(75);
      expect(after[4], 'no transfer refused').toBe(before[4]);
      expect(pcm.every(Number.isFinite)).toBe(true);
      expect(peak, 'no overload').toBeLessThanOrEqual(1);

      // ---- 4. pattern copy, paste, undo and clear (stopped): A01 onto A03
      await ui.selectPattern(1);
      await ui.hold('FUNC', 'RECORD');
      await ui.selectPattern(3);
      await ui.hold('FUNC', 'STOP');
      await pollEmulated(session, () => ui.stored(2, 0), (v) => v.rat === 100 && v.drive === 90, { emulatedMs: 5000, message: 'paste takes A01’s values' });
      await ui.hold('FUNC', 'STOP');
      await pollEmulated(session, () => ui.stored(2, 0), (v) => v.set === 0, { emulatedMs: 5000, message: 'undo paste: A03 has none again' });
      await ui.hold('FUNC', 'STOP');
      await pollEmulated(session, () => ui.stored(2, 0), (v) => v.rat === 100, { emulatedMs: 5000, message: 'the clipboard stays after undo' });
      await pollEmulated(session, () => ui.live(0), (l) => l.rat === 100 && l.pattern === 2, { emulatedMs: 3000, message: 'the DSP follows the paste' });
      await ui.hold('FUNC', 'PLAY');
      await pollEmulated(session, () => ui.stored(2, 0), (v) => v.set === 0, { emulatedMs: 5000, message: 'clear pattern' });
      await pollEmulated(session, () => ui.live(0), (l) => l.flags === 0, { emulatedMs: 3000, message: 'the DSP follows the clear' });
      await ui.hold('FUNC', 'PLAY');
      await pollEmulated(session, () => ui.stored(2, 0), (v) => v.rat === 100, { emulatedMs: 5000, message: 'undo clear' });
      expect(await ui.stored(0, 0), 'A01 untouched').toMatchObject({ rat: 100, drive: 90 });
      report.patternOps = { info: await ui.info() };
      save();

      // ---- 5. track copy, paste, undo, clear, undo in grid recording, on A03
      await ui.tap('RECORD');
      await ui.selectTrack(1);
      await ui.hold('FUNC', 'RECORD');
      await ui.selectTrack(2);
      await ui.hold('FUNC', 'STOP');
      await pollEmulated(session, () => ui.stored(2, 1), (v) => v.rat === 100 && v.drive === 90, { emulatedMs: 5000, message: 'track paste' });
      await ui.hold('FUNC', 'STOP');
      await pollEmulated(session, () => ui.stored(2, 1), (v) => v.set === 0, { emulatedMs: 5000, message: 'undo track paste' });
      await ui.selectTrack(1);
      await ui.hold('FUNC', 'PLAY');
      await pollEmulated(session, () => ui.stored(2, 0), (v) => v.set === 0, { emulatedMs: 5000, message: 'track clear' });
      await ui.hold('FUNC', 'PLAY');
      await pollEmulated(session, () => ui.stored(2, 0), (v) => v.rat === 100, { emulatedMs: 5000, message: 'undo track clear' });
      await ui.tap('RECORD');
      report.trackOps = { info: await ui.info() };
      save();

      // ---- 6. the Track FX page's copy and paste carry H; clear sets it to 0; a repeat undoes; randomize leaves it
      await ui.selectPattern(1);
      await ui.selectTrack(1);
      await ui.extensionPage();
      await ui.hold('FX', 'RECORD');
      await ui.extensionPage();
      await ui.selectTrack(3);
      await ui.extensionPage();
      await ui.hold('FX', 'STOP');
      await pollEmulated(session, () => ui.stored(0, 2), (v) => v.rat === 100 && v.drive === 40, { emulatedMs: 3000, message: 'page paste: H only' });
      await ui.shot('page-paste-track3');
      await ui.extensionPage();
      await ui.hold('FX', 'STOP');
      await pollEmulated(session, () => ui.stored(0, 2), (v) => v.set === 0, { emulatedMs: 3000, message: 'page paste undone' });
      await ui.selectTrack(1);
      await ui.extensionPage();
      await ui.hold('FX', 'PLAY');
      await pollEmulated(session, () => ui.stored(0, 0), (v) => v.rat === 0 && v.drive === 90, { emulatedMs: 3000, message: 'page clear: RAT 0' });
      await ui.extensionPage();
      await ui.hold('FX', 'PLAY');
      await pollEmulated(session, () => ui.stored(0, 0), (v) => v.rat === 100, { emulatedMs: 3000, message: 'page clear undone' });
      await ui.extensionPage();
      const beforeRandom = await ui.stored(0, 0);
      await ui.hold('FX', 'YES');
      await ui.shot('page-randomize');
      await waitEmulated(session, 500);
      expect(await ui.stored(0, 0), 'randomize leaves RATTLE').toEqual(beforeRandom);
      report.pageOps = { ops: await ui.mem.words(sym('rattle_page_ops'), 4) };
      save();

      // ---- 7. the project save: the entries go into the patterns' records
      const expected: Record<string, Values> = {};
      for (const p of [0, 1, 2]) for (const t of [0, 1, 2, 3]) expected[`${p}/${t}`] = await ui.stored(p, t);
      const entriesBefore = (await ui.mem.words(sym('tk_entry_info'), 3))[0]!;
      await ui.hold('FUNC', 'SETTINGS');
      await waitEmulated(session, 300);
      await ui.tap('YES');
      await pollEmulated(session, () => ui.mem.words(sym('tk_entry_info'), 3), (w) => w[0]! > entriesBefore, {
        emulatedMs: 15_000,
        message: 'the project save wrote RATTLE entries',
      });
      await waitEmulated(session, 3500);
      const tail = await ui.mem.words(WORK_RECORDS + TAIL, 3);
      report.save = { info: await ui.info(), tkEntry: await ui.mem.words(sym('tk_entry_info'), 3), a01Tail: tail.map((w) => w!.toString(16)) };
      save();
      expect(tail[0], 'A01 record: TKR1').toBe(0x544b5231);
      expect(tail[1]! >>> 16, 'no keyboard record: length 0').toBe(0);
      expect(((tail[1]! & 0xffff) << 16 | tail[2]! >>> 16) >>> 0, 'then RTTL').toBe(0x5254544c);
      await session.expectNoFault('RATTLE values: copies and the project save');
      const overlay = path.join(session.runDir, 'rattle-persist.overlay.bin');
      await session.client.call('card.overlay', { path: overlay });
      if (!session.cardPath) throw new Error('No card snapshot for the cold boot');
      const savedCard = cardAfter(session.cardPath, overlay, path.join(session.runDir, 'rattle-persist-saved'));

      // ---- 8. the working copy: an edit with no save comes back after a restart that writes the boot record alone
      await ui.selectTrack(4);
      await ui.extensionPage();
      await ui.turnTo(ENC.RAT, 0, 3, 'rat', 77);
      const work = (await ui.info()).work;
      await pollEmulated(session, () => ui.info(), (i) => i.work > work, { emulatedMs: 6000, message: 'the edit reached the working copy' });
      const arenaTails = async () => {
        const tails: Record<string, string[]> = {};
        for (const i of [0, 1, 2]) tails[`A0${i + 1}`] = (await ui.mem.words(WORK_RECORDS + i * 0x15c00 + TAIL, 4)).map((w) => w.toString(16));
        return { tails, tkEntry: await ui.mem.words(sym('tk_entry_info'), 3), tkStorage: await ui.mem.words(sym('tk_storage_info'), 5) };
      };
      await pollEmulated(session, () => ui.mem.words(sym('rattle_unwritten'), 4), (w) => w.every((x) => x === 0), {
        emulatedMs: 10_000,
        message: 'every changed pattern reached the working copy',
      });
      report.arenaBeforeRestart = await arenaTails();
      save();
      await session.client.call('mem.cf.poke', { addr: planSymbol(image.plan, 'DKRT_SAVE_MODE'), value: BOOT_RECORD_ONLY });
      {
        const epoch = Number((await session.status()).epoch);
        const dk = liveProtocol(session);
        await dk.restart();
        await dk.waitForBoot();
        await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
        sym = await loadedServiceSymbols(session, image.plan, ['fx', 'track-keyboard']);
        ui = rig(session, sym, image.plan);
      }
      report.arenaAfterRestart = await (async () => {
        const tails: Record<string, string[]> = {};
        for (const i of [0, 1, 2]) tails[`A0${i + 1}`] = (await ui.mem.words(WORK_RECORDS + i * 0x15c00 + TAIL, 4)).map((w) => w.toString(16));
        return { tails, tkEntry: await ui.mem.words(sym('tk_entry_info'), 3), tkStorage: await ui.mem.words(sym('tk_storage_info'), 5) };
      })();
      report.workingCopy = { a01t4: await ui.stored(0, 3), a01t1: await ui.stored(0, 0), a02t1: await ui.stored(1, 0), info: await ui.info() };
      save();
      expect(await ui.stored(0, 3), 'the unsaved edit came back').toMatchObject({ rat: 77, set: 1 });
      expect(await ui.stored(0, 0)).toMatchObject({ rat: 100, drive: 90 });
      expect(await ui.stored(1, 0)).toMatchObject({ rat: 30 });
      // A03 got its values by a paste and had no view edit: RATTLE wrote its working copy itself
      report.workingCopyA03 = { a03t1: await ui.stored(2, 0), info: await ui.info() };
      save();
      expect(await ui.stored(2, 0), 'A03 came back').toMatchObject({ rat: 100, drive: 90 });
      await session.expectNoFault('RATTLE values: the working copy');

      // ---- 9. the saved project on a cold boot: loaded with the stock panel
      await session.client.call('run.mode', { mode: 'paused' });
      const cold = await Session.start({ ...options, card: undefined, dsp: 'sharc', env: { DIGI_COLD_RELAX_FS: '1' } });
      try {
        const csym = await boot(cold, savedCard);
        const c = rig(cold, csym, image.plan);
        await c.tap('SETTINGS');
        await waitEmulated(cold, 300);
        for (let i = 0; i < 3; i++) {
          await c.tap('YES');
          await waitEmulated(cold, 500);
        }
        await c.tap('YES');
        await pollEmulated(cold, () => c.info(), (i) => i.loaded >= 3, { emulatedMs: 15_000, message: 'the project load loaded RATTLE entries' });
        await waitEmulated(cold, 3000);
        const got: Record<string, Values> = {};
        for (const key of Object.keys(expected)) {
          const [p, t] = key.split('/').map(Number);
          got[key] = await c.stored(p!, t!);
        }
        report.cold = { info: await c.info(), got };
        save();
        expect(got, 'every pattern track as saved').toEqual(expected);
        expect(got['0/3'], 'the edit after the save is not in the project').toMatchObject({ set: 0 });
        await c.selectPattern(1);
        await pollEmulated(cold, () => c.live(0), (l) => l.rat === 100 && l.drive === 90, { emulatedMs: 3000, message: 'the DSP has A01 track 1' });
        await cold.expectNoFault('RATTLE values: the project load on a cold boot');
      } finally {
        await cold.close();
      }
    } finally {
      save();
    }
  });
});
