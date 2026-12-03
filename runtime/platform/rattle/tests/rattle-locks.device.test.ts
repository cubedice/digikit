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
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { cardAfter } from '@digi/regression/runtime/write-safety.ts';
import { withSession } from '@digi/regression/session-handle.ts';
import { LANE_INDEX, lockCode, lockDecode, type Locks } from './lock-codes.ts';

// RATTLE's parameter locks (docs/plans/rattle-track-fx.md step 4f, finding 389) on the emulated DTII with the SHARC core. Track 1 (the
// card's 220 Hz sine) has trigs on steps 1, 5, 9 and 13 of A01:
// - a held turn on step 5 records RAT 100 (lane 0) beside a stock OVER lock on that trig; at playback a PC probe at core/dsp-link's
//   dl_forward_frame finds RATTLE's step to RAT 100 in the frame whose OVER is the lock's, and the next trig's restore in the frame
//   whose OVER is the Sound's again;
// - a trigless lock trig on step 3 with DRIVE 100 holds until the note on step 5;
// - steps 9 and 13 held together take TONE 10 (lane 69); an encoder press with step 13 held clears its TONE;
// - the stock trig, track and pattern copy, paste and undo carry the lanes;
// - live recording records RAT locks on the playing steps and changes the Sound, as stock OVER's live recording does;
// - (a sound lock plays the pool Sound's values: host-tested, tests/cf.test.ts; the stock PRESET POOL list took no turn of the panel here);
// - the preset save of a held trig gives the saved Sound its 0, 69 and 70 back and the trig's RATTLE values;
// - the working copy after a lock change (RATTLE's entries unused, RTLK in the record's stream) and DigiKit's restart with the boot
//   record writer alone (DKRT_SAVE_MODE 2) bring the locks back;
// - a pattern whose 80 lanes are taken refuses a RATTLE lock and changes nothing;
// - a project save, a cold boot and the stock load: the lanes are rebuilt, and no lock of index 70 came back as an LFO1 SPEED lock.
// Results: out/rattle-locks/locks.json.

const SCHEDULED = 0x4316501c;
const PATTERNS = 0x41776cb8;
const PATTERN_BYTES = 0x1db8c;
const LOCKS = 0x17e50;
const LIVE_KIT = 0x80004704;
const KITS = 0x426532b8;
const KIT_BYTES = 0x5574;
/** the firmware's working copy: pattern k's record at the arena + 0x310 + k * 0x15c00 (finding 374) */
const WORK_RECORDS = 0x4099d588 + 0x310;
const RECORD_BYTES = 0x15c00;
const RECORD_LOCKS = 0x10a04;
const RECORD_TAIL = 0x15acc;
const OVER = 67;
const EXTENSION_PAGE = 36;
const TRACK_FX_PAGE = 12;
const ENC = { DRIVE: 1, TONE: 2, RAT: 8, OVER: 2, LEVEL: 9 } as const;
const BOOT_RECORD_ONLY = 2;
/** the TX frame word whose low half is OVER of `track` (its track page at 0x80005348 + 0x60 t, indices 64..68 at + 0x130) */
const TX_WORD = (track: number) => 0x80005348 + 0x60 * track + 0x134;

const out = path.join(repoRoot(), 'out', 'rattle-locks');
const bytes = (w: number) => [w >>> 24, (w >>> 16) & 0xff, (w >>> 8) & 0xff, w & 0xff];
const s16 = (v: number) => ((v & 0xffff) << 16) >> 16;
const update = (w: number, p: number) => ({
  track: w & 15,
  rat: (w >>> 4) & 127,
  sag: (w >>> 11) & 127,
  tone: (w >>> 18) & 127,
  drive: w >>> 25,
  step: (p >>> 7) & 1,
});

interface Hit {
  n: number;
  icount: number;
  words?: (string | null)[];
}

function locksCard<T extends { firmware: string }>(options: T, prefix: string, services: string[]) {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, prefix));
  beforeAll(async () => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await seedServices(seed, 'dt2', services);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith(prefix)) throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  return { ...options, cardImage: () => seededCard('dt2', options.firmware, seed) };
}

