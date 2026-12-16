import fs from 'node:fs';
import path from 'node:path';
import { oledPng, repoRoot } from '@digi/test-support';
import { afterAll, beforeAll, expect, test } from 'vitest';
import { seedServices } from '@digi/regression/runtime/card-seed.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { loadedServiceSymbols } from '@digi/regression/runtime/loaded-service-symbols.ts';
import { memory } from '@digi/regression/runtime/memory.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { comparePcmAligned } from '@digi/regression/runtime/pcm-compare.ts';
import { readFloatWav } from '@digi/regression/runtime/pcm-files.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';

// Step 4a of docs/plans/rattle-track-fx.md (finding 385): the firmware facts that RATTLE's parameter locks rest on, on the emulated
// DTII. The stock lock lanes of Sound indices 0, 69 and 70 (the lanes RATTLE would use) are planted in the pattern as the stock
// set-lock routine writes them, and the pattern plays: the stock applies them to the track's parameter mirror (the positive
// control), and the PCM, the MIDI output and the Sounds' indices 69 and 70 (the fx send amounts) do not change; an OVER lock on the
// same trigs does change the PCM. PC probes on the block interrupt handler give the order of the frame's send, the due events and
// the next frame's build, and which due site a trigless lock takes. A project save and a trig-held stock turn show which ids the
// stock writes for the lanes, and that a lock change reaches the working copy at once. The sound save of a held trig (SAVE P-LOCK
// AS PRESET), the lock clear of a held trig and the encoders of the SRC page with a held trig are recorded too.
// Results and screenshots: out/rattle-facts/.

const hex = (n: number) => `0x${(n >>> 0).toString(16)}`;
const SCHEDULED = 0x4316501c; // the pattern object being edited (finding 347)
const LOCKS = 0x17e50; // its 80 lock lanes of 0x102 bytes: index, track, 128 s16 values (finding 347)
const LANE = 0x102;
const MAP = 0x50a0; // lane of track * 71 + index, 0xff none
const COUNTS = 0x5510; // locks of track * 128 + step
const LIVE_KIT = 0x80004704;
const WORK_RECORD = 0x4099d588 + 0x310; // pattern 0's record in the working copy (finding 374)
const WORK_LANES = 0x10a04;
const RATTLE_LANES = [0, 69, 70] as const;
const OVER = 67;
const OVER_ID = 74; // the save table's position of index 67 (0x40213a50)
/** Planted values, stock lock values (`x << 8`): since step 4f RATTLE plays a lane value of 0, 69 or 70 whose low byte is not 0 as its
 * own code (finding 389), so values of the stock's form keep these facts about the stock alone. Steps 0 and 4 are track 1's first two
 * trigs. */
const PLANT: Record<number, [number, number][]> = {
  0: [[0, 0x1200], [4, 0x2100]],
  69: [[0, 0x2a00], [4, 0x0100]],
  70: [[0, 0x0100], [4, 0x7f00]],
};
const PROBES = {
  handler: 0x4002dd0c,
  frameSend: 0x4002dd74,
  due1Test: 0x4002e348,
  due1: 0x4002e358,
  due2Test: 0x4002e5c2,
  due2: 0x4002e5d2,
  frameBuilt: 0x4002ecf8, // after the per-track copy loop: once a run
  mirrorCopy: 0x4002d438,
  due2After: 0x4002e5d8,
};
/** the words holding track 1's raw parameter mirror (0x80003362 + 0x8e t + 2 i, finding 384) halfwords of indices 0 (low half of
 * the first), 69 and 70 (the second) */
const ROW_WORDS = ['0x80003360', '0x800033ec'];

function factsCard<T extends { firmware: string }>(options: T) {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, 'rattle-facts-card-'));
  beforeAll(async () => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await seedServices(seed, 'dt2', ['fx']);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith('rattle-facts-card-'))
      throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  return { ...options, cardImage: () => seededCard('dt2', options.firmware, seed) };
}

interface Hit {
  n: number;
  icount: number;
  stack?: (string | null)[];
  words?: (string | null)[];
}
interface ProbeEntry {
  pc: string;
  label: string;
  count: number;
  hits: Hit[];
}
interface ProbeReport {
  probes: ProbeEntry[];
}

