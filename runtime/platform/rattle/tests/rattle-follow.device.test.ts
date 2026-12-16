import fs from 'node:fs';
import path from 'node:path';
import { repoRoot } from '@digi/test-support';
import { afterAll, beforeAll, expect, test } from 'vitest';
import { seedServices } from '@digi/regression/runtime/card-seed.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { rpc } from '@digi/regression/runtime/guest-access.ts';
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

// Step 4e of docs/plans/rattle-track-fx.md (finding 388) on the emulated DTII: the DSP follows the Sound as stock OVER does.
// - A queued pattern switch, frame by frame: a PC probe at core/dsp-link's dl_forward_frame (after RATTLE's tail writer, before the
//   stock driver sends) reads OVER of tracks 1 and 2 in the TX frame and RATTLE's update of that frame. Track 1 has trigs in both
//   patterns: its RATTLE update with the step flag goes out in the frame whose OVER is A02's first. Track 2 has none: neither changes.
// - Stopped: selecting A02 changes neither the stock mirror's OVER nor RATTLE's values; a TRIG key copies A02's Sound into both; a
//   RAT turn applies at once (a glide).
// - An edit after a pattern selection, before the track's next trig, stopped and playing: stock writes only the turned OVER into the
//   track's mirror (BR, which differs between the two Sounds, waits for the trig); RATTLE takes only the turned RAT (DRIVE, which
//   differs too, waits). The trig then copies the edited Sound whole into both.
// - The DSP's state lost (records, state and the receiver's last updates zeroed): the round-robin refresh brings every track back.
// - RATTLE's DSP stats rows (12 PRE, 13 POST) and the receiver's counts, idle and while turns send updates.
// Results: out/rattle-follow/follow.json.

const PATTERNS = 0x41776cb8;
const PATTERN_BYTES = 0x1db8c;
const SCHEDULED = 0x4316501c;
const BR = 64; // the Sound mirror indices of BR and OVER (finding 02)
const OVER = 67;
const MIRROR = (track: number, index: number) => 0x80003362 + track * 0x8e + 2 * index; // the raw mirror (FUN_4002d438)
const RAW = (track: number) => MIRROR(track, OVER);
/** the TX frame word whose low half is OVER of `track` (its track page at 0x80005348 + 0x60 t, indices 64..68 at + 0x130) */
const TX_WORD = (track: number) => 0x80005348 + 0x60 * track + 0x134;
const EXTENSION_PAGE = 36;
const ROWS = 12; // RATTLE's stats rows: 12 PRE, 13 POST, 14 silent tracks, 15 full tracks (finding 383)

const hex8 = (v: number) => (v >>> 0).toString(16).padStart(8, '0');
const update = (w: number, p: number) => ({ track: w & 15, rat: (w >>> 4) & 127, drive: w >>> 25, step: (p >>> 7) & 1 });

function followCard<T extends { firmware: string }>(options: T) {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, 'rattle-follow-card-'));
  beforeAll(async () => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await seedServices(seed, 'dt2', ['fx']);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith('rattle-follow-card-')) throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  return { ...options, cardImage: () => seededCard('dt2', options.firmware, seed) };
}

interface Hit {
  n: number;
  icount: number;
  words?: (string | null)[];
}