/** The panel, the lanes and the store of one session. */
function rig(session: Session, sym: (name: string) => number, tag: string) {
  const { edge, tap, turn } = acknowledgedPanel(session);
  const mem = memory(session);
  let shots = 0;
  const shot = async (name: string) => {
    await waitEmulated(session, 200);
    const f = await session.client.framebufferGet({ hash: true, data: true });
    fs.writeFileSync(path.join(out, `${tag}-${String(shots++).padStart(2, '0')}-${name}.png`), oledPng(new Uint8Array(Buffer.from(f.data_b64!, 'base64')), 4));
  };
  const at = async (addr: number, n: number) => {
    const base = addr - (addr % 4);
    const words = await mem.words(base, Math.ceil((addr - base + n) / 4));
    return words.flatMap(bytes).slice(addr - base, addr - base + n);
  };
  const held = async (key: string, fn: () => Promise<void>) => {
    await edge(key, true);
    try {
      await waitEmulated(session, 100);
      await fn();
    } finally {
      await edge(key, false);
    }
    await waitEmulated(session, 300);
  };
  const hold = (modifier: string, key: string) => held(modifier, () => tap(key));
  const selectTrack = (n: number) => hold('TRK', `TRIG ${n}`);
  const pattern = async () => mem.cf(SCHEDULED);
  /** the lanes of the pattern in RAM: the map, the headers and the values */
  const lanesOf = async (p?: number) => {
    const base = (p ?? (await pattern())) + LOCKS;
    const raw = await at(base, 0x5510 + 16 * 128);
    const lane = (track: number, index: number) => {
      const v = raw[0x50a0 + 71 * track + index]!;
      return v === 0xff ? -1 : v;
    };
    const value = (l: number, step: number) => s16((raw[l * 0x102 + 2 + 2 * step]! << 8) | raw[l * 0x102 + 3 + 2 * step]!);
    const header = (l: number) => [raw[l * 0x102]!, raw[l * 0x102 + 1]!];
    const count = (track: number, step: number) => raw[0x5510 + 128 * track + step]!;
    const locks = (track: number, step: number): Locks => {
      const all: Locks = {};
      LANE_INDEX.forEach((index, k) => {
        const l = lane(track, index);
        if (l >= 0) Object.assign(all, lockDecode(k, value(l, step)) ?? {});
      });
      return all;
    };
    const used = () => Array.from({ length: 80 }, (_, l) => header(l)).filter((h) => h[0] !== 0xff).length;
    return { base, lane, value, header, count, locks, used };
  };
  const slot = async (index: number) => {
    const [a, b] = await mem.words(sym('rattle_store') + 8 * index, 2);
    const [drive, tone, sag, cab] = bytes(a!);
    const [o, rout, rat, set] = bytes(b!);
    return { drive: drive!, tone: tone!, sag: sag!, cab: cab!, out: o! > 127 ? o! - 256 : o!, rout: rout!, rat: rat!, set: set! };
  };
  const liveKit = async () => ((await mem.cf(LIVE_KIT)) - KITS) / KIT_BYTES;
  const kitSlot = async (track: number) => slot(16 * (await liveKit()) + (track - 1));
  const info = async () => {
    const w = await mem.words(sym('rattle_lock_info'), 14);
    const names = ['entries', 'entryLanes', 'loads', 'rebuilt', 'dropped', 'edits', 'refused', 'rollbacks', 'dueLocks', 'snapshots', 'oneLane', 'allLanes', 'entryRefused', 'workMarks'];
    return Object.fromEntries(names.map((n, i) => [n, w[i]!])) as Record<string, number>;
  };
  const debug = () => mem.words(sym('rattle_ui_debug'), 8);
  /** the FX key's view on its first page (the stock Track FX page, code 12) or its extension page (36); rattle_ui_debug[6] is the page
   * of the FX view RATTLE saw last */
  const page = async (extension: boolean) => {
    const want = extension ? EXTENSION_PAGE : TRACK_FX_PAGE;
    for (let i = 0; i < 4 && (await debug())[6] !== want; i++) {
      await tap('FX');
      await waitEmulated(session, 500);
    }
    expect((await debug())[6], extension ? 'the extension page' : 'the Track FX page').toBe(want);
  };
  /** RATTLE's locks of one step (0-based) of a track (0-based), read lightly: the track's lane map and three values */
  const stepLocks = async (track: number, step: number): Promise<Locks> => {
    const base = (await pattern()) + LOCKS;
    const map = await at(base + 0x50a0 + 71 * track, 71);
    const all: Locks = {};
    for (const [k, index] of LANE_INDEX.entries()) {
      const lane = map[index]!;
      if (lane === 0xff) continue;
      const v = await at(base + lane * 0x102 + 2 + 2 * step, 2);
      Object.assign(all, lockDecode(k, s16((v[0]! << 8) | v[1]!)) ?? {});
    }
    return all;
  };
  /** turn an encoder with `steps` held until the lock of `field` on the first of them reaches `want`. The stock encoder filter swallows
   * a lone burst after idle (its lead-in), so each step of the loop turns twice in a row. */
  const lockTo = async (track: number, steps: number[], encoder: number, field: keyof Locks, want: number) => {
    const keys = steps.map((s) => `TRIG ${s}`);
    for (const k of keys) await edge(k, true);
    try {
      await waitEmulated(session, 100);
      for (let i = 0; i < 60; i++) {
        const got = (await stepLocks(track - 1, steps[0]! - 1))[field];
        if (got === want) return;
        const from = got ?? (field === 'drive' ? 40 : field === 'tone' ? 64 : 0);
        const far = Math.abs(want - from);
        const detents = (want > from ? 1 : -1) * (far > 12 ? 20 : far > 4 ? 6 : 1);
        await turn(encoder, detents);
        await turn(encoder, detents);
      }
      throw new Error(`encoder ${encoder}: the lock of ${field} did not reach ${want}`);
    } finally {
      for (const k of keys.reverse()) await edge(k, false);
      await waitEmulated(session, 300);
    }
  };
  return { edge, tap, turn, mem, shot, at, held, hold, selectTrack, pattern, lanesOf, stepLocks, slot, kitSlot, liveKit, info, debug, page, lockTo };
}

