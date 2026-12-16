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
import { selectDt2 } from '@digi/regression/runtime/panel-project.ts';
import { readFloatWav } from '@digi/regression/runtime/pcm-files.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { trackType } from '@digi/regression/runtime/project-slot.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { sessionRt } from '@digi/regression/runtime/session-rt.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { LANE_INDEX, lockDecode, type Locks } from './lock-codes.ts';
import { driveCurve, w2f } from './record.ts';

// RATTLE's controls in the Track FX key's view (docs/plans/rattle-track-fx.md, step 3) on the emulated DTII: RAT on cell H of the
// Track FX extension page with no send effect (the page is the fx service's; services/fx.dks is on the card, which the image asks the
// boot for itself), its click to the RATTLE detail view, the edits that reach the DSP and break a playing track up, the view following a
// track change and closing on a MIDI track, NO back to the page, and a trig-held turn that records a RAT lock (step 4f) and no MIDI.
// The screenshots are in out/rattle-ui/ (results: out/rattle-ui/rattle-ui.json). Track 1 of the live card is a 220 Hz sine.

/** the encoders of the detail view's cells (A DRIVE, D CAB, F ROUT, H RAT) */
const ENC = { DRIVE: 1, CAB: 4, ROUT: 6, RAT: 8 } as const;
/** rattle_ui_debug (src/cf/ui.c) */
const DBG = { DRAWS: 0, TURNS: 1, KEYS: 2, OPENED: 3, CLOSED: 4, EDITS: 5, PAGE: 6, TRACK: 7 } as const;
const EXTENSION_PAGE = 36;
const RATE = 48_000;
/** A pixel of the decoded OLED frame (the layout of workbench-core's oled-frame.ts, which oledPng reads). */
const oledPixel = (frame: Uint8Array, x: number, y: number) => ((frame[7 - (y >> 3) + 8 * x]! >> (y & 7)) & 1) === 1;

function rattleCard<T extends { firmware: string }>(options: T) {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, 'rattle-ui-card-'));
  beforeAll(async () => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await seedServices(seed, 'dt2', ['fx']);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith('rattle-ui-card-'))
      throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  return { ...options, cardImage: () => seededCard('dt2', options.firmware, seed) };
}

const tone = (pcm: Float32Array, frequency: number) => {
  const n = pcm.length / 2;
  let re = 0;
  let im = 0;
  for (let i = 0; i < n; i++) {
    const x = pcm[2 * i]! * (1 - Math.cos((2 * Math.PI * i) / (n - 1))) * 0.5;
    re += x * Math.cos((2 * Math.PI * frequency * i) / RATE);
    im += x * Math.sin((2 * Math.PI * frequency * i) / RATE);
  }
  return Math.hypot(re, im) / n;
};