describeOn('dt2', 'core/rattle step 4e: the DSP follows the Sound as stock OVER does', () => {
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...followCard(options), dsp: 'sharc', restart: false });
  test('a queued switch frame by frame, stopped selections, trigs and turns, the DSP state lost, the stats rows', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    const out = path.join(repoRoot(), 'out', 'rattle-follow');
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'follow.json'), `${JSON.stringify(report, null, 2)}\n`);
    try {
      const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
        modules: ['core/rattle', 'core/pattern-position', 'core/health'],
      });
      await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath });
      await session.client.call('run.mode', { mode: 'free' });
      await expectRuntimeUi(session, image.plan, session.runDir);
      const { edge, tap, turn } = acknowledgedPanel(session);
      await tap('NO');
      const sym = await loadedServiceSymbols(session, image.plan, ['fx']);
      const mem = memory(session);
      const call = <T = unknown>(method: string, params: Record<string, unknown> = {}) => session.client.call<T>(method, params);
      const rec = planSymbol(image.plan, '_rt_rec');
      const debug = () => mem.words(sym('rattle_ui_debug'), 8);
      /** what each track's DSP has or gets (follow.c's rattle_settings: drive tone sag cab out rout rat flags pattern) */
      const settings = async (track: number) => {
        const [a, b] = await mem.words(sym('rattle_settings') + 12 * track, 2);
        return { drive: a! >>> 24, rat: (b! >>> 8) & 0xff, flags: b! & 0xff };
      };
      const record = async (track: number) => {
        const r = await dspWords(session, rec + 64 * track, 10);
        return { version: r[0]! >>> 24, mix: Math.round(w2f(r[2]!) * 127) };
      };
      const counters = async () => {
        const s = await mem.words(sym('rattle_stats'), 7);
        const rx = await dspWords(session, planSymbol(image.plan, '_rt_rx'), 3);
        return { copies: s[0]!, dueSteps: s[1]!, steps: s[2]!, glides: s[3]!, edits: s[4]!, sent: s[5]!, refreshes: s[6]!, kept: rx[0]!, repeated: rx[1]!, refused: rx[2]! };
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
      const selectPattern = async (n: number) => {
        await tap('PTN');
        await tap(`TRIG ${n}`);
        await pollEmulated(session, () => mem.cf(SCHEDULED), (p) => p === PATTERNS + (n - 1) * PATTERN_BYTES, { emulatedMs: 5000, message: `pattern A0${n}` });
        await waitEmulated(session, 500);
      };
      const fxPage = async (extension: boolean) => {
        await tap('FX');
        await waitEmulated(session, 400);
        for (let i = 0; i < 3 && ((await debug())[6] === EXTENSION_PAGE) !== extension; i++) {
          await tap('FX');
          await waitEmulated(session, 400);
        }
      };
      const over = async (direction: 1 | -1, encoder = 2) => {
        await fxPage(false);
        for (let i = 0; i < 6; i++) await turn(encoder, 28 * direction);
        await waitEmulated(session, 300);
      };
      /** DRIVE of the selected track in the RATTLE detail view (a click of H opens it, NO closes it), until it reaches `want` */
      const drive = async (track: number, want: number) => {
        await fxPage(true);
        await tap('PUSH H');
        await waitEmulated(session, 300);
        for (let i = 0; i < 20 && (await settings(track)).drive < want; i++) await turn(1, 10);
        await tap('NO');
        await waitEmulated(session, 300);
      };
      const rat = async (ticks: number) => {
        await fxPage(true);
        for (let left = Math.abs(ticks); left > 0; left -= 30) await turn(8, Math.sign(ticks) * Math.min(30, left));
        await waitEmulated(session, 300);
      };
      const trigs = async () => {
        await tap('RECORD');
        for (const s of [1, 5, 9, 13]) await tap(`TRIG ${s}`);
        await tap('RECORD');
      };
      const audition = async (track: number) => {
        await tap(`TRIG ${track}`);
        await waitEmulated(session, 300);
      };
      const dspPatch = async (writes: [number, number][]) => {
        await call('run.mode', { mode: 'paused' });
        try {
          await rpc(session, 'dsp.patch', { text: `BASE ${'0'.repeat(64)}\n${writes.map(([a, v]) => `DM ${a.toString(16)} ${hex8(v)}`).join('\n')}\n` });
        } finally {
          await call('run.mode', { mode: 'free' });
        }
      };

      // ---- A01: track 1 trigs, OVER max, RAT up; track 2 BR and OVER max and RAT up, no trigs. A02: track 1 trigs, OVER 0, no RAT;
      // track 2 OVER 0, RAT 0, DRIVE up, no trigs. Then A01 again and a TRIG key on each track: both copy A01's Sounds.
      await selectTrack(1);
      await trigs();
      await over(1);
      await rat(120);
      await selectTrack(2);
      await over(1, 1);
      await over(1);
      await rat(90);
      await selectPattern(2);
      await selectTrack(1);
      await trigs();
      await over(-1);
      await selectTrack(2);
      await over(-1);
      await drive(1, 70);
      const a02Drive2 = (await settings(1)).drive;
      await selectPattern(1);
      await selectTrack(1);
      await audition(1);
      await audition(2);
      const a01 = {
        over1: await mem.half(RAW(0)),
        over2: await mem.half(RAW(1)),
        br2: await mem.half(MIRROR(1, BR)),
        t1: await settings(0),
        t2: await settings(1),
        a02Drive2,
      };
      report.a01 = a01;
      save();
      expect(a01.t1.rat, 'track 1 follows A01').toBeGreaterThan(30);
      expect(a01.t2.rat, 'track 2 follows A01').toBeGreaterThan(10);
      expect(a01.over1, 'A01 OVER of track 1').toBeGreaterThan(0x100);
      expect(a01.br2, 'A01 BR of track 2').toBeGreaterThan(0x100);
      expect(a02Drive2, "A02's DRIVE of track 2 differs from A01's").toBeGreaterThan(a01.t2.drive);

      // ---- stopped: selecting A02 changes nothing; a TRIG key copies A02's Sound; back to A01 the same way
      await selectPattern(2);
      await waitEmulated(session, 300);
      const selected = { over1: await mem.half(RAW(0)), t1: await settings(0), record1: await record(0), counters: await counters() };
      await audition(1);
      await pollEmulated(session, () => record(0), (r) => r.mix === 0, { emulatedMs: 2000, message: 'the trig took A02 on the DSP' });
      const trig = { over1: await mem.half(RAW(0)), t1: await settings(0), record1: await record(0), counters: await counters() };
      report.stopped = { selected, trig };
      save();
      expect(selected.over1, 'stock: a selection leaves the mirror').toBe(a01.over1);
      expect(selected.t1, 'RATTLE: and the values').toEqual(a01.t1);
      expect(selected.record1.mix, 'and the DSP').toBe(a01.t1.rat);
      expect(trig.over1, "stock: the trig copied A02's OVER").toBeLessThan(0x100);
      expect(trig.t1.flags, "RATTLE: the trig copied A02's (no values)").toBe(0);
      expect(trig.counters.copies - selected.counters.copies, 'a copy').toBeGreaterThanOrEqual(1);
      expect(trig.counters.steps - selected.counters.steps, 'sent as a step').toBeGreaterThanOrEqual(1);

      // ---- an edit after the selection, before the track's next trig (finding 388): A02 is selected and track 2 still plays A01's
      // Sound. OVER turned in A02's view: stock writes the turned OVER into the mirror at once and leaves BR (A01's) for the trig.
      // RAT turned there: RATTLE takes the turned RAT at once and leaves DRIVE (A01's). A TRIG key then copies A02's Sound whole.
      const look = async (label: string) => ({
        label,
        br2: await mem.half(MIRROR(1, BR)),
        over2: await mem.half(RAW(1)),
        t2: await settings(1),
        record2: await record(1),
        counters: await counters(),
      });
      /** OVER and RAT of track 2 turned in the live kit's (A02's) view until each moved: the states after each */
      const turnBoth = async (from: Awaited<ReturnType<typeof look>>, prefix: string) => {
        await fxPage(false);
        for (let i = 0; i < 12 && (await mem.half(RAW(1))) === from.over2; i++) await turn(2, 10);
        await waitEmulated(session, 200);
        const overTurned = await look(`${prefix}: OVER turned`);
        await fxPage(true);
        for (let i = 0; i < 12 && (await settings(1)).rat === from.t2.rat; i++) await turn(8, 6);
        await waitEmulated(session, 100);
        const ratTurned = await look(`${prefix}: RAT turned`);
        return { overTurned, ratTurned };
      };
      /** stock and RATTLE in the window, against A01's values `from` */
      const expectWindow = (from: Awaited<ReturnType<typeof look>>, w: Awaited<ReturnType<typeof turnBoth>>, where: string) => {
        expect(w.overTurned.over2, `${where}, stock: the turned OVER at once`).not.toBe(from.over2);
        expect(w.overTurned.br2, `${where}, stock: BR waits for the trig`).toBe(from.br2);
        expect(w.overTurned.t2, `${where}: an OVER turn leaves RATTLE`).toEqual(from.t2);
        expect(w.ratTurned.t2.rat, `${where}, RATTLE: the turned RAT at once`).not.toBe(from.t2.rat);
        expect(w.ratTurned.t2.drive, `${where}, RATTLE: DRIVE waits for the trig`).toBe(from.t2.drive);
        expect(w.ratTurned.record2.mix, `${where}: the DSP took the RAT within 100 ms`).toBe(w.ratTurned.t2.rat);
        expect(w.ratTurned.counters.glides, `${where}: as a glide`).toBeGreaterThan(from.counters.glides);
        expect(w.ratTurned.br2, `${where}, stock: BR still waits`).toBe(from.br2);
        expect(w.ratTurned.over2, `${where}: a RAT turn leaves OVER`).toBe(w.overTurned.over2);
      };
      await selectTrack(2);
      const stoppedFrom = await look('stopped: A02 selected, track 2 plays A01');
      const stoppedWindow = await turnBoth(stoppedFrom, 'stopped');
      await audition(2);
      await pollEmulated(session, () => settings(1), (s) => s.drive === a02Drive2, { emulatedMs: 2000, message: "the trig copied A02's Sound" });
      const stoppedTrig = await look('stopped: a TRIG key on track 2');
      report.window = { stopped: { from: stoppedFrom, ...stoppedWindow, trig: stoppedTrig } };
      save();
      expect(stoppedFrom.br2, "stopped: track 2 plays A01's BR").toBe(a01.br2);
      expect(stoppedFrom.over2, "and A01's OVER").toBe(a01.over2);
      expect(stoppedFrom.t2, "and A01's RATTLE values").toEqual(a01.t2);
      expectWindow(stoppedFrom, stoppedWindow, 'stopped');
      expect(stoppedWindow.ratTurned.counters.steps, 'stopped: no step before the trig').toBe(stoppedFrom.counters.steps);
      expect(stoppedTrig.br2, "stopped, stock: the trig copied A02's BR").toBeLessThan(0x100);
      expect(stoppedTrig.over2, "and A02's turned OVER").toBe(stoppedWindow.overTurned.over2);
      expect(stoppedTrig.t2, "stopped, RATTLE: the trig copied A02's Sound").toEqual({ ...stoppedWindow.ratTurned.t2, drive: a02Drive2 });
      expect(stoppedTrig.counters.steps - stoppedWindow.ratTurned.counters.steps, 'as a step').toBeGreaterThanOrEqual(1);

      await selectPattern(1);
      await audition(2);
      await selectTrack(1);
      await audition(1);
      await pollEmulated(session, () => record(0), (r) => r.mix === a01.t1.rat, { emulatedMs: 2000, message: 'A01 again' });
      expect(await settings(1), "track 2 plays A01's Sound again").toEqual(a01.t2);

      // ---- a turn applies at once (a glide): RAT of track 1 down 20
      const beforeTurn = await counters();
      await fxPage(true);
      // the stock encoder filter swallows the lead-in after idle: turn until the value moves
      for (let i = 0; i < 12 && (await settings(0)).rat === a01.t1.rat; i++) await turn(8, -8);
      const turned = await settings(0);
      await waitEmulated(session, 100);
      const turnedRecord = await record(0);
      report.turn = { before: a01.t1.rat, after: turned.rat, record: turnedRecord, counters: await counters() };
      save();
      expect(turned.rat, 'the turn').toBeLessThan(a01.t1.rat);
      expect(turnedRecord.mix, 'the DSP took it within 100 ms').toBe(turned.rat);
      expect((await counters()).glides - beforeTurn.glides, 'as glides').toBeGreaterThanOrEqual(1);
      const t1Rat = turned.rat;

      // ---- the queued switch, frame by frame
      const forward = planSymbol(image.plan, 'dl_forward_frame');
      const last = planSymbol(image.plan, 'rattle_frame_last');
      // the pattern core/pattern-position says plays (its record's word 6): the probe is armed at the boundary, and the stock copies
      // a track's new Sound at a later trig (finding 384: 392 ms after it)
      const ppPosition = planSymbol(image.plan, 'pp_position');
      const playing = async () => Math.round(((await mem.cf(ppPosition + 24)) - PATTERNS) / PATTERN_BYTES);
      await tap('PLAY');
      await waitEmulated(session, 1500);
      await tap('PTN');
      await tap('TRIG 2');
      await pollEmulated(session, playing, (n) => n === 1, { emulatedMs: 60_000, message: 'A02 started playing' });
      await call('pc.probe.set', {
        keep: 6000,
        probes: [{ pc: `0x${forward.toString(16)}`, label: 'send', words: [TX_WORD(0), TX_WORD(1), last, last + 4, last + 8].map((a) => `0x${(a >>> 0).toString(16)}`) }],
      });
      await waitEmulated(session, 2500);
      const probe = await call<{ probes: { label: string; hits: Hit[] }[] }>('pc.probe.report');
      await call('pc.probe.set', { probes: [] });
      // the window while A02 plays: track 2 has no trigs, so it plays A01's Sound until the end; OVER and RAT turned in A02's view
      await selectTrack(2);
      const playingFrom = await look('playing: A02 plays, track 2 plays A01');
      const playingWindow = await turnBoth(playingFrom, 'playing');
      await waitEmulated(session, 1000);
      const playingLater = await look('playing: 1 s later, still no trig on track 2');
      await tap('STOP');
      report.window = { ...(report.window as object), playing: { from: playingFrom, ...playingWindow, later: playingLater } };
      save();
      expect(playingFrom.br2, "playing: track 2 plays A01's BR").toBe(a01.br2);
      expect(playingFrom.over2, "and A01's OVER").toBe(a01.over2);
      expect(playingFrom.t2, "and A01's RATTLE values").toEqual(a01.t2);
      expectWindow(playingFrom, playingWindow, 'playing');
      expect(playingLater.br2, 'playing: no trig, BR still waits').toBe(a01.br2);
      expect(playingLater.over2, 'and OVER stays the turned one').toBe(playingWindow.ratTurned.over2);
      expect(playingLater.t2, 'and RATTLE keeps the turned RAT on A01 values').toEqual(playingWindow.ratTurned.t2);
      const hits = (probe.probes.find((p) => p.label === 'send')?.hits ?? []).map((h) => {
        const [o1, o2, w, p, n] = (h.words ?? []).map((x) => Number(x ?? 0) >>> 0);
        return { over1: o1! & 0xffff, over2: o2! & 0xffff, ...update(w!, p!), w: w!, p: p!, sent: n! };
      });
      const over1From = hits[0]?.over1;
      const iOver1 = hits.findIndex((h) => h.over1 !== over1From);
      const iRattle1 = hits.findIndex((h) => h.track === 0 && h.step === 1 && h.rat === 0);
      const track2 = hits.filter((h) => h.track === 1);
      const sw = {
        frames: hits.length,
        over1From,
        iOver1,
        over1At: iOver1 >= 0 ? hits.slice(Math.max(0, iOver1 - 2), iOver1 + 2) : null,
        iRattle1,
        rattle1At: iRattle1 >= 0 ? hits.slice(Math.max(0, iRattle1 - 2), iRattle1 + 2) : null,
        over2Values: [...new Set(hits.map((h) => h.over2))],
        track2Rats: [...new Set(track2.map((h) => h.rat))],
        track2Steps: track2.filter((h) => h.step).length,
        consecutive: hits.every((h, i) => !i || h.sent === hits[i - 1]!.sent + 1),
      };
      report.switch = sw;
      save();
      expect(hits.length, 'a frame each block over the window').toBeGreaterThan(3000);
      expect(iOver1, "stock: track 1's OVER changed in a frame of the window").toBeGreaterThan(0);
      expect(iRattle1, "RATTLE: track 1's step to A02 in the same frame").toBe(iOver1);
      expect(sw.over2Values, "stock: track 2's OVER stayed").toEqual([hits[0]!.over2]);
      expect(sw.track2Rats, "RATTLE: track 2's updates stayed A01's (the refresh)").toEqual([a01.t2.rat]);
      expect(sw.track2Steps, 'without a step').toBe(0);

      // ---- the DSP's state lost: records, state and the receiver's last updates zeroed; the refresh brings every track back
      const recordsBefore = await Promise.all([0, 1].map(record));
      const writes: [number, number][] = [];
      for (let i = 0; i < 256; i++) writes.push([rec + 4 * i, 0]);
      for (let i = 0; i < 512; i++) writes.push([planSymbol(image.plan, '_rt_state') + 4 * i, 0]);
      for (let i = 0; i < 32; i++) writes.push([planSymbol(image.plan, '_rt_last') + 4 * i, 0]);
      // read while the emulator stands: the refresh brings a track back within 16 blocks of running again
      let wiped: Awaited<ReturnType<typeof record>>[] = [];
      await call('run.mode', { mode: 'paused' });
      try {
        await rpc(session, 'dsp.patch', { text: `BASE ${'0'.repeat(64)}\n${writes.map(([a, v]) => `DM ${a.toString(16)} ${hex8(v)}`).join('\n')}\n` });
        wiped = await Promise.all([0, 1].map(record));
      } finally {
        await call('run.mode', { mode: 'free' });
      }
      await waitEmulated(session, 100); // 16 blocks is 11 ms
      const recovered = await Promise.all([0, 1].map(record));
      report.reset = { recordsBefore, wiped, recovered };
      save();
      expect(wiped.map((r) => r.version), 'absent after the wipe').toEqual([0, 0]);
      expect(recovered, 'the refresh brought both back').toEqual(recordsBefore);

      // ---- the stats rows, idle and while turns send updates (stats on as the runtime turns them on, the rows cleared)
      const stctl = planSymbol(image.plan, '_dl_stctl');
      const stats = planSymbol(image.plan, '_dk_stats');
      const rows = async () => {
        await call('run.mode', { mode: 'paused' });
        try {
          const w = await dspWords(session, stats + 16 + 24 * ROWS, 12);
          return { pre: w.slice(0, 6).map((x) => x!), post: w.slice(6, 12).map((x) => x!), counters: await counters() };
        } finally {
          await call('run.mode', { mode: 'free' });
        }
      };
      const clear: [number, number][] = Array.from({ length: 24 }, (_, i) => [stats + 16 + 24 * ROWS + 4 * i, 0]);
      await dspPatch([...clear, [stctl, 1]]);
      const idle0 = await rows();
      await waitEmulated(session, 500);
      const idle1 = await rows();
      await selectTrack(2);
      await fxPage(true);
      for (let i = 0; i < 12; i++) await turn(8, i % 2 ? 6 : -6);
      const busy1 = await rows();
      await dspPatch([[stctl, 0]]);
      const per = (a: typeof idle0, b: typeof idle0) => {
        const calls = b.pre[0]! - a.pre[0]!;
        return {
          blocks: calls,
          preCyclesPerCall: (b.pre[1]! - a.pre[1]!) / calls,
          postCyclesPerCall: (b.post[1]! - a.post[1]!) / calls,
          kept: b.counters.kept - a.counters.kept,
          repeated: b.counters.repeated - a.counters.repeated,
          refused: b.counters.refused - a.counters.refused,
          sent: b.counters.sent - a.counters.sent,
        };
      };
      const idle = per(idle0, idle1);
      const busy = per(idle1, busy1);
      report.stats = { idle, busy, perUpdatePre: (busy.preCyclesPerCall * busy.blocks - idle.preCyclesPerCall * busy.blocks) / Math.max(busy.kept, 1) };
      save();
      expect(idle.kept, 'idle: the refresh repeats, nothing is cooked').toBe(0);
      expect(idle.refused, 'and nothing is refused').toBe(0);
      expect(Math.abs(idle.repeated - idle.blocks), 'one update a block').toBeLessThanOrEqual(2);
      expect(busy.kept, 'turns: updates kept and cooked').toBeGreaterThan(0);
      expect(busy.refused).toBe(0);
      expect(t1Rat).toBeGreaterThan(0);
      await session.expectNoFault('RATTLE step 4e');
    } finally {
      save();
    }
  });
});