/** The guest's card writes so far over the session's card: the card a fresh emulator powers up with. */
async function savedCard(session: Session, name: string) {
  const overlay = path.join(session.runDir, `${name}.overlay.bin`);
  await session.client.call('card.overlay', { path: overlay });
  if (!session.cardPath) throw new Error('No source card');
  return cardAfter(session.cardPath, overlay, path.join(session.runDir, name));
}

describeOn('dt2', 'core/rattle parameter locks', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...locksCard(options, 'rattle-locks-card-', ['fx', 'track-keyboard']), dsp: 'sharc', restart: false });
  test('held turns, the frame of an OVER lock, trigless locks, clear, copies, live recording, presets, the working copy, 80 lanes, save and load', { timeout: 3_600_000 }, async () => {
    let session = handle.session;
    const cold: Session[] = [];
    onTestFinished(async () => {
      for (const s of cold) await s.close();
    });
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'locks.json'), `${JSON.stringify(report, null, 2)}\n`);
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT', 'DKRT_SAVE_MODE'], {
      modules: ['core/rattle', 'core/pattern-position', 'core/health'],
    });
    const sym = (name: string) => planSymbol(image.plan, name);
    await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath });
    await session.client.call('run.mode', { mode: 'free' });
    await expectRuntimeUi(session, image.plan, session.runDir);
    let r = rig(session, sym, 'locks');
    const call = <T = unknown>(method: string, params: Record<string, unknown> = {}) => session.client.call<T>(method, params);
    try {
      await r.tap('NO');
      await r.selectTrack(1);
      const a01 = await r.pattern();
      expect(a01, 'A01').toBe(PATTERNS);

      // ---- trigs on steps 1, 5, 9 and 13 of track 1, on the Track FX page (grid recording stays on for the held edits)
      await r.page(false);
      await r.tap('RECORD');
      for (const s of [1, 5, 9, 13]) await r.tap(`TRIG ${s}`);

      // ---- A. step 5: a stock OVER lock (the control) and RAT 100 by a held turn of H
      await r.held('TRIG 5', async () => {
        for (let i = 0; i < 3; i++) await r.turn(ENC.OVER, 30);
      });
      await r.page(true);
      await r.lockTo(1, [5], ENC.RAT, 'rat', 100);
      await r.shot('held-rat-100');
      let lanes = await r.lanesOf();
      const step5 = { locks: lanes.locks(0, 4), lane0: lanes.lane(0, 0), overLane: lanes.lane(0, OVER), count: lanes.count(0, 4), sound: await r.kitSlot(1), info: await r.info() };
      report.held = step5;
      save();
      expect(step5.locks, 'step 5 locks RAT 100').toEqual({ rat: 100 });
      expect(step5.overLane, 'and OVER, the stock lock').toBeGreaterThanOrEqual(0);
      expect(lanes.value(step5.lane0, 4), 'lane 0 holds the code').toBe(lockCode(0, { rat: 100 }));
      expect(step5.count, "the step's lock count: OVER and RATTLE's lane").toBe(2);
      expect(step5.sound.set, "the Sound keeps its values (none)").toBe(0);
      expect(lanes.header(step5.lane0), 'the lane of index 0 on track 1').toEqual([0, 0]);

      // ---- B. a trigless lock trig on step 3 (FUNC + TRIG) with DRIVE 100 (the detail view: a click of H opens it)
      await r.hold('FUNC', 'TRIG 3');
      await r.tap('PUSH H');
      await waitEmulated(session, 300);
      expect((await r.debug())[3], 'the detail view opened').toBeGreaterThan(0);
      await r.lockTo(1, [3], ENC.DRIVE, 'drive', 100);

      // ---- C. steps 9 and 13 held together take TONE 10
      await r.lockTo(1, [9, 13], ENC.TONE, 'tone', 10);
      lanes = await r.lanesOf();
      const both = { s9: lanes.locks(0, 8), s13: lanes.locks(0, 12) };
      // ---- D. an encoder press with step 13 held clears its TONE; step 9 keeps it
      await r.held('TRIG 13', () => r.tap('PUSH B'));
      lanes = await r.lanesOf();
      const cleared = { s3: lanes.locks(0, 2), s9: lanes.locks(0, 8), s13: lanes.locks(0, 12), lane69: lanes.lane(0, 69) };
      await r.shot('detail-cleared');
      await r.tap('NO');
      await r.tap('RECORD');
      report.edits = { both, cleared, info: await r.info() };
      save();
      expect(both, 'both held steps').toEqual({ s9: { tone: 10 }, s13: { tone: 10 } });
      expect(cleared, 'the press cleared step 13 only').toEqual({ s3: { drive: 100 }, s9: { tone: 10 }, s13: {}, lane69: cleared.lane69 });
      expect(cleared.lane69, 'lane 69 stays for step 9').toBeGreaterThanOrEqual(0);

      // ---- playback, frame by frame: RATTLE's updates of track 1 against OVER of track 1 in the same TX frame
      const forward = sym('dl_forward_frame');
      const last = sym('rattle_frame_last');
      await call('pc.probe.set', {
        keep: 6000,
        probes: [{ pc: `0x${forward.toString(16)}`, label: 'send', words: [TX_WORD(0), last, last + 4, last + 8].map((a) => `0x${(a >>> 0).toString(16)}`) }],
      });
      await r.tap('PLAY');
      await waitEmulated(session, 2600);
      const probe = await call<{ probes: { label: string; hits: Hit[] }[] }>('pc.probe.report');
      await call('pc.probe.set', { probes: [] });
      await r.tap('STOP');
      const hits = (probe.probes.find((p) => p.label === 'send')?.hits ?? []).map((h) => {
        const [o, w, p, n] = (h.words ?? []).map((x) => Number(x ?? 0) >>> 0);
        return { over: o! & 0xffff, ...update(w!, p!), sent: n! };
      });
      const steps1 = hits.map((h, i) => ({ ...h, i })).filter((h) => h.track === 0 && h.step);
      const overFrom = hits[0]?.over;
      const iOverOn = hits.findIndex((h) => h.over !== overFrom);
      const iOverOff = iOverOn < 0 ? -1 : hits.findIndex((h, i) => i > iOverOn && h.over === overFrom);
      const at = (i: number) => (i >= 0 ? hits[i] : null);
      const play = {
        frames: hits.length,
        overFrom,
        iOverOn,
        iOverOff,
        onFrame: at(iOverOn),
        offFrame: at(iOverOff),
        trackSteps: steps1.map((h) => ({ i: h.i, rat: h.rat, drive: h.drive, tone: h.tone, over: h.over })),
        consecutive: hits.every((h, i) => !i || h.sent === hits[i - 1]!.sent + 1),
        info: await r.info(),
      };
      report.play = play;
      save();
      expect(hits.length, 'a frame each block').toBeGreaterThan(3000);
      expect(iOverOn, "stock: step 5's OVER lock in a frame").toBeGreaterThan(0);
      expect(play.onFrame, "RATTLE: step 5's RAT 100 in that same frame, as a step").toMatchObject({ track: 0, step: 1, rat: 100, drive: 40 });
      // the next trig of track 1 after step 5 (the card's project has one on step 6) ends the OVER lock and RATTLE's in one frame
      expect(iOverOff, 'stock: the next trig restores OVER').toBeGreaterThan(iOverOn);
      expect(play.offFrame, 'RATTLE: and RAT in that same frame').toMatchObject({ track: 0, step: 1, rat: 0, drive: 40, tone: 64 });
      const trigless = steps1.filter((h) => h.i < iOverOn);
      expect(trigless.at(-1), 'the trigless lock of step 3: DRIVE 100 before step 5').toMatchObject({ drive: 100, rat: 0 });
      expect(steps1.filter((h) => h.i > trigless.at(-1)!.i && h.i < iOverOn), 'and it holds until the note of step 5').toEqual([]);
      const step9 = steps1.findIndex((h) => h.i > iOverOff && h.tone === 10);
      expect(steps1[step9], "step 9 plays its TONE lock").toMatchObject({ tone: 10, rat: 0, drive: 40 });
      expect(steps1[step9 + 1], "step 13: its TONE lock is cleared, TONE back to the Sound's").toMatchObject({ tone: 64, rat: 0, drive: 40 });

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
      // ---- F. track copy, paste and undo: track 1 onto track 2 (FUNC + RECORD, FUNC + STOP)
      await r.hold('FUNC', 'RECORD');
      await r.selectTrack(2);
      await r.hold('FUNC', 'STOP');
      lanes = await r.lanesOf();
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
      report.copies = { trigPasted, trigUndone, trackPasted, trackUndone, patternPasted, patternUndone };
      save();
      expect(trigPasted.rattle, 'the trig paste carries the RATTLE lock').toEqual({ rat: 100 });
      expect(trigPasted.over, 'as it carries the stock OVER lock').toBeGreaterThan(0);
      expect(trigUndone.rattle.rat !== undefined, "the paste repeated leaves the RATTLE lock as it leaves OVER's").toBe(trigUndone.over >= 0);
      expect(trackPasted, 'the track paste carries the lanes').toEqual({ s5: { rat: 100 }, s3: { drive: 100 }, s9: { tone: 10 } });
      expect(trackUndone, 'and its undo removes them').toEqual({ s5: {}, lane0: -1 });
      expect(patternPasted, 'the pattern paste carries them').toEqual({ s5: { rat: 100 }, s9: { tone: 10 } });
      expect(patternUndone, 'and its undo').toEqual({ s5: {}, used: a02Used, lane0: -1 });
      await session.expectNoFault('RATTLE locks, part 1');

      // ---- H. live recording on track 3 (trigs on the odd steps): stock OVER and RATTLE's RAT turned while RECORD + PLAY runs
      await r.selectTrack(3);
      await r.tap('RECORD');
      for (let s = 1; s <= 15; s += 2) await r.tap(`TRIG ${s}`);
      await r.tap('RECORD');
      const sound3 = async () => {
        const kit = await r.mem.cf(LIVE_KIT);
        const b = await r.at(kit + 0x34 + 2 * 0x450 + 0x14 + 2 * OVER, 2);
        return { over: s16((b[0]! << 8) | b[1]!), rattle: await r.kitSlot(3) };
      };
      const liveBefore = await sound3();
      await r.page(false);
      await r.hold('RECORD', 'PLAY');
      await waitEmulated(session, 800);
      for (let i = 0; i < 5; i++) {
        await r.turn(ENC.OVER, 6);
        await waitEmulated(session, 160);
      }
      await r.page(true);
      for (let i = 0; i < 8; i++) {
        await r.turn(ENC.RAT, 6);
        await waitEmulated(session, 160);
      }
      await r.tap('STOP');
      await waitEmulated(session, 300);
      lanes = await r.lanesOf();
      const overLane3 = lanes.lane(2, OVER);
      const overSteps = overLane3 < 0 ? [] : Array.from({ length: 16 }, (_, s) => s).filter((s) => lanes.value(overLane3, s) >= 0);
      const ratSteps = Array.from({ length: 16 }, (_, s) => s).filter((s) => lanes.locks(2, s).rat !== undefined);
      const live = { before: liveBefore, after: await sound3(), overSteps, ratSteps, rats: ratSteps.map((s) => lanes.locks(2, s).rat) };
      report.live = live;
      save();
      // stock live recording (measured): a knob turn records a lock on the track's current step, trig or not, and changes the Sound
      expect(live.overSteps.length, 'stock: live recording recorded OVER locks').toBeGreaterThan(0);
      expect(live.after.over, "stock: and changed OVER's Sound value").not.toBe(live.before.over);
      expect(live.ratSteps.length, 'RATTLE: RAT locks on the playing steps').toBeGreaterThan(0);
      expect(live.after.rattle.rat, "RATTLE: and the Sound's RAT, as stock OVER's").toBeGreaterThan(live.before.rattle.rat);
      expect(Math.max(...live.rats.map((v) => v!)), "the last lock is the Sound's last value").toBe(live.after.rattle.rat);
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
      const work = async () => {
        const rec = WORK_RECORDS;
        const entries = await r.at(rec + RECORD_LOCKS, 80 * 0x102);
        const tail = await r.at(rec + RECORD_TAIL, RECORD_BYTES - RECORD_TAIL);
        const header = (i: number) => [entries[i * 0x102]!, entries[i * 0x102 + 1]!];
        // the track keyboard's stream: the tail's payload, then the payloads of the unused entries in their order
        const stream: number[] = tail.slice(6);
        for (let i = 0; i < 80; i++) if (header(i)[0] === 0xff && header(i)[1] === 0xff) stream.push(...entries.slice(i * 0x102 + 2, i * 0x102 + 0x102));
        const tkr1 = String.fromCharCode(...tail.slice(0, 4)) === 'TKR1';
        let at = (tail[4]! << 8) | tail[5]!;
        const tags: string[] = [];
        let rtlk: number[] | null = null;
        while (tkr1 && at + 6 <= stream.length && stream[at]) {
          const tag = String.fromCharCode(...stream.slice(at, at + 4));
          const n = (stream[at + 4]! << 8) | stream[at + 5]!;
          tags.push(tag);
          if (tag === 'RTLK') rtlk = stream.slice(at + 6, at + 6 + n);
          at += 6 + n;
        }
        const track1 = Array.from({ length: 80 }, (_, i) => header(i)).filter((h) => h[1] === 0).map((h) => h[0]);
        return { tkr1, tags, rtlkLanes: rtlk ? rtlk[1] : 0, track1Ids: track1, unused: Array.from({ length: 80 }, (_, i) => header(i)).filter((h) => h[0] === 0xff).length };
      };
      await pollEmulated(session, work, (w) => w.tags.includes('RTLK'), { emulatedMs: 8000, message: "the working copy's record took RTLK" });
      const working = await work();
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
      lanes = await r.lanesOf();
      const restarted = { s5: lanes.locks(0, 4), s3: lanes.locks(0, 2), s9: lanes.locks(0, 8), over: lanes.lane(0, OVER), info: await r.info() };
      report.restart = restarted;
      save();
      expect(restarted, 'the locks after the restart').toMatchObject({ s5: { rat: 100 }, s3: { drive: 100 }, s9: { tone: 10 } });
      expect(restarted.over, "and the stock OVER lock").toBeGreaterThanOrEqual(0);
      expect(restarted.info.rebuilt, 'rebuilt from RTLK').toBeGreaterThan(0);

      // ---- M. 80 lanes: the pattern's free lanes taken by planted empty stock lanes (tracks 9 to 16, indices 25 to 34); a held turn
      // of ROUT (no lane 70 on track 1 yet) is refused and changes nothing, then the planted lanes go again
      lanes = await r.lanesOf();
      const planted: number[] = [];
      {
        const free = Array.from({ length: 80 }, (_, l) => l).filter((l) => lanes.header(l)[0] === 0xff);
        let k = 0;
        for (const l of free) {
          const track = 8 + Math.floor(k / 10);
          const index = 25 + (k % 10);
          k++;
          const hdr = lanes.base + l * 0x102;
          await call('mem.cf.write', { addr: hdr, hex: Buffer.from([index, track]).toString('hex') });
          await call('mem.cf.write', { addr: lanes.base + 0x50a0 + 71 * track + index, hex: Buffer.from([l]).toString('hex') });
          planted.push(l, track, index);
        }
      }
      expect((await r.lanesOf()).used(), 'all 80 lanes taken').toBe(80);
      const refusedBefore = (await r.info()).refused!;
      await r.page(true);
      await r.tap('PUSH H');
      await r.tap('RECORD');
      await r.held('TRIG 1', async () => {
        for (let i = 0; i < 3; i++) await r.turn(6, 10);
      });
      await r.shot('lock-mem-full');
      await r.tap('RECORD');
      await r.tap('NO');
      lanes = await r.lanesOf();
      const full = { refused: (await r.info()).refused! - refusedBefore, lane70: lanes.lane(0, 70), s1: lanes.locks(0, 0), used: lanes.used() };
      for (let i = 0; i < planted.length; i += 3) {
        const [l, track, index] = planted.slice(i, i + 3) as [number, number, number];
        await call('mem.cf.write', { addr: lanes.base + l * 0x102, hex: 'ffff' });
        await call('mem.cf.write', { addr: lanes.base + 0x50a0 + 71 * track + index, hex: 'ff' });
      }
      report.full = full;
      save();
      expect(full.refused, 'the turn was refused').toBeGreaterThan(0);
      expect([full.lane70, full.s1, full.used], 'and nothing changed').toEqual([-1, {}, 80]);

      // ---- N. a project save, a fresh emulator on the written card and the stock project load: the lanes rebuilt from RTLK, and on
      // track 1 only the lanes of OVER and RATTLE's indices (no LFO1 SPEED lock came back from a lane of 70)
      await r.hold('FUNC', 'SETTINGS');
      await waitEmulated(session, 300);
      await r.tap('YES');
      await waitEmulated(session, 4000);
      const savedWork = await work();
      await session.expectNoFault('RATTLE locks before the cold boot');
      const card = await savedCard(session, 'locks-saved');
      session = await Session.start({ ...options, card: undefined, cardImage: undefined, dsp: 'sharc', env: { DIGI_COLD_RELAX_FS: '1' } });
      cold.push(session);
      const epoch = Number((await session.status()).epoch);
      await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card });
      await session.client.call('run.mode', { mode: 'free' });
      await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
      r = rig(session, sym, 'locks-cold');
      await r.tap('SETTINGS');
      await waitEmulated(session, 300);
      for (let i = 0; i < 3; i++) {
        await r.tap('YES');
        await waitEmulated(session, 500);
      }
      await r.tap('YES');
      await waitEmulated(session, 6000);
      await r.shot('project-loaded');
      lanes = await r.lanesOf();
      const indices1 = Array.from({ length: 80 }, (_, l) => lanes.header(l)).filter((h) => h[1] === 0).map((h) => h[0]).sort((a, b) => a - b);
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