describeOn('dt2', 'core/rattle Track FX controls', () => {
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...rattleCard(options), dsp: 'sharc', restart: false });
  test('RAT on the Track FX extension page and the RATTLE detail view', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    const out = path.join(repoRoot(), 'out', 'rattle-ui');
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'rattle-ui.json'), `${JSON.stringify(report, null, 2)}\n`);
    try {
      const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
        modules: ['core/rattle', 'core/health'],
      });
      await session.client.firmwareLoad({
        syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto',
        force: true, auto_no: true, card: session.cardPath,
      });
      await session.client.call('run.mode', { mode: 'free' });
      await expectRuntimeUi(session, image.plan, session.runDir);
      const { edge, tap, turn } = acknowledgedPanel(session);
      await tap('NO');
      const sym = await loadedServiceSymbols(session, image.plan, ['fx']);
      const mem = memory(session);
      const frame = async () => {
        const f = await session.client.framebufferGet({ hash: true, data: true });
        return Buffer.from(f.data_b64!, 'base64');
      };
      const shot = async (name: string) => {
        await waitEmulated(session, 150);
        const bytes = await frame();
        fs.writeFileSync(path.join(out, `${name}.png`), oledPng(new Uint8Array(bytes), 4));
        return bytes;
      };
      /** the page body, rows 11 to 63 (the header shows the title or the pattern's name, depending on the moment) */
      const body = (bytes: Buffer) => {
        const rows: number[] = [];
        for (let y = 11; y < 64; y++) for (let x = 0; x < 128; x++) rows.push(oledPixel(bytes, x, y) ? 1 : 0);
        return rows.join('');
      };
      const debug = async () => mem.words(sym('rattle_ui_debug'), 8);
      const settingsAddr = sym('rattle_settings');
      /** RattleSettings of a track: drive tone sag cab out rout rat flags pattern */
      const settings = async (track: number) => {
        const [a, b, c] = await mem.words(settingsAddr + 12 * track, 3);
        const out8 = (b! >>> 24) & 0xff;
        return {
          drive: a! >>> 24, tone: (a! >>> 16) & 0xff, sag: (a! >>> 8) & 0xff, cab: a! & 0xff,
          out: out8 > 127 ? out8 - 256 : out8, rout: (b! >>> 16) & 0xff, rat: (b! >>> 8) & 0xff, flags: b! & 0xff, pattern: c! >>> 24,
        };
      };
      type Field = keyof Awaited<ReturnType<typeof settings>>;
      /** Turn an encoder until a value reaches `want` (the stock encoder filter: a lead-in after idle, then faster with fast turns). */
      const turnTo = async (encoder: number, track: number, field: Field, want: number) => {
        for (let i = 0; i < 80; i++) {
          const got = (await settings(track))[field];
          if (got === want) return;
          const distance = Math.abs(want - got);
          await turn(encoder, (want > got ? 1 : -1) * (distance > 12 ? 30 : distance > 4 ? 8 : 2));
        }
        throw new Error(`encoder ${encoder}: ${field} did not reach ${want} (${(await settings(track))[field]})`);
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
      const rec = sym('_rt_rec');
      const render = async (label: string) => {
        await waitEmulated(session, 1300);
        const file = path.join(session.runDir, `rattle-ui-${label}.wav`);
        await edge('TRIG 1', true);
        try {
          await waitEmulated(session, 50);
          await session.client.call('pcm.tap', { action: 'capture', path: file });
          try {
            await waitEmulated(session, 200);
          } finally {
            await session.client.call('pcm.tap', { action: 'capture_stop' });
          }
        } finally {
          await edge('TRIG 1', false);
        }
        const pcm = readFloatWav(file);
        return { third: tone(pcm, 660) / tone(pcm, 220), finite: pcm.every(Number.isFinite) };
      };

      // ---- the seam: the fx service found core/rattle's table, wrote the page's code and offers the page without a send effect
      report.table = await mem.words(sym('rattle_fx'), 4);
      report.sendCount = await mem.cf(sym('DKRT_FXP_SEND_COUNT'));
      report.fxsRattle = await mem.cf(sym('DKRT_FXS_RATTLE'));
      save();
      expect(report.table, 'rattle_fx: "RTF1", version 1, cell H, the extension page').toEqual([0x52544631, 1, 7, EXTENSION_PAGE]);
      expect(report.sendCount, 'the FX key offers its second page').toBe(2);
      expect(report.fxsRattle).not.toBe(0);

      await selectTrack(1);
      const dry = await render('dry');
      report.dry = dry;

      // ---- the cell alone: the Track FX page, then its extension page with RAT on H and no send cell
      await tap('FX');
      await shot('00-track-fx-page1');
      await tap('FX');
      await waitEmulated(session, 3500);
      const page = await shot('01-track-fx-page2-rat');
      let d = await debug();
      expect(d[DBG.PAGE], 'the view shows the extension page').toBe(EXTENSION_PAGE);
      expect(d[DBG.DRAWS], 'the cell is drawn').toBeGreaterThan(0);
      expect((await settings(0)).rat).toBe(0);

      // ---- RAT turns: the value, the header as the stock "Name=value", the record the DSP cooked from the frame update (step 4e)
      await turnTo(ENC.RAT, 0, 'rat', 100);
      await shot('02-rat-turned');
      const s0 = await settings(0);
      report.afterRat = s0;
      expect(s0.flags, 'RATTLE_ON').toBe(1);
      expect([s0.drive, s0.tone, s0.sag, s0.cab, s0.out, s0.rout], 'the initial values').toEqual([40, 64, 20, 1, 0, 0]);
      await waitEmulated(session, 150);
      const cooked = await dspWords(session, rec, 10);
      report.cookedRat = cooked.map((w) => w!.toString(16));
      expect(cooked[0]! >>> 24, 'a version 1 record').toBe(1);
      expect(w2f(cooked[2]!), 'mix = RAT / 127').toBeCloseTo(100 / 127, 5);
      expect(cooked[8], 'track 1').toBe(0);

      // ---- the click: H pressed and released with no turn opens the detail view
      await waitEmulated(session, 3500);
      const before = await debug();
      await tap('PUSH H');
      const detail = await shot('03-detail-view');
      d = await debug();
      expect(d[DBG.OPENED], 'a click opens the detail view').toBe(before[DBG.OPENED]! + 1);
      expect(body(detail)).not.toBe(body(page));
      // the choices: CAB OPEN, BOX, RADIO and ROUT POST (PRE is the initial value, in 03)
      await turnTo(ENC.CAB, 0, 'cab', 0);
      await waitEmulated(session, 3500);
      await shot('04-detail-cab-open');
      await turnTo(ENC.CAB, 0, 'cab', 1);
      await waitEmulated(session, 3500);
      await shot('05-detail-cab-box');
      await turnTo(ENC.CAB, 0, 'cab', 2);
      await waitEmulated(session, 3500);
      await shot('06-detail-cab-radio');
      await turnTo(ENC.ROUT, 0, 'rout', 1);
      await waitEmulated(session, 3500);
      await shot('07-detail-rout-post');
      await turnTo(ENC.ROUT, 0, 'rout', 0);
      await turnTo(ENC.CAB, 0, 'cab', 1);
      // DRIVE and RAT up: edits apply as the encoders turn
      await turnTo(ENC.DRIVE, 0, 'drive', 110);
      await turnTo(ENC.RAT, 0, 'rat', 127);
      await shot('08-detail-drive-rat');
      const wetSettings = await settings(0);
      report.wetSettings = wetSettings;
      await waitEmulated(session, 150);
      const wetRec = await dspWords(session, rec, 10);
      report.cookedWet = wetRec.map((w) => w!.toString(16));
      expect(wetRec[1], 'PRE, BOX').toBe(2);
      expect(w2f(wetRec[2]!), 'RAT 127 is the full mix').toBeCloseTo(1, 6);
      expect(Math.abs(w2f(wetRec[3]!) / driveCurve(110).drive - 1), 'DRIVE 110').toBeLessThan(3e-4);
      // the playing track breaks up
      const wet = await render('wet');
      report.wet = wet;
      save();
      expect(wet.finite).toBe(true);
      expect(wet.third, 'the breakup adds a third harmonic').toBeGreaterThan(10 * dry.third);

      // ---- a track change: the view follows with the other track's values; a turn there is that track's only
      await selectTrack(2);
      await waitEmulated(session, 3500);
      await shot('09-detail-track-2');
      d = await debug();
      expect(d[DBG.TRACK], 'the view is on track 2').toBe(1);
      expect(d[DBG.CLOSED], 'and stays open').toBe(before[DBG.CLOSED]);
      await turnTo(ENC.RAT, 1, 'rat', 20);
      expect((await settings(1)).rat).toBe(20);
      expect(await settings(0), 'track 1 keeps its values').toEqual(wetSettings);
      await selectTrack(1);
      await waitEmulated(session, 3500);
      await shot('10-detail-track-1-again');
      expect((await debug())[DBG.TRACK]).toBe(0);

      // ---- NO: back to the same page and track
      await tap('NO');
      await waitEmulated(session, 3500);
      const back = await shot('11-after-no');
      d = await debug();
      expect(d[DBG.CLOSED], 'NO closes the view').toBe(before[DBG.CLOSED]! + 1);
      expect([d[DBG.PAGE], d[DBG.TRACK]], 'the extension page of track 1').toEqual([EXTENSION_PAGE, 0]);
      // a second click and NO give the page back as it was
      await tap('PUSH H');
      await tap('NO');
      await waitEmulated(session, 3500);
      expect(body(await shot('12-after-second-no')), 'the same page').toBe(body(back));

      // ---- a track that cannot take RATTLE: the detail view closes; the cell is not drawn there
      const types: number[] = [];
      for (let t = 1; t <= 16; t++) types.push(await trackType(session, t));
      report.trackTypes = types;
      let midi = types.indexOf(5) + 1;
      if (!midi) {
        midi = 16;
        await selectTrack(midi);
        await selectDt2(sessionRt(session), midi, 5, 6);
        await selectTrack(1);
        await tap('FX');
        await waitEmulated(session, 300);
        if ((await debug())[DBG.PAGE] !== EXTENSION_PAGE) await tap('FX');
        await waitEmulated(session, 300);
      }
      report.midiTrack = midi;
      await tap('PUSH H');
      const open = await debug();
      expect(open[DBG.OPENED]).toBeGreaterThan(d[DBG.OPENED]!);
      await selectTrack(midi);
      await waitEmulated(session, 1000);
      await shot('13-midi-track');
      const closedOnMidi = await debug();
      report.midiDebug = closedOnMidi;
      expect(closedOnMidi[DBG.CLOSED], 'the view closes on a MIDI track').toBe(open[DBG.CLOSED]! + 1);
      save();

      // ---- a trig-held turn (step 4f): grid recording, a trig on step 1 of track 1, held while turning. A stock knob records a lock (the
      // control); RAT records its lock on the step (lane 0 holds a RATTLE code), leaves the Sound's amount, sends no MIDI, and the trig
      // stays (the step is marked edited).
      await selectTrack(1);
      const pattern = await mem.cf(0x4316501c);
      const lanes = pattern + 0x17e50;
      const lockCount = async (step = 0) => ((await mem.cf(lanes + 0x5510 + (step & ~3))) >>> (8 * (3 - (step & 3)))) & 0xff; // track 0
      const byteAt = async (a: number) => ((await mem.cf(a & ~3)) >>> (8 * (3 - (a & 3)))) & 0xff;
      /** RATTLE's locks of track 1's step `step` (0-based): its lanes 0, 69 and 70 decoded */
      const ratLocks = async (step = 0) => {
        const all: Locks = {};
        for (const [k, index] of LANE_INDEX.entries()) {
          const lane = await byteAt(lanes + 0x50a0 + index);
          if (lane === 0xff) continue;
          const v = ((await byteAt(lanes + lane * 0x102 + 2 + 2 * step)) << 8) | (await byteAt(lanes + lane * 0x102 + 3 + 2 * step));
          Object.assign(all, lockDecode(k, (v << 16) >> 16) ?? {});
        }
        return all;
      };
      await tap('FX');
      await waitEmulated(session, 300);
      if ((await debug())[DBG.PAGE] === EXTENSION_PAGE) await tap('FX');
      await waitEmulated(session, 300);
      await tap('RECORD');
      await tap('TRIG 1');
      expect(await lockCount(), 'a trig without locks').toBe(0);
      await session.client.call('midi.out', {});
      await edge('TRIG 1', true);
      let stockMidi: string;
      try {
        await waitEmulated(session, 100);
        for (let i = 0; i < 4; i++) await turn(2, 30); // OVER, a stock knob
        stockMidi = (await session.client.call<{ hex: string }>('midi.out', {})).hex;
      } finally {
        await edge('TRIG 1', false);
      }
      await waitEmulated(session, 300);
      const stockLocks = await lockCount();
      report.stockLock = { count: stockLocks, midi: stockMidi };
      expect(stockLocks, 'the control: a held stock knob records a lock').toBe(1);
      await tap('FX');
      await waitEmulated(session, 300);
      expect((await debug())[DBG.PAGE]).toBe(EXTENSION_PAGE);
      const ratBefore = (await settings(0)).rat;
      await session.client.call('midi.out', {});
      await edge('TRIG 1', true);
      let ratMidi: string;
      try {
        await waitEmulated(session, 100);
        for (let i = 0; i < 4; i++) await turn(ENC.RAT, -30);
        ratMidi = (await session.client.call<{ hex: string }>('midi.out', {})).hex;
        await shot('14-trig-held-rat');
      } finally {
        await edge('TRIG 1', false);
      }
      await waitEmulated(session, 300);
      const held = { ratBefore, ratAfter: (await settings(0)).rat, locks: await lockCount(), lock: await ratLocks(), midi: ratMidi };
      report.trigHeld = held;
      await tap('RECORD');
      save();
      expect(held.ratAfter, 'the held turn leaves the amount').toBe(ratBefore);
      expect(held.locks, 'and records a lock beside the stock one').toBe(2);
      expect(held.lock.rat, 'RAT locked below the amount').toBeLessThan(ratBefore);
      expect(held.midi.replace(/\s/g, '').match(/(..)/g)?.filter((b) => parseInt(b, 16) < 0xf8) ?? [], 'no MIDI').toEqual([]);

      // ---- step 4g: what a held trig shows. Unheld, H shows the Sound's RAT; with step 1 held it shows the lock's value with its value
      // box inverted (rattle_ui_debug[8]: the cells drawn locked), and the header the lock's value while H's focus runs
      const soundOf = async () => {
        const [a, b] = await mem.words(sym('rattle_store'), 2); // kit 0, track 1
        return { drive: a! >>> 24, tone: (a! >>> 16) & 0xff, rat: (b! >>> 8) & 0xff, set: b! & 0xff };
      };
      await tap('RECORD'); // grid recording again: a TRIG key held is a held trig
      await waitEmulated(session, 3500);
      const unheld = await shot('15-unheld');
      const lockedOf = async () => (await mem.words(sym('rattle_ui_debug'), 10))[8]!;
      await edge('TRIG 1', true);
      let heldFrame: Buffer;
      let heldLocked: number;
      try {
        await waitEmulated(session, 500);
        heldFrame = await shot('16-held-lock-shown');
        heldLocked = await lockedOf();
      } finally {
        await edge('TRIG 1', false);
      }
      await waitEmulated(session, 500);
      const releasedLocked = await lockedOf();
      // the detail view with step 1 held: DRIVE locked too, both drawn locked
      await tap('PUSH H');
      await waitEmulated(session, 300);
      await edge('TRIG 1', true);
      let detailLocked: number;
      try {
        await waitEmulated(session, 100);
        for (let i = 0; i < 3; i++) await turn(ENC.DRIVE, -20);
        await waitEmulated(session, 500);
        await shot('17-detail-held-drive-rat');
        detailLocked = await lockedOf();
      } finally {
        await edge('TRIG 1', false);
      }
      const bothLocked = await ratLocks();
      // an encoder released with the trig held, not turned: its lock goes (DRIVE), RAT's stays
      await edge('TRIG 1', true);
      try {
        await waitEmulated(session, 100);
        await tap('PUSH A');
      } finally {
        await edge('TRIG 1', false);
      }
      await waitEmulated(session, 300);
      const afterRelease = await ratLocks();
      report.views = { heldLocked, releasedLocked, detailLocked, bothLocked, afterRelease };
      save();
      expect(heldLocked & (1 << 7), "H drawn locked while step 1 is held").not.toBe(0);
      expect(releasedLocked, 'nothing drawn locked once it is released').toBe(0);
      expect(body(heldFrame), 'the held frame differs').not.toBe(body(unheld));
      expect(detailLocked & 0x81, 'DRIVE and RAT drawn locked in the detail view').toBe(0x81);
      expect(bothLocked.drive, "DRIVE locked below the Sound's").toBeLessThan(wetSettings.drive);
      expect(afterRelease, "the release cleared DRIVE's lock and kept RAT's").toEqual({ rat: held.lock.rat });

      // ---- with trigs held the page key's RECORD, STOP and PLAY are the stock's trig copy, paste and clear: RATTLE's lanes go with the
      // trig's other locks, and the Sound and RATTLE's page operations stay
      const opsBefore = await mem.words(sym('rattle_page_ops'), 4);
      const soundBefore = await soundOf();
      const heldWith = async (keys: string[], key: string) => {
        for (const k of keys) await edge(k, true);
        try {
          await waitEmulated(session, 100);
          await tap(key);
        } finally {
          for (const k of [...keys].reverse()) await edge(k, false);
        }
        await waitEmulated(session, 400);
      };
      await heldWith(['TRIG 1', 'FX'], 'RECORD');
      await heldWith(['TRIG 3', 'FX'], 'STOP');
      await shot('18-trig-paste');
      const pasted = await ratLocks(2);
      await heldWith(['TRIG 3', 'FX'], 'PLAY');
      const cleared = await ratLocks(2);
      await tap('RECORD');
      const trigOps = { pasted, cleared, ops: await mem.words(sym('rattle_page_ops'), 4), opsBefore, sound: await soundOf(), soundBefore };
      report.trigOps = trigOps;
      save();
      expect(pasted, "the paste gave step 3 step 1's RAT lock").toEqual({ rat: held.lock.rat });
      expect(cleared, 'the clear took it').toEqual({});
      expect(trigOps.ops, "RATTLE's page operations did not run").toEqual(opsBefore);
      expect(trigOps.sound, 'the Sound stayed').toEqual(soundBefore);

      // ---- the page reload (FX + NO) from Temp. A project save (FUNC + SETTINGS, YES) puts the Sound into Temp; in the detail view DRIVE
      // and TONE turned, then FX + NO gives all seven back; on the extension page DRIVE and RAT turned, FX + NO gives RAT back alone
      await edge('FUNC', true);
      try {
        await waitEmulated(session, 100);
        await tap('SETTINGS');
      } finally {
        await edge('FUNC', false);
      }
      await waitEmulated(session, 300);
      await tap('YES');
      await waitEmulated(session, 4000);
      const savedSound = await soundOf();
      expect((await debug())[DBG.PAGE], 'still the extension page').toBe(EXTENSION_PAGE);
      await turnTo(ENC.DRIVE, 0, 'drive', 90);
      await turnTo(2, 0, 'tone', 20);
      const turnedDetail = await soundOf();
      const reloads = (await mem.words(sym('rattle_ui_debug'), 10))[9]!;
      await heldWith(['FX'], 'NO');
      await shot('19-detail-page-reload');
      const reloadedDetail = await soundOf();
      await tap('NO');
      await waitEmulated(session, 300);
      await tap('PUSH H');
      await waitEmulated(session, 300);
      await turnTo(ENC.DRIVE, 0, 'drive', 70);
      await tap('NO');
      await waitEmulated(session, 300);
      await turnTo(ENC.RAT, 0, 'rat', 5);
      const turnedPage = await soundOf();
      await heldWith(['FX'], 'NO');
      await shot('20-page-reload');
      const reloadedPage = await soundOf();
      report.pageReload = { savedSound, turnedDetail, reloadedDetail, turnedPage, reloadedPage, reloads: (await mem.words(sym('rattle_ui_debug'), 10))[9]! - reloads };
      save();
      expect([turnedDetail.drive, turnedDetail.tone], 'the detail view turned DRIVE and TONE').toEqual([90, 20]);
      expect(reloadedDetail, 'FX + NO in the detail view: all seven from Temp').toEqual(savedSound);
      expect([turnedPage.drive, turnedPage.rat], 'DRIVE and RAT turned').toEqual([70, 5]);
      expect(reloadedPage, 'FX + NO on the extension page: RAT from Temp, DRIVE as turned').toEqual({ ...savedSound, drive: 70 });
      await session.expectNoFault('RATTLE views');
    } finally {
      save();
    }
  });
});