const realtime = (h: string) =>
  (h.match(/(..)/g) ?? []).filter((b) => parseInt(b, 16) < 0xf8).join('');

describeOn('dt2', 'core/rattle step 4a: the firmware facts of locks and Sounds', () => {
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...factsCard(options), dsp: 'sharc', restart: false });
  test('lanes 0, 69 and 70, the due sites, the frame order and the stock lock paths', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    const out = path.join(repoRoot(), 'out', 'rattle-facts');
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'facts.json'), `${JSON.stringify(report, null, 2)}\n`);
    try {
      const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
        modules: ['core/rattle', 'core/health'],
      });
      await session.client.firmwareLoad({
        syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath,
      });
      await session.client.call('run.mode', { mode: 'free' });
      await expectRuntimeUi(session, image.plan, session.runDir);
      const { edge, tap, turn } = acknowledgedPanel(session);
      await tap('NO');
      const sym = await loadedServiceSymbols(session, image.plan, ['fx']);
      const mem = memory(session);
      const call = <T = unknown>(method: string, params: Record<string, unknown> = {}) => session.client.call<T>(method, params);
      const byte = async (a: number) => ((await mem.half(a & ~1)) >> (a & 1 ? 0 : 8)) & 0xff;
      const write = (addr: number, bytes: number[]) => call('mem.cf.write', { addr, hex: Buffer.from(bytes).toString('hex') });
      const s16 = (v: number) => [(v >>> 8) & 0xff, v & 0xff];
      const debug = () => mem.words(sym('rattle_ui_debug'), 8);
      const shot = async (name: string) => {
        await waitEmulated(session, 150);
        const f = await session.client.framebufferGet({ hash: true, data: true });
        fs.writeFileSync(path.join(out, `${name}.png`), oledPng(new Uint8Array(Buffer.from(f.data_b64!, 'base64')), 4));
      };

      // ---- the lanes, read and written as the stock routines do (0x40040702 set, 0x40040822 clear, 0x400405ce get)
      const locks = async () => (await mem.cf(SCHEDULED)) + LOCKS;
      const laneOf = async (track: number, index: number) => {
        const slot = await byte((await locks()) + MAP + track * 71 + index);
        return slot === 0xff ? -1 : slot;
      };
      const lockValue = async (track: number, index: number, step: number) => {
        const slot = await laneOf(track, index);
        return slot < 0 ? -1 : await mem.half((await locks()) + slot * LANE + 2 + 2 * step);
      };
      const count = async (track: number, step: number) => byte((await locks()) + COUNTS + track * 128 + step);
      const plant = async (track: number, index: number, values: [number, number][]) => {
        const L = await locks();
        let slot = await laneOf(track, index);
        if (slot < 0) {
          for (let k = 0; k < 80 && slot < 0; k++) if ((await mem.half(L + k * LANE)) === 0xffff) slot = k;
          if (slot < 0) throw new Error('no free lock lane');
          await write(L + slot * LANE, [index, track]);
          await write(L + MAP + track * 71 + index, [slot]);
        }
        for (const [step, value] of values) {
          const at = L + slot * LANE + 2 + 2 * step;
          if ((await mem.half(at)) === 0xffff) await write(L + COUNTS + track * 128 + step, [(await count(track, step)) + 1]);
          await write(at, s16(value));
        }
        return slot;
      };
      const unplant = async (track: number, index: number) => {
        const L = await locks();
        const slot = await laneOf(track, index);
        if (slot < 0) return;
        for (let step = 0; step < 128; step++) {
          const at = L + slot * LANE + 2 + 2 * step;
          if ((await mem.half(at)) !== 0xffff) {
            await write(at, [0xff, 0xff]);
            await write(L + COUNTS + track * 128 + step, [(await count(track, step)) - 1]);
          }
        }
        await write(L + slot * LANE, [0xff, 0xff]);
        await write(L + MAP + track * 71 + index, [0xff]);
      };

      const probe = (keep = 4096, extra: Record<string, unknown>[] = []) =>
        call('pc.probe.set', {
          keep,
          probes: [
            ...Object.entries(PROBES).map(([label, pc]) => ({
              pc: hex(pc), label, stack: ['due1', 'due2', 'mirrorCopy', 'due2After'].includes(label) ? 3 : 0,
              words: label === 'due2After' ? ROW_WORDS : [],
            })),
            ...extra,
          ],
        });
      const probes = async () => {
        const r = await call<ProbeReport>('pc.probe.report');
        return Object.fromEntries(r.probes.map((p) => [p.label, p])) as Record<string, ProbeEntry>;
      };
      const midiOut = async () => {
        const din = (await call<{ hex: string }>('midi.out')).hex;
        let usb = '';
        try {
          usb = (await call<{ hex: string }>('midi.usb.out')).hex;
        } catch {
          usb = '(no usb)';
        }
        return { din, usb };
      };
      const selectTrack = async (n: number) => {
        await edge('TRK', true);
        try {
          await tap(`TRIG ${n}`);
        } finally {
          await edge('TRK', false);
        }
        await waitEmulated(session, 300);
      };
      const fxPage = async (extension: boolean) => {
        await tap('FX');
        await waitEmulated(session, 400);
        for (let i = 0; i < 3 && ((await debug())[6] === 36) !== extension; i++) {
          await tap('FX');
          await waitEmulated(session, 400);
        }
      };
      const hold = async (keys: string[], action: () => Promise<void>) => {
        for (const k of keys) await edge(k, true);
        try {
          await waitEmulated(session, 100);
          await action();
        } finally {
          for (const k of [...keys].reverse()) await edge(k, false);
        }
        await waitEmulated(session, 400);
      };

      /** play the pattern from its start for 2.3 s (steps 1 to 13 at the project's 102 BPM), capturing the PCM, with the probes armed
       * at PLAY. A short PLAY and STOP first: the sequencer builds step 1's event of the next PLAY at STOP, so a lane planted while
       * stopped (no change notification) reaches step 1 only after one. */
      const run = async (label: string, arm = true) => {
        const file = path.join(session.runDir, `rattle-facts-${label}.wav`);
        await tap('PLAY');
        await waitEmulated(session, 300);
        await tap('STOP');
        await waitEmulated(session, 2500); // the one-second sine and the effects' tails
        await midiOut(); // drain
        if (arm) await probe();
        await call('pcm.tap', { action: 'capture', path: file });
        try {
          await waitEmulated(session, 50);
          await tap('PLAY');
          await waitEmulated(session, 2300);
          await tap('STOP');
          await waitEmulated(session, 300);
        } finally {
          await call('pcm.tap', { action: 'capture_stop' });
        }
        const none: Record<string, ProbeEntry> = {};
        return { pcm: readFloatWav(file), midi: await midiOut(), probes: arm ? await probes() : none };
      };
      const counts = (r: Record<string, { count: number }>) =>
        Object.fromEntries(['due1Test', 'due1', 'due2Test', 'due2', 'mirrorCopy'].map((k) => [k, r[k]?.count ?? 0]));
      /** track 1's mirror words of indices 0, 69 and 70 right after each application of its due locks (the second site) */
      const rowsAfter = (r: Record<string, { hits: Hit[] }>) =>
        (r.due2After?.hits ?? [])
          .filter((h) => Number(h.stack?.[0]) === 0)
          .map((h) => [Number(h.words?.[0]) & 0xffff, Number(h.words?.[1]) >>> 16, Number(h.words?.[1]) & 0xffff]);

      // ---- the pattern: cleared (FUNC + PLAY), then track 1 (the card's 220 Hz sine) with trigs on steps 1, 5, 9 and 13 alone
      await hold(['FUNC'], () => tap('PLAY'));
      await selectTrack(1);
      await tap('RECORD');
      for (const s of [1, 5, 9, 13]) await tap(`TRIG ${s}`);
      await tap('RECORD');
      await waitEmulated(session, 500);
      const kit = await mem.cf(LIVE_KIT);
      // nothing may write the 16 Sounds' indices 69 and 70 (the fx send amounts, finding 64)
      await call('guard.set', {
        protect: Array.from({ length: 16 }, (_, t) => {
          const lo = kit + 0x34 + 0x450 * t + 0x14 + 2 * 69;
          return { lo: hex(lo), hi: hex(lo + 4), label: `track ${t + 1} Sound 69..70` };
        }),
        allow_pc: [],
      });

      // ---- 1. the baseline twice (the run-to-run floor)
      const base1 = await run('base1', false);
      const base2 = await run('base2');
      report.baseline = {
        floor: comparePcmAligned(base1.pcm, base2.pcm, 1),
        midi: [base1.midi, base2.midi],
        due: counts(base2.probes),
        rowsAfterApply: rowsAfter(base2.probes),
      };
      save();

      // ---- 2. the lanes of indices 0, 69 and 70 on steps 1 and 5 of track 1
      const slots: Record<number, number> = {};
      for (const i of RATTLE_LANES) slots[i] = await plant(0, i, PLANT[i]!);
      report.planted = {
        slots,
        values: Object.fromEntries(await Promise.all(RATTLE_LANES.map(async (i) => [i, [await lockValue(0, i, 0), await lockValue(0, i, 4)].map(hex)]))),
        counts: [await count(0, 0), await count(0, 4)],
      };
      const lanes = await run('lanes');
      const guard = await call<{ total: number; hits: unknown[] }>('guard.report');
      const lanesCompare = comparePcmAligned(base1.pcm, lanes.pcm, 1);
      const rows = rowsAfter(lanes.probes);
      report.lanes = {
        compare: lanesCompare,
        midi: lanes.midi,
        guard,
        due: counts(lanes.probes),
        due2Stacks: lanes.probes.due2?.hits.slice(0, 8).map((h) => h.stack),
        rowsAfterApply: rows.map((r) => r.map(hex)),
        mirrorCopy: lanes.probes.mirrorCopy?.hits.slice(0, 8).map((h) => h.stack),
      };
      save();

      // ---- 3. the frame's order in the handler, from the lanes run: each due event with a lock list, then the build of the next
      // frame (after the per-track copy loop), then that frame's send at the start of the next handler run (core/dsp-link's tail)
      const ic = (label: string) => (lanes.probes[label]?.hits ?? []).map((h) => h.icount);
      const handlerHits = ic('handler');
      const sends = ic('frameSend');
      const builds = ic('frameBuilt');
      const order = ic('due2').map((x) => {
        const before = handlerHits.filter((h) => h <= x);
        const entry = before.length ? before[before.length - 1]! : null;
        const build = builds.find((y) => y > x);
        const send = sends.find((z) => z > x);
        const nextEntry = handlerHits.find((h) => h > x);
        return {
          due: x,
          entryToDue: entry === null ? null : x - entry,
          sendsBefore: entry === null ? null : sends.filter((z) => z >= entry && z < x).length,
          buildAfter: build === undefined ? null : build - x,
          nextSend: send === undefined ? null : send - x,
          nextEntry: nextEntry === undefined ? null : nextEntry - x,
        };
      });
      report.order = order;
      save();

      // ---- 4. the control: an OVER lock on steps 1 and 5 changes the PCM
      await plant(0, OVER, [[0, 0x7f00], [4, 0x7f00]]);
      const overRun = await run('over');
      await unplant(0, OVER);
      report.over = {
        compare: comparePcmAligned(base1.pcm, overRun.pcm, 1),
        midi: overRun.midi,
      };
      save();

      // ---- 5. the ids the stock writes for the lanes: a project save serializes the pattern (FUNC + SETTINGS, YES)
      const entry = async (lanesAt: number, slot: number) => [await byte(lanesAt + slot * LANE), await byte(lanesAt + slot * LANE + 1)];
      await probe(64, [
        { pc: '0x400dc894', label: 'patternSave', stack: 4 },
        { pc: '0x400dc804', label: 'saveLanes', stack: 3 },
      ]);
      await hold(['FUNC'], () => tap('SETTINGS'));
      await shot('save-1');
      await waitEmulated(session, 300);
      await tap('YES');
      await shot('save-2');
      await pollEmulated(session, async () => (await probes()).saveLanes?.count ?? 0, (n) => n > 0, { emulatedMs: 30_000, message: 'the save wrote the lanes' }).catch(() => undefined);
      await waitEmulated(session, 2000);
      await shot('save-3');
      const saved = await probes();
      const savedLanes = (saved.saveLanes?.hits ?? []).map((h) => Number(h.stack?.[1]));
      report.save = {
        patternSave: saved.patternSave?.hits.slice(0, 4).map((h) => h.stack),
        saveLanes: saved.saveLanes?.hits.slice(0, 4).map((h) => h.stack),
        entries: await Promise.all(savedLanes.slice(0, 2).map(async (at) => ({ at: hex(at), lanes: await Promise.all(RATTLE_LANES.map((i) => entry(at, slots[i]!))) }))),
        arena: await Promise.all(RATTLE_LANES.map((i) => entry(WORK_RECORD + WORK_LANES, slots[i]!))),
      };
      save();

      // ---- 6. a stock lock change writes its lane into the working copy at once (PatternParamLocks::vfunc_17 -> save lane 0x400dc94e)
      await probe(64, [
        { pc: '0x400dc94e', label: 'saveLane', stack: 6 },
        { pc: '0x400dc804', label: 'saveLanes', stack: 3 },
        { pc: '0x40040702', label: 'setLock', stack: 6 },
      ]);
      await fxPage(false);
      await tap('RECORD');
      await hold(['TRIG 1'], async () => {
        for (let i = 0; i < 3; i++) await turn(2, 30); // OVER
      });
      await tap('RECORD');
      await waitEmulated(session, 500);
      const change = await probes();
      const overSlot = await laneOf(0, OVER);
      report.lockChange = {
        setLock: change.setLock?.hits.slice(0, 4).map((h) => h.stack),
        saveLane: change.saveLane?.hits.slice(0, 4).map((h) => h.stack),
        saveLanes: change.saveLanes?.count ?? 0,
        overSlot,
        arenaEntry: overSlot >= 0 ? await entry(WORK_RECORD + WORK_LANES, overSlot) : null,
        arenaLanes: hex(WORK_RECORD + WORK_LANES),
      };
      save();

      // ---- 7. a trigless lock (a lock trig on step 3 with an OVER lock, and lane 0 on step 3): which due site takes it
      await tap('RECORD');
      await hold(['FUNC'], () => tap('TRIG 3'));
      await hold(['TRIG 3'], async () => {
        for (let i = 0; i < 2; i++) await turn(2, -30);
      });
      await tap('RECORD');
      await plant(0, 0, [[2, 0x3300]]);
      const trigless = await run('trigless');
      report.trigless = {
        locksOnStep3: [await count(0, 2), hex(await lockValue(0, OVER, 2)), hex(await lockValue(0, 0, 2))],
        due: counts(trigless.probes),
        due1Stacks: trigless.probes.due1?.hits.slice(0, 6).map((h) => h.stack),
        due2Stacks: trigless.probes.due2?.hits.slice(0, 6).map((h) => h.stack),
        rowsAfterApply: rowsAfter(trigless.probes).map((r) => r.map(hex)),
      };
      save();

      // ---- 8. the sound save of a held trig (PRESET, the second entry, YES; then NO): the snapshot and its lock writes
      const step1 = async () => ({
        over: hex(await lockValue(0, OVER, 0)),
        ...Object.fromEntries(await Promise.all(RATTLE_LANES.map(async (i) => [`lane${i}`, hex(await lockValue(0, i, 0))]))),
      });
      try {
        await probe(16, [
          { pc: '0x40047d00', label: 'snapshot', stack: 4 },
          { pc: '0x40047ea8', label: 'snapshotLock', stack: 0 },
        ]);
        const locksBefore = await step1();
        await tap('RECORD');
        await hold(['TRIG 1'], async () => {
          await tap('PRESET');
          await waitEmulated(session, 500);
          for (let i = 0; i < 4; i++) await tap('UP');
          await tap('DOWN');
          await shot('preset-menu');
          await tap('YES');
          await waitEmulated(session, 800);
          await shot('preset-name');
        });
        for (let i = 0; i < 4; i++) await tap('NO');
        await tap('RECORD');
        const snap = await probes();
        report.snapshot = { locksBefore, calls: snap.snapshot?.count ?? 0, stack: snap.snapshot?.hits[0]?.stack, lockWrites: snap.snapshotLock?.count ?? 0 };
      } catch (e) {
        report.snapshot = { error: String(e) };
      }
      save();

      // ---- 9. the page key held and PLAY with a held trig: the extension page first, then page 1 (all of step 1's locks again)
      const clears: Record<string, unknown> = { before: await step1() };
      await tap('RECORD');
      await fxPage(true);
      clears.pageSeen2 = (await debug())[6];
      await hold(['TRIG 1', 'FX'], () => tap('PLAY'));
      clears.page2 = await step1();
      for (const i of RATTLE_LANES) await plant(0, i, [PLANT[i]![0]!]);
      await plant(0, OVER, [[0, 0x0a00]]);
      clears.replanted = await step1();
      await fxPage(false);
      clears.pageSeen1 = (await debug())[6];
      await hold(['TRIG 1', 'FX'], () => tap('PLAY'));
      clears.page1 = await step1();
      await tap('RECORD');
      report.pageClear = clears;
      save();

      // ---- 10. every encoder of the SRC page with a held trig (step 5): which indices the stock set-lock routine is called with
      await probe(64, [{ pc: '0x40040702', label: 'setLock', stack: 6 }]);
      await tap('SRC');
      await waitEmulated(session, 400);
      await tap('RECORD');
      await shot('src-1');
      await hold(['TRIG 5'], async () => {
        for (let e = 1; e <= 8; e++) for (let i = 0; i < 2; i++) await turn(e, 30);
        await shot('src-2');
      });
      await tap('RECORD');
      await shot('src-3');
      const src = await probes();
      const srcIndices = (src.setLock?.hits ?? []).map((h) => Number(h.stack?.[4] ?? -1));
      report.srcCells = { calls: src.setLock?.count ?? 0, indices: [...new Set(srcIndices)] };
      save();

      // ---- the facts
      const floor = (report.baseline as { floor: { max_abs_err: number } }).floor.max_abs_err;
      expect(rows, 'the stock applies the planted lanes to the mirror at a locked trig (step 5)').toContainEqual([0x2100, 0x0100, 0x7f00]);
      expect(rows, 'and at step 1').toContainEqual([0x1200, 0x2a00, 0x0100]);
      const lanesErr = lanesCompare.max_abs_err ?? 1;
      const overErr = (report.over as { compare: { max_abs_err?: number } }).compare.max_abs_err ?? 0;
      expect(floor, 'two runs without locks give the same samples').toBe(0);
      expect(lanesErr, 'the lanes change no sample').toBe(0);
      expect(overErr, 'an OVER lock on the same trigs does').toBeGreaterThan(0.01);
      expect(realtime(lanes.midi.din), 'no MIDI beyond the baseline (DIN)').toBe(realtime(base2.midi.din));
      expect(realtime(lanes.midi.usb), 'nor USB').toBe(realtime(base2.midi.usb));
      expect(guard.total, 'nothing wrote a Sound’s index 69 or 70').toBe(0);
      const ordered = order.filter((o) => o.buildAfter !== null && o.nextSend !== null);
      expect(ordered.length, 'due events within the probes’ window').toBeGreaterThan(0);
      for (const o of ordered) {
        expect(o.sendsBefore, 'the run sent its frame before the due event').toBe(1);
        expect(o.buildAfter!, 'and builds the next one after it, before the next send').toBeLessThan(o.nextSend!);
      }
      const due1 = (trigless.probes.due1?.hits ?? []).map((h) => Number(h.stack?.[0]));
      expect(due1, 'the trigless lock takes the first due site').toContain(0);
      const laneWrite = (change.saveLane?.hits ?? []).map((h) => [Number(h.stack?.[1]), Number(h.stack?.[4]), Number(h.stack?.[5])]);
      expect(laneWrite, 'a lock change writes its lane into the working copy').toContainEqual([WORK_RECORD + WORK_LANES, OVER, 0]);
      expect((report.lockChange as { arenaEntry: number[] }).arenaEntry, 'as id 74, OVER’s save table position').toEqual([OVER_ID, 0]);
      const savedEntries = (report.save as { entries: { lanes: number[][] }[] }).entries;
      // the stock writes the lanes as ids 0, 0 and 1 (finding 385); since step 4f RATTLE's lane writers write the lanes of 69 and 70 as
      // unused entries (finding 389), and a lane of 0 with stock values as the stock does
      if (savedEntries.length)
        expect(savedEntries[0]!.lanes.map((e) => e[0]), 'the save writes lane 0 as id 0, the lanes of 69 and 70 as unused entries').toEqual([0, 0xff, 0xff]);
      expect(srcIndices, 'no SRC cell locks index 0').not.toContain(0);
      await session.expectNoFault('RATTLE step 4a facts');
    } finally {
      save();
    }
  });
});