// CANOPY's packed locks (finding 347) beside RATTLE's on one CANOPY track: a held turn of CANOPY's COLOR and of RAT on step 5 take their
// own lanes; at playback CANOPY's capture takes its packed value from the due event and RATTLE its RAT from the same event; a project
// save and the pattern reload from Temp (FUNC + NO: the stock pattern loader over the saved record) bring both back.
describeOn('dt2', 'core/rattle parameter locks beside CANOPY', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions('dt2', { fresh: true });
  const moduleFile = moduleArtifact('dt2', 'digikit/canopy');
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, 'rattle-locks-canopy-'));
  beforeAll(async () => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await seedModules(seed, 'dt2', [{ file: moduleFile, name: 'canopy.dkm', needs: ['machines', 'instrument', 'track-keyboard'] }]);
    await seedServices(seed, 'dt2', ['fx']);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith('rattle-locks-canopy-')) throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  const handle = withSession({ ...options, cardImage: () => seededCard('dt2', options.firmware, seed), dsp: 'sharc', restart: false });
  test("CANOPY's packed lock and RATTLE's on one trig: lanes, playback, save and reload", { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'canopy.json'), `${JSON.stringify(report, null, 2)}\n`);
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['core/rattle', 'core/instrument-play', 'core/track-keyboard', 'core/pattern-position', 'core/health'],
    });
    await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath });
    await session.client.call('run.mode', { mode: 'free' });
    const dk = liveProtocol(session);
    await dk.select(['modules/canopy.dkm']);
    const epoch = Number((await session.status()).epoch);
    await dk.restart();
    await dk.waitForBoot();
    const sym = await instrumentSymbols(session, image.plan);
    const cf = async (name: string, index = 0) => (((await session.client.memPeek(sym(name) + 4 * index)) ?? 0) >>> 0);
    await waitInstrumentReady(cf);
    await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
    const r = rig(session, sym, 'canopy');
    const call = <T = unknown>(method: string, params: Record<string, unknown> = {}) => session.client.call<T>(method, params);
    try {
      await r.tap('NO');
      // CANOPY on track 1 (as rattle-card's CANOPY half): MACHINE SEL, the last entry, YES twice; trigs on steps 1 and 5
      await r.selectTrack(1);
      await r.hold('FUNC', 'SRC');
      for (let i = 0; i < 20; i++) await r.tap('DOWN');
      await r.tap('YES');
      await r.tap('YES');
      const admitted = async () => Promise.all(Array.from({ length: 4 }, (_, i) => cf('ip_tracks', i)));
      await pollEmulated(session, admitted, (t) => t.includes(0), { emulatedMs: 60_000, message: 'CANOPY admitted on track 1' });
      // the trigs, then CANOPY's SRC page 0 (COLOR on encoder B, as pattern-copy.device.test.ts drives it) and the held turn in grid
      // recording
      await r.tap('RECORD');
      await r.tap('TRIG 1');
      await r.tap('TRIG 5');
      await r.tap('RECORD');
      await r.tap('SRC');
      await pollEmulated(session, () => cf('ip_src_debug', 0), (t) => t === 0, { emulatedMs: 30_000, message: "CANOPY's SRC page on track 1" });
      for (let i = 0; i < 4 && (await cf('ip_src_debug', 1)) !== 0; i++) await r.tap('SRC');
      expect(await cf('ip_src_debug', 1), "CANOPY's SRC page 0").toBe(0);
      // the indices of track 1's lanes before: CANOPY's packed lock takes a lane of an index of its own
      const indicesOf = async () => {
        const l = await r.lanesOf();
        return Array.from({ length: 71 }, (_, i) => i).filter((i) => l.lane(0, i) >= 0);
      };
      const indicesBefore = await indicesOf();
      await r.tap('RECORD');
      await r.edge('TRIG 5', true);
      try {
        await r.turn(2, 20); // COLOR
        await r.turn(2, 20);
        await waitEmulated(session, 500);
        await r.shot('color-held');
      } finally {
        await r.edge('TRIG 5', false);
      }
      await r.tap('RECORD');
      const canopyIndex = async () => (await indicesOf()).find((i) => !indicesBefore.includes(i) && ![0, 69, 70].includes(i)) ?? -1;
      await pollEmulated(session, canopyIndex, (i) => i >= 0, { emulatedMs: 10_000, message: "CANOPY's COLOR lock" });
      const colorIndex = await canopyIndex();
      await r.page(true);
      await r.tap('RECORD');
      await r.lockTo(1, [5], ENC.RAT, 'rat', 100);
      await r.tap('RECORD');
      const canopyLane = async () => {
        const l = await r.lanesOf();
        const lane = l.lane(0, colorIndex);
        return { index: colorIndex, lane, value: lane >= 0 ? l.value(lane, 4) : -1, rattle: l.locks(0, 4) };
      };
      const recorded = await canopyLane();
      report.recorded = recorded;
      save();
      expect(recorded.lane, "CANOPY's COLOR lane").toBeGreaterThanOrEqual(0);
      expect(recorded.value & 3, 'a tagged packed value').toBe(1);
      expect(recorded.rattle, "RATTLE's RAT on the same step").toEqual({ rat: 100 });

      // playback: CANOPY's capture takes a packed snapshot, RATTLE's update of track 1 carries RAT 100 as a step
      const forward = sym('dl_forward_frame');
      const last = sym('rattle_frame_last');
      const captures = await cf('ip_lock_capture_debug', 9);
      await call('pc.probe.set', { keep: 6000, probes: [{ pc: `0x${forward.toString(16)}`, label: 'send', words: [last, last + 4].map((a) => `0x${(a >>> 0).toString(16)}`) }] });
      await r.tap('PLAY');
      await waitEmulated(session, 2000);
      const probe = await call<{ probes: { label: string; hits: Hit[] }[] }>('pc.probe.report');
      await call('pc.probe.set', { probes: [] });
      await r.tap('STOP');
      const steps = (probe.probes.find((p) => p.label === 'send')?.hits ?? [])
        .map((h) => {
          const [w, p] = (h.words ?? []).map((x) => Number(x ?? 0) >>> 0);
          return update(w!, p!);
        })
        .filter((u) => u.track === 0 && u.step);
      const played = { canopyCaptures: (await cf('ip_lock_capture_debug', 9)) - captures, captureError: await cf('ip_lock_capture_error'), steps, info: await r.info() };
      report.played = played;
      save();
      expect(played.canopyCaptures, "CANOPY's capture took its packed lock").toBeGreaterThan(0);
      expect(played.captureError, 'without an error').toBe(0);
      expect(steps.some((u) => u.rat === 100), "RATTLE's RAT 100 at step 5").toBe(true);

      // a project save, both locks cleared (the page key and PLAY with step 5 held: CLEAR LOCKS), then the pattern reload from Temp
      await r.hold('FUNC', 'SETTINGS');
      await waitEmulated(session, 300);
      await r.tap('YES');
      await waitEmulated(session, 4000);
      await r.tap('RECORD');
      await r.held('TRIG 5', () => r.hold('FX', 'PLAY'));
      await r.tap('RECORD');
      const cleared = await canopyLane();
      await r.hold('FUNC', 'NO');
      await waitEmulated(session, 1500);
      const reloaded = await canopyLane();
      report.reload = { cleared, reloaded, info: await r.info() };
      save();
      expect(cleared, 'CLEAR LOCKS took both').toMatchObject({ lane: -1, rattle: {} });
      expect(reloaded.value, "the reload brought CANOPY's packed value back").toBe(recorded.value);
      expect(reloaded.rattle, "and RATTLE's RAT 100 (RTLK)").toEqual({ rat: 100 });
      await session.expectNoFault('RATTLE and CANOPY locks');
    } finally {
      save();
    }
  });
});
