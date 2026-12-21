import fs from 'node:fs';
import path from 'node:path';
import { repoRoot } from '@digi/test-support';
import type { Session } from '@digi/test-support/device/session';
import { afterAll, beforeAll, expect, test, vi } from 'vitest';
import { seedModules, seedServices } from '@digi/regression/runtime/card-seed.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { rpc, word } from '@digi/regression/runtime/guest-access.ts';
import { waitInstrumentReady } from '@digi/regression/runtime/instrument-ready.ts';
import { instrumentSymbols } from '@digi/regression/runtime/instrument-symbols.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { loadedServiceSymbols } from '@digi/regression/runtime/loaded-service-symbols.ts';
import { moduleArtifact } from '@digi/regression/runtime/module-artifact.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { readFloatWav } from '@digi/regression/runtime/pcm-files.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { TRACK_OBJ_WORD } from '@digi/regression/runtime/project-slot.ts';
import { liveProtocol } from '@digi/regression/runtime/protocol.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol, type RuntimePlan } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';

// RATTLE step 1b (docs/plans/rattle-track-fx.md, finding 380): the insert sites of test/rattle-probe for what step 1a did not cover, the
// filter machines, the sample machines, a stereo sample, the track keyboard's chord copies, hidden voices and helper tracks, and CANOPY.
// The core check is that of rattle-sites.device.test.ts: a gain of 0.5 on track 1's two voice blocks at PRE, then at POST, gives half the
// level (captures are separate notes; equal settings agree within about 0.2 %), and silencing every other block leaves it whole. The
// measurements go to out/rattle-matrix.json. The track keyboard and CANOPY describes need a packed services/track-keyboard.dks that
// the branch's image loads (dist/modules/dt2; finding 380).

const ON = 0;
const GAINS = 16;
const BIASES = 272;
const WORDS = 100;
const TOLERANCE = 0.01;
const NOTE_ONSET = 0.01; // a note starts at the first sample above this part of its capture's peak
const NOTE_MARGIN_MS = 150; // captured beyond the note's window after the key is acknowledged, so the window always fits
const AUDIO_RATE = 48_000;
const WINDOW = 4096;
const FILTER_S_TABLE = 0x2567a0; // dsp.filter.value.s_table: word t is the dispatch value S of filter type t (finding 148)
const MACHINES = { oneshot: 0, werp: 1, stretch: 2, repitch: 3, grid: 4, slice: 6 } as const; // the DT2 machine type byte (finding 04)
const FILTERS = { multimode: 0, lowpass4: 1, equalizer: 2, combMinus: 3, legacy: 4, combPlus: 5 } as const; // filter type byte (finding 148)
// The type of each row of MACHINE SEL, read from its OLED: SRC ONESHOT WERP STRETCH REPITCH SLICE GRID; FLTR MULTI-MODE LOWPASS 4
// LEGACY LP/HP COMB- COMB+ EQUALIZER (the list builder's {0, 1, 4, 3, 5, 2}, finding 148).
const MACHINE_LIST = [0, 1, 2, 3, 6, 4];
const FILTER_LIST = [0, 1, 4, 3, 5, 2];

type Site = 'pre' | 'post';
interface Setting {
  gains?: Record<number, number>;
  biases?: Record<number, number>;
}

const floatWord = (value: number) => new Uint32Array(new Float32Array([value]).buffer)[0]!;
const hex8 = (value: number) => (value >>> 0).toString(16).padStart(8, '0');
const track1 = (value: number): Record<number, number> => ({ 0: value, 1: value });
/** `value` for each of `blocks`. */
const lanes = (blocks: number[], value: number): Record<number, number> => Object.fromEntries(blocks.map((block) => [block, value]));
/** `value` for every voice block except `keep`. */
const allBut = (keep: number[], value: number) => lanes(Array.from({ length: 32 }, (_, v) => v).filter((v) => !keep.includes(v)), value);
const rms =(pcm: Float32Array, channel: 0 | 1) => {
  let sum = 0;
  for (let i = channel; i < pcm.length; i += 2) sum += pcm[i]! * pcm[i]!;
  return Math.sqrt(sum / (pcm.length / 2));
};
const mean = (pcm: Float32Array, channel: 0 | 1) => {
  let sum = 0;
  for (let i = channel; i < pcm.length; i += 2) sum += pcm[i]!;
  return sum / (pcm.length / 2);
};
/** The gain of `test` against `unit` (channel 0) after aligning them, and their normalized correlation there: separate notes are
 * mostly the same signal shifted in time, so the lag of the best correlation within 20 ms is found and the least-squares gain taken
 * over the overlap. A correlation below 1 means a note that is not a shifted copy. */
function alignedGain(test: Float32Array, unit: Float32Array): { gain: number; correlation: number } {
  const a = (pcm: Float32Array) => Float64Array.from({ length: pcm.length >> 1 }, (_, i) => pcm[2 * i]!);
  const [t, u] = [a(test), a(unit)];
  const span = Math.min(t.length, u.length) - 2 * 960;
  let best = { lag: 0, score: -Infinity };
  for (let lag = -960; lag <= 960; lag++) {
    let dot = 0;
    let norm = 0;
    for (let i = 960; i < 960 + span; i++) {
      const x = u[i - lag]!;
      dot += t[i]! * x;
      norm += x * x;
    }
    const score = norm > 0 && dot > 0 ? (dot * dot) / norm : 0; // a lag half a period off correlates as strongly, inverted
    if (score > best.score) best = { lag, score };
  }
  let dot = 0;
  let norm = 0;
  let own = 0;
  for (let i = 960; i < 960 + span; i++) {
    const x = u[i - best.lag]!;
    dot += t[i]! * x;
    norm += x * x;
    own += t[i]! * t[i]!;
  }
  return { gain: dot / norm, correlation: dot / Math.sqrt(norm * own) };
}
/** The level of one frequency in a Hann window at the middle of one channel. */
function tone(pcm: Float32Array, frequency: number, channel: 0 | 1): number {
  const offset = Math.floor((pcm.length / 2 - WINDOW) / 2);
  let real = 0;
  let imaginary = 0;
  for (let i = 0; i < WINDOW; i++) {
    const value = pcm[2 * (i + offset) + channel]! * ((1 - Math.cos((2 * Math.PI * i) / (WINDOW - 1))) / 2);
    const phase = (2 * Math.PI * frequency * i) / AUDIO_RATE;
    real += value * Math.cos(phase);
    imaginary += value * Math.sin(phase);
  }
  return Math.hypot(real, imaginary) / WINDOW;
}
/** The strongest frequency (1 Hz steps) of channel 0 between `lowest` and `highest`. */
function fundamental(pcm: Float32Array, lowest = 100, highest = 1200): number {
  let best = { frequency: 0, level: 0 };
  for (let frequency = lowest; frequency <= highest; frequency++) {
    const level = tone(pcm, frequency, 0);
    if (level > best.level) best = { frequency, level };
  }
  expect(best.level, 'the note is audible').toBeGreaterThan(0.001);
  return best.frequency;
}

const results: Record<string, unknown> = {};
const save = (key: string, value: unknown) => {
  results[key] = value;
  const file = path.join(repoRoot(), 'out', 'rattle-matrix.json');
  const old = fs.existsSync(file) ? (JSON.parse(fs.readFileSync(file, 'utf8')) as Record<string, unknown>) : {};
  fs.writeFileSync(file, `${JSON.stringify({ ...old, ...results }, null, 2)}\n`);
};

/** A card folder under out/ for one describe: made and filled before the session starts (call this before `withSession`), removed
 * after it. A describe that does not run makes none. Returns the folder's path, known once the describe runs. */
function cardSeed(prefix: string, fill: (dir: string) => Promise<void> | void): () => string {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  let seed: string | undefined;
  beforeAll(async () => {
    seed = fs.mkdtempSync(path.join(root, prefix));
    await fill(seed);
  });
  afterAll(() => {
    if (!seed) return;
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith(prefix)) throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  return () => {
    if (!seed) throw new Error(`${prefix}: the card folder is made when the describe starts`);
    return seed;
  };
}
const copySamples = (dir: string, names = ['1-sine220.wav', '2-sine880.wav', '3-noise.wav']) => {
  for (const name of names) fs.copyFileSync(path.join(liveSampleFolder('dt2')!, name), path.join(dir, name));
};

/** The probe's control blocks and the panel of one session. */
function rig(session: Session, plan: RuntimePlan) {
  const sites: Record<Site, number> = { pre: planSymbol(plan, '_rp_pre_ctl'), post: planSymbol(plan, '_rp_post_ctl') };
  const panel = acknowledgedPanel(session);
  const paused = async <T>(work: () => Promise<T>) => {
    await session.client.call('run.mode', { mode: 'paused' });
    try {
      return await work();
    } finally {
      await session.client.call('run.mode', { mode: 'free' });
    }
  };
  const patch = async (lines: string[]) => {
    if (lines.length) await rpc(session, 'dsp.patch', { text: `BASE ${'0'.repeat(64)}\n${lines.join('\n')}\n` });
  };
  /** Both sites at once, the emulator paused: a site given a setting is on with it (gain 1 and bias 0 where it names none), the other
   * is off. */
  const apply = async (settings: Partial<Record<Site, Setting>>) => {
    const lines: string[] = [];
    for (const site of ['pre', 'post'] as const) {
      const base = sites[site];
      const old = await dspWords(session, base, WORDS);
      const write = (offset: number, value: number) => {
        if (old[offset / 4] !== value) lines.push(`DM ${(base + offset).toString(16)} ${hex8(value)} was ${hex8(old[offset / 4]!)}`);
      };
      const setting = settings[site];
      write(ON, setting ? 1 : 0);
      for (let voice = 0; voice < 32; voice++) {
        write(GAINS + 4 * voice, floatWord(setting?.gains?.[voice] ?? 1));
        write(BIASES + 4 * voice, floatWord(setting?.biases?.[voice] ?? 0));
      }
    }
    await patch(lines);
  };
  const set = (settings: Partial<Record<Site, Setting>>) => paused(() => apply(settings));
  /** Press `keys` in order (40 ms apart), capture `ms` of the output 60 ms after the last, release them. `during` runs right before
   * the capture, the keys held. */
  const render = async (label: string, keys: string[] = ['TRIG 1'], ms = 200, during?: () => Promise<void>) => {
    await waitEmulated(session, 1300); // the sample of the last note (one second) has ended
    const file = path.join(session.runDir, `matrix-${label}.wav`);
    const down: string[] = [];
    try {
      for (const key of keys) {
        await panel.edge(key, true);
        down.push(key);
        await waitEmulated(session, 40);
      }
      await waitEmulated(session, 20);
      await during?.();
      await session.client.call('pcm.tap', { action: 'capture', path: file });
      try {
        await waitEmulated(session, ms);
      } finally {
        await session.client.call('pcm.tap', { action: 'capture_stop' });
      }
    } finally {
      for (const key of down.toReversed()) await panel.edge(key, false);
    }
    return readFloatWav(file);
  };
  /** One note of TRIG 1 from its start: `ms` of the output from `skip` ms after the note's first sample, and where the note started in
   * the capture (`start`, ms). The capture starts before the key goes down: an acknowledged edge returns after host-timed polls while
   * the emulator runs on, so a capture started after it begins at a place in the note that the host decides, and such captures of
   * WERP, STRETCH and GRID often did not align with the unit note's (finding 380). The note starts about 4 ms into the capture. Where
   * the output is not silent at the capture's start (the later notes of STRETCH and REPITCH) `start` is 0 and the window is those
   * 4 ms early, which alignedGain's 20 ms cover. */
  const renderNote = async (label: string, ms = 200, skip = 60) => {
    await waitEmulated(session, 1300); // the sample of the last note (one second) has ended
    const file = path.join(session.runDir, `matrix-${label}.wav`);
    let down = false;
    await session.client.call('pcm.tap', { action: 'capture', path: file });
    try {
      try {
        await panel.edge('TRIG 1', true);
        down = true;
        await waitEmulated(session, skip + ms + NOTE_MARGIN_MS);
      } finally {
        await session.client.call('pcm.tap', { action: 'capture_stop' });
      }
    } finally {
      if (down) await panel.edge('TRIG 1', false);
    }
    const pcm = readFloatWav(file);
    const frames = pcm.length >> 1;
    let peak = 0;
    for (let i = 0; i < frames; i++) peak = Math.max(peak, Math.abs(pcm[2 * i]!));
    expect(peak, `${label}: the note is audible`).toBeGreaterThan(0.001);
    let first = 0;
    while (Math.abs(pcm[2 * first]!) <= NOTE_ONSET * peak) first++;
    const from = first + (skip * AUDIO_RATE) / 1000;
    const to = from + (ms * AUDIO_RATE) / 1000;
    expect(to, `${label}: the capture (${frames} frames, the note from ${first}) holds the note's window`).toBeLessThanOrEqual(frames);
    return { pcm: pcm.slice(2 * from, 2 * to), start: (first * 1000) / AUDIO_RATE };
  };
  const selectTrack1 = async () => {
    await panel.edge('TRK', true);
    try {
      await panel.tap('TRIG 1');
    } finally {
      await panel.edge('TRK', false);
    }
  };
  /** While track 1 sounds, a bias of 1 goes on at `site`: the mean of the first 5 ms after the step against the 20 ms before it. */
  const step = async (label: string, site: Site) => {
    await set({});
    await waitEmulated(session, 1300);
    const before = path.join(session.runDir, `step-${label}-before.wav`);
    const after = path.join(session.runDir, `step-${label}-after.wav`);
    await panel.edge('TRIG 1', true);
    try {
      await waitEmulated(session, 200);
      await session.client.call('pcm.tap', { action: 'capture', path: before });
      try {
        await waitEmulated(session, 20);
      } finally {
        await session.client.call('pcm.tap', { action: 'capture_stop' });
      }
      await session.client.call('run.mode', { mode: 'paused' });
      try {
        await apply({ [site]: { biases: track1(1) } });
        await session.client.call('pcm.tap', { action: 'capture', path: after });
      } finally {
        await session.client.call('run.mode', { mode: 'free' });
      }
      try {
        await waitEmulated(session, 20);
      } finally {
        await session.client.call('pcm.tap', { action: 'capture_stop' });
      }
    } finally {
      await panel.edge('TRIG 1', false);
      await set({});
    }
    const first = readFloatWav(after).subarray(0, 2 * 240); // 5 ms, two channels
    return mean(first, 0) - mean(readFloatWav(before), 0);
  };
  return { ...panel, set, paused, patch, render, renderNote, selectTrack1, step };
}

async function boot(session: Session, modules: string[], symbols = ['DKRT_BOOT']) {
  const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, symbols, { modules });
  await session.client.firmwareLoad({
    syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto',
    force: true, auto_no: true, card: session.cardPath,
  });
  await session.client.call('run.mode', { mode: 'free' });
  await expectRuntimeUi(session, image.plan, session.runDir);
  return image.plan;
}

/** Halve track 1's blocks at PRE and at POST: the RMS ratios against the unit capture (channel 0), with the unit level, and a second
 * unit capture (`again`) for the spread of separate notes. */
async function halves(r: ReturnType<typeof rig>, label: string, keys?: string[]) {
  await r.set({});
  const unit = await r.render(`${label}-unit`, keys);
  const level = rms(unit, 0);
  await r.set({ pre: { gains: track1(0.5) } });
  const pre = rms(await r.render(`${label}-pre`, keys), 0) / level;
  await r.set({ post: { gains: track1(0.5) } });
  const post = rms(await r.render(`${label}-post`, keys), 0) / level;
  await r.set({});
  const again = rms(await r.render(`${label}-again`, keys), 0) / level;
  return { level, pre, post, again, unit };
}
const halved = (ratio: number) => Math.abs(ratio - 0.5) < TOLERANCE;

type Rig = ReturnType<typeof rig>;
type Settings = Record<string, Partial<Record<Site, Setting>>>;
type ToneRatios = Record<string, Record<string, [number, number]>>;
/** Hold `keys` once with no setting (the unit) and once under each of `settings` and `again` (none): the level of each of `tones` (Hz) on
 * both channels, as a ratio to the unit's. `during` runs while the unit's keys are held. */
async function toneMap(r: Rig, label: string, keys: string[], tones: Record<string, number>, settings: Settings, during?: () => Promise<void>) {
  const levels = (pcm: Float32Array) =>
    Object.fromEntries(Object.entries(tones).map(([name, frequency]) => [name, [tone(pcm, frequency, 0), tone(pcm, frequency, 1)]])) as Record<
      string,
      [number, number]
    >;
  await r.set({});
  const unit = levels(await r.render(`${label}-unit`, keys, 200, during));
  const ratios: ToneRatios = {};
  for (const [name, setting] of Object.entries({ ...settings, again: {} })) {
    await r.set(setting);
    const got = levels(await r.render(`${label}-${name}`, keys));
    ratios[name] = Object.fromEntries(Object.entries(got).map(([key, [l, rr]]) => [key, [l / unit[key]![0], rr / unit[key]![1]]]));
  }
  await r.set({});
  return { unit, ratios };
}
/** Every tone on both channels of `ratios[setting]` is `want` (within `tolerance`). */
const tonesAre = (ratios: ToneRatios, setting: string, want: number, only?: string[], tolerance = 0.02) =>
  Object.entries(ratios[setting]!)
    .filter(([key]) => !only || only.includes(key))
    .every(([, pair]) => pair.every((ratio) => Math.abs(ratio - want) < tolerance));

/** A booted session on the live card with track 1 selected, and the MACHINE SEL chooser. */
async function chooserRig(session: Session) {
  const plan = await boot(session, ['test/rattle-probe', 'core/health']);
  const r = rig(session, plan);
  await r.tap('NO'); // the stock FILE SYSTEM OK acknowledgement
  await r.selectTrack1();
  {
    // The machine type is byte +0xa2 of the Sound, the filter type byte +0xa3: the low half of the word at +0xa0.
    const soundByte = async (byte: 2 | 3) => ((await word(session, TRACK_OBJ_WORD)) >>> (8 * (3 - byte))) & 0xff;
    /** The highlighted row (0 to 5) of MACHINE SEL, read from the OLED, or -1 when no single row of its list is inverted. */
    const cursor = async () => {
      const { data_b64 } = await session.client.framebufferGet();
      if (!data_b64) throw new Error('MACHINE SEL framebuffer is missing');
      const frame = Buffer.from(data_b64, 'base64');
      const lit = (x: number, y: number) => ((frame[7 - (y >> 3) + 8 * x]! >> (y & 7)) & 1) === 1;
      const rows = Array.from({ length: 6 }, (_, row) => {
        let on = 0;
        for (let y = 12 + 8 * row; y <= 16 + 8 * row; y++) for (let x = 50; x <= 110; x++) if (lit(x, y)) on++;
        return on / (5 * 61);
      });
      const inverted = rows.flatMap((share, row) => (share > 0.5 ? [row] : []));
      return inverted.length === 1 ? inverted[0]! : -1;
    };
    /** MACHINE SEL (FUNC + SRC; RIGHT turns it to the FLTR list). The first FUNC + SRC after a commit can be swallowed while the
     * page shows "Loading...", so the list is opened until its cursor shows. */
    const openChooser = async (page: 'SRC' | 'FLTR') => {
      for (let attempt = 0; attempt < 3; attempt++) {
        await waitEmulated(session, 600);
        await r.edge('FUNC', true);
        try {
          await r.tap('SRC');
        } finally {
          await r.edge('FUNC', false);
        }
        await waitEmulated(session, 600);
        if ((await cursor()) < 0) continue;
        if (page === 'FLTR') {
          await r.tap('RIGHT');
          await waitEmulated(session, 300);
        }
        return;
      }
      throw new Error('MACHINE SEL does not open');
    };
    /** Move the list's cursor to `target`'s row (as the OLED shows it) and commit, until the track holds `target`. */
    const choose = async (page: 'SRC' | 'FLTR', target: number) => {
      const byte = page === 'SRC' ? 2 : 3;
      const row = (page === 'SRC' ? MACHINE_LIST : FILTER_LIST).indexOf(target);
      const tried: number[] = [];
      for (let attempt = 0; attempt < 3; attempt++) {
        await openChooser(page);
        let at = await cursor();
        for (let step = 0; at >= 0 && at !== row && step < 12; step++) {
          await r.tap(at < row ? 'DOWN' : 'UP');
          await waitEmulated(session, 100);
          at = await cursor();
        }
        tried.push(at);
        if (at !== row) {
          await r.tap('NO');
          continue;
        }
        await r.tap('YES');
        await waitEmulated(session, 800);
        if ((await soundByte(byte)) !== target) {
          await r.tap('YES'); // a confirmation, where the list asks for one
          await waitEmulated(session, 800);
        }
        if ((await soundByte(byte)) === target) return row;
      }
      throw new Error(`${page}: the track does not take ${target} (cursor rows ${JSON.stringify(tried)})`);
    };
    /** A bias of 0.25 on track 1's blocks at PRE, then at POST: the change of the output's mean against `unit`. */
    const biases = async (label: string, unit: Float32Array) => {
      const none = mean(unit, 0);
      await r.set({ pre: { biases: track1(0.25) } });
      const pre = mean(await r.render(`${label}-bias-pre`), 0) - none;
      await r.set({ post: { biases: track1(0.25) } });
      const post = mean(await r.render(`${label}-bias-post`), 0) - none;
      await r.set({});
      return { pre, post };
    };
    /** The dispatch's skip (S = 0: both filter stages jump past the filter) for Multi-Mode while `work` runs. No stock type maps
     * to it, so the S table's word of Multi-Mode is set to 0 and put back. */
    const skipped = async <T>(work: (table: number[]) => Promise<T>) => {
      const table = await dspWords(session, FILTER_S_TABLE, 6);
      const setS = (value: number, old: number) =>
        r.paused(() => r.patch([`DM ${FILTER_S_TABLE.toString(16)} ${hex8(value)} was ${hex8(old)}`]));
      await setS(0, table[0]!);
      try {
        return await work(table);
      } finally {
        await setS(table[0]!, 0);
      }
    };
    const sweep = async (encoder: number, direction: 1 | -1) => {
      for (let i = 0; i < 6; i++) await r.turn(encoder, 28 * direction);
    };
    return { session, r, choose, biases, skipped, sweep };
  }
}
type ChooserRig = Awaited<ReturnType<typeof chooserRig>>;

describeOn('dt2', 'RATTLE insert sites: filter and sample machines', () => {
  const handle = withSession({ ...liveOptions('dt2', { fresh: true }), dsp: 'sharc', restart: false });
  let ready: Promise<ChooserRig> | undefined;
  const setup = () => (ready ??= chooserRig(handle.session));

  test('every filter type keeps track 1 in blocks 0 and 1 at PRE and POST', { timeout: 1_800_000 }, async () => {
    const { r, choose, biases, skipped } = await setup();
    // Halves, and a bias of 0.25 on both blocks at PRE and at POST, with the stock base-width filter (BW.RT PRE FLTR).
    const filters: Record<string, unknown> = {};
    for (const [name, type] of Object.entries(FILTERS)) {
      const position = await choose('FLTR', type);
      const { unit, ...ratios } = await halves(r, `filter-${name}`);
      filters[name] = { type, position, ...ratios, bias: await biases(`filter-${name}`, unit) };
      save('filters', filters);
    }
    await choose('FLTR', FILTERS.multimode);
    await skipped(async (table) => {
      const { unit, ...ratios } = await halves(r, 'filter-skip');
      filters.skip = { table, ...ratios, bias: await biases('filter-skip', unit) };
      save('filters', filters);
    });
    for (const [name, value] of Object.entries(filters)) {
      const { pre, post } = value as { pre: number; post: number };
      expect(halved(post), `${name}: POST halves track 1`).toBe(true);
      expect(halved(pre), `${name}: PRE halves track 1`).toBe(true);
    }
  });

  test('every sample machine keeps track 1 in blocks 0 and 1 at PRE and POST', { timeout: 1_800_000 }, async () => {
    const { r, choose } = await setup();
    await choose('FLTR', FILTERS.multimode);
    // Each note is captured from its start (renderNote) and aligned with the unit note before its gain is taken (alignedGain). A
    // capture counts only when it correlates with the unit note (above 0.9999 after alignment), and is taken again up to five times;
    // the unit note counts when its repeat counts. Captures that started a fixed time after the key was acknowledged were not enough:
    // up to 18 of the 24 notes were taken again, and for GRID five takes did not always find one that matched the unit note.
    const machines: Record<string, { aligned: Record<string, number> }> = {};
    const expected = { pre: 0.5, post: 0.5, double: 2, again: 1 };
    const SAME = 0.9999;
    for (const [name, type] of Object.entries(MACHINES)) {
      const position = await choose('SRC', type);
      for (let attempt = 0; attempt < 3; attempt++) {
        await r.set({});
        const unit = await r.renderNote(`machine-${name}-${attempt}-unit`);
        const aligned: Record<string, number> = {};
        const takes: Record<string, number[]> = {};
        const starts: Record<string, number[]> = { unit: [unit.start] };
        for (const [key, setting] of [
          ['again', {}],
          ['pre', { pre: { gains: track1(0.5) } }],
          ['post', { post: { gains: track1(0.5) } }],
          ['double', { pre: { gains: track1(2) } }],
        ] as const) {
          await r.set(setting);
          takes[key] = [];
          starts[key] = [];
          for (let take = 0; take < 5; take++) {
            const note = await r.renderNote(`machine-${name}-${attempt}-${key}-${take}`);
            const { gain, correlation } = alignedGain(note.pcm, unit.pcm);
            takes[key].push(correlation);
            starts[key].push(note.start);
            aligned[key] = gain;
            if (correlation > SAME) break;
          }
          if (key === 'again' && takes.again!.at(-1)! <= SAME) break; // the unit note was an odd one: take it again
        }
        await r.set({});
        machines[name] = { aligned };
        save('machines', {
          ...(results.machines as object),
          [name]: { type, position, level: rms(unit.pcm, 0), aligned, correlations: takes, starts },
        });
        if (takes.again!.at(-1)! > SAME) break;
      }
    }
    await choose('SRC', MACHINES.oneshot);
    for (const [name, { aligned }] of Object.entries(machines)) {
      for (const [key, want] of Object.entries(expected))
        expect(Math.abs(aligned[key]! / want - 1), `${name}: ${key} against the aligned unit note`).toBeLessThan(TOLERANCE);
    }
  });

  test('the filter machine is between PRE and POST (a bias step)', { timeout: 1_800_000 }, async () => {
    // A steady bias cannot show it: the base-width filter (FLTR page 2, BW.RT PRE FLTR) is a highpass between PRE and the filter, and
    // any highpass removes a steady bias, even with BASE at its minimum. A step of bias, measured in the first 5 ms, passes a
    // highpass of low cutoff and not one of high cutoff.
    const { r, choose, skipped, sweep } = await setup();
    await choose('SRC', MACHINES.oneshot);
    await choose('FLTR', FILTERS.multimode);
    await r.tap('FLTR');
    await r.tap('FLTR'); // page 2
    await sweep(5, -1); // BASE to its minimum
    await sweep(6, 1); // WDTH to its maximum
    const placement: Record<string, { pre: number; post: number }> = {};
    placement.skip = await skipped(async () => ({ pre: await r.step('skip-pre', 'pre'), post: await r.step('skip-post', 'post') }));
    await r.tap('FLTR'); // page 1
    await sweep(5, 1); // FREQ to its maximum
    await sweep(7, 1); // TYPE from lowpass to highpass
    placement.highpass = { pre: await r.step('hp-pre', 'pre'), post: await r.step('hp-post', 'post') };
    save('placement', placement);
    await sweep(7, -1);
    const { skip, highpass } = placement;
    expect(skip.post, 'a step at POST reaches the output').toBeGreaterThan(0.05);
    expect(skip.pre / skip.post, 'with the filter skipped, a step at PRE reaches the output').toBeGreaterThan(0.5);
    expect(highpass.post / skip.post, 'a step at POST passes the highpass').toBeGreaterThan(0.8);
    expect(Math.abs(highpass.pre) / highpass.post, 'the highpass removes a step at PRE').toBeLessThan(0.1);
  });
});

describeOn('dt2', 'RATTLE insert sites: a stereo sample', () => {
  const LEFT = 220;
  const RIGHT = 550;
  const seed = cardSeed('rattle-stereo-card-', (dir) => {
    copySamples(dir, ['2-sine880.wav', '3-noise.wav']);
    // track 1: a one-second stereo sample, a 220 Hz sine on L and a 550 Hz sine on R
    const frames = AUDIO_RATE;
    const bytes = frames * 4;
    const wav = Buffer.alloc(44 + bytes);
    wav.write('RIFF', 0);
    wav.writeUInt32LE(36 + bytes, 4);
    wav.write('WAVEfmt ', 8);
    wav.writeUInt32LE(16, 16);
    wav.writeUInt16LE(1, 20);
    wav.writeUInt16LE(2, 22);
    wav.writeUInt32LE(AUDIO_RATE, 24);
    wav.writeUInt32LE(AUDIO_RATE * 4, 28);
    wav.writeUInt16LE(4, 32);
    wav.writeUInt16LE(16, 34);
    wav.write('data', 36);
    wav.writeUInt32LE(bytes, 40);
    for (let i = 0; i < frames; i++) {
      wav.writeInt16LE(Math.round(16_000 * Math.sin((2 * Math.PI * LEFT * i) / AUDIO_RATE)), 44 + 4 * i);
      wav.writeInt16LE(Math.round(16_000 * Math.sin((2 * Math.PI * RIGHT * i) / AUDIO_RATE)), 46 + 4 * i);
    }
    fs.writeFileSync(path.join(dir, '1-stereo.wav'), wav);
  });
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...options, cardImage: () => seededCard('dt2', options.firmware, seed()), dsp: 'sharc', restart: false });
  test('block 0 carries the L channel of a stereo sample and block 1 the R channel', { timeout: 900_000 }, async () => {
    const { session } = handle;
    const plan = await boot(session, ['test/rattle-probe', 'core/health']);
    const r = rig(session, plan);
    await r.tap('NO');
    await r.selectTrack1();
    const levels = (pcm: Float32Array) => ({
      left: tone(pcm, LEFT, 0), right: tone(pcm, RIGHT, 1), leftInR: tone(pcm, LEFT, 1), rightInL: tone(pcm, RIGHT, 0),
    });
    await r.set({});
    const unit = levels(await r.render('stereo-unit'));
    const stereo: Record<string, unknown> = { unit };
    for (const site of ['pre', 'post'] as const) {
      for (const block of [0, 1]) {
        await r.set({ [site]: { gains: { [block]: 0.5 } } });
        const l = levels(await r.render(`stereo-${site}-${block}`));
        stereo[`${site}-${block}`] = { left: l.left / unit.left, right: l.right / unit.right };
      }
    }
    await r.set({});
    save('stereo', stereo);
    expect(unit.left, 'L plays the 220 Hz channel').toBeGreaterThan(0.002);
    expect(unit.right, 'R plays the 550 Hz channel').toBeGreaterThan(0.002);
    expect(unit.leftInR / unit.left, 'the channels stay apart').toBeLessThan(0.05);
    for (const site of ['pre', 'post'] as const) {
      const zero = stereo[`${site}-0`] as { left: number; right: number };
      const one = stereo[`${site}-1`] as { left: number; right: number };
      expect(halved(zero.left) && Math.abs(zero.right - 1) < TOLERANCE, `${site}: block 0 is L`).toBe(true);
      expect(halved(one.right) && Math.abs(one.left - 1) < TOLERANCE, `${site}: block 1 is R`).toBe(true);
    }
  });
});

/** A card of the live samples and services/track-keyboard.dks (the image asks the boot for the track keyboard's player itself). */
const trackKeyboardSeed = (prefix: string) =>
  cardSeed(prefix, async (dir) => {
    copySamples(dir);
    await seedServices(dir, 'dt2', ['track-keyboard']);
  });
/** The panel steps of the track keyboard proofs (stock-chord.device.test.ts, pool.device.test.ts): track 1, KEYS POLY on. */
async function keysPoly(r: Rig) {
  await r.tap('NO'); // the stock FILE SYSTEM OK acknowledgement
  await r.selectTrack1();
  await r.tap('SRC');
  for (let page = 0; page < 4; page++) await r.tap('PAGE TRIG');
  await r.turn(1, 12); // KEYS POLY on
}

describeOn('dt2', 'RATTLE insert sites: chord copies and hidden voices', () => {
  // core/dsp-voice renders a chord's copies and a track's hidden voices with the stock renderer and adds them into the owner's own output
  // blocks (finding 375): the whole chord must scale with track 1's two blocks, and nothing of it may be in another block.
  const seed = trackKeyboardSeed('rattle-chord-card-');
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...options, cardImage: () => seededCard('dt2', options.firmware, seed()), dsp: 'sharc', restart: false });
  test("a chord's copies and a hidden voice are in the owner's two blocks at PRE and POST", { timeout: 1_800_000 }, async () => {
    const { session } = handle;
    const plan = await boot(session, ['test/rattle-probe', 'core/track-keyboard', 'core/health', 'core/dsp-voice']);
    const dsp = (name: string) => planSymbol(plan, name);
    const sym = await loadedServiceSymbols(session, plan, ['track-keyboard']);
    const cf = async (name: string) => ((await session.client.memPeek(sym(name))) ?? 0) >>> 0;
    const r = rig(session, plan);
    await keysPoly(r);
    await r.tap('KEYBOARD');
    const settings: Settings = {
      pre: { pre: { gains: track1(0.5) } },
      post: { post: { gains: track1(0.5) } },
      'others-pre': { pre: { gains: allBut([0, 1], 0) } },
      'others-post': { post: { gains: allBut([0, 1], 0) } },
    };
    const f0 = fundamental(await r.render('chord-single', ['TRIG 9']));

    await r.turn(8, 4); // KEYS CHRD MAJ: the third and the fifth are copies of the voice
    let held = { active: 0, vmask: 0, copies: 0, shape: 0 };
    const chord = await toneMap(r, 'chord', ['TRIG 9'], { root: f0, third: f0 * 2 ** (4 / 12), fifth: f0 * 2 ** (7 / 12) }, settings, async () => {
      const row = await dspWords(session, dsp('_cs_cfg'), 6);
      held = {
        active: await cf('tk_native_audio_active'),
        vmask: (await dspWords(session, dsp('_cs_vmask'), 1))[0]!,
        copies: row[0]!,
        shape: row[5]! >>> 24,
      };
    });
    save('chord', { f0, held, ...chord });

    await r.turn(8, -4); // KEYS CHRD PLAY: a second key, with no helper, plays on a hidden voice of track 1
    const f1 = fundamental(await r.render('hidden-single', ['TRIG 13']));
    let hidden = { active: 0, word: 0 };
    const voices = await toneMap(r, 'hidden', ['TRIG 9', 'TRIG 13'], { owner: f0, hidden: f1 }, settings, async () => {
      hidden = { active: await cf('tk_native_audio_active'), word: (await dspWords(session, dsp('_hv_state') + 32, 1))[0]! };
    });
    save('hidden', { f0, f1, hidden: { active: hidden.active, magic: hidden.word >>> 24, gate: (hidden.word >>> 17) & 1 }, ...voices });

    expect(held.active, 'the chord plays on track 1 alone').toBe(1);
    expect(held.vmask & 3, 'voices 0 and 1 take the chord path').toBe(3);
    expect(held.copies, 'two copies').toBe(2);
    expect(held.shape, 'the shape word came from the frame').toBe(0xc5);
    expect(hidden.active, 'the second key took no helper').toBe(1);
    expect(hidden.word >>> 24, 'it plays on hidden voice 1 of track 1').toBe(0xc6);
    expect(Math.abs(f1 - f0), 'two keys, two pitches').toBeGreaterThan(20);
    for (const [name, { ratios }] of [['chord', chord], ['hidden', voices]] as const) {
      expect(tonesAre(ratios, 'again', 1), `${name}: a second unit note`).toBe(true);
      expect(tonesAre(ratios, 'pre', 0.5), `${name}: PRE halves every note`).toBe(true);
      expect(tonesAre(ratios, 'post', 0.5), `${name}: POST halves every note`).toBe(true);
      expect(tonesAre(ratios, 'others-pre', 1), `${name}: no note in another block at PRE`).toBe(true);
      expect(tonesAre(ratios, 'others-post', 1), `${name}: no note in another block at POST`).toBe(true);
    }
    await session.expectNoFault('RATTLE sites: chord copies and hidden voices');
  });
});

describeOn('dt2', 'RATTLE insert sites: a helper track', () => {
  // A group's helper plays the owner's notes on its own voices (finding 369): the note is in the helper's blocks 2h and 2h + 1, and the
  // DSP knows the owner from the track keyboard's pool map (_tk_pool_mask, _tk_pool_owners_low and _high in track-pool.s).
  const seed = trackKeyboardSeed('rattle-helper-card-');
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...options, cardImage: () => seededCard('dt2', options.firmware, seed()), dsp: 'sharc', restart: false });
  test("a helper's note is in the helper's own blocks at PRE and POST", { timeout: 1_800_000 }, async () => {
    const { session } = handle;
    const plan = await boot(session, ['test/rattle-probe', 'core/track-keyboard', 'core/health'], ['DKRT_BOOT', 'pp_position']);
    const sym = await loadedServiceSymbols(session, plan, ['track-keyboard']);
    const cf = async (name: string) => ((await session.client.memPeek(sym(name))) ?? 0) >>> 0;
    const r = rig(session, plan);
    await keysPoly(r);
    const candidates = ((await cf('eligible')) >>> 16) & ~1;
    expect(candidates, 'an empty track can help').toBeGreaterThan(0);
    const helper = 31 - Math.clz32(candidates & -candidates);
    const led = async (track: number) => {
      const { leds } = await session.leds();
      return parseInt(leds.slice(2 * (25 + track), 2 * (26 + track)), 16);
    };
    // Press MAX to open the group picker, choose the helper's TRIG, then apply with YES.
    await r.tap('PUSH B');
    await pollEmulated(session, () => led(0), (value) => value === 0x41, { emulatedMs: 2000, message: 'the group picker is open' });
    await r.tap(`TRIG ${helper + 1}`);
    await pollEmulated(session, () => led(helper), (value) => value === 0x71, { emulatedMs: 2000, message: 'the helper is staged' });
    await r.tap('YES');
    await pollEmulated(session, async () => (await cf('reserved')) >>> 16, (value) => value === 1 << helper, {
      emulatedMs: 4000, message: 'the helper is admitted',
    });
    await r.tap('KEYBOARD');
    const f9 = fundamental(await r.render('helper-9', ['TRIG 9']));
    const f11 = fundamental(await r.render('helper-11', ['TRIG 11']));
    const pair = [2 * helper, 2 * helper + 1];
    const settings: Settings = {
      'owner-pre': { pre: { gains: track1(0.5) } },
      'owner-post': { post: { gains: track1(0.5) } },
      'helper-pre': { pre: { gains: lanes(pair, 0.5) } },
      'helper-post': { post: { gains: lanes(pair, 0.5) } },
      'others-pre': { pre: { gains: allBut([0, 1, ...pair], 0) } },
    };
    let held = { active: 0, mask: -1, owners: [-1, -1] };
    const map = await toneMap(r, 'helper', ['TRIG 9', 'TRIG 11'], { k9: f9, k11: f11 }, settings, async () => {
      const local = async (name: string) => {
        try {
          return (await dspWords(session, planSymbol(plan, name), 1))[0]!;
        } catch {
          return -1; // a local name the plan does not list
        }
      };
      held = {
        active: await cf('tk_native_audio_active'),
        mask: await local('_tk_pool_mask'),
        owners: [await local('_tk_pool_owners_low'), await local('_tk_pool_owners_high')],
      };
    });
    const nibble = (track: number) => (held.owners[track >> 3]! >>> (4 * (track & 7))) & 15;
    save('helper', {
      helper, f9, f11, active: held.active, mask: held.mask, owners: held.owners.map((w) => hex8(w)),
      ownerOfHelper: held.owners[0]! < 0 ? null : nibble(helper), ...map,
    });
    expect(held.active & 1 && held.active & (1 << helper), 'the owner and the helper both sound').toBeTruthy();
    expect(Math.abs(f11 - f9), 'two keys, two pitches').toBeGreaterThan(20);
    const { ratios } = map;
    expect(tonesAre(ratios, 'again', 1), 'a second unit pair').toBe(true);
    expect(tonesAre(ratios, 'others-pre', 1), 'no note outside the two pairs of blocks').toBe(true);
    // One key is in track 1's blocks, the other in the helper's, at both sites.
    const placed = (key: string) =>
      ['pre', 'post'].map((site) => {
        const owner = tonesAre(ratios, `owner-${site}`, 0.5, [key]) && tonesAre(ratios, `helper-${site}`, 1, [key]);
        const borrowed = tonesAre(ratios, `helper-${site}`, 0.5, [key]) && tonesAre(ratios, `owner-${site}`, 1, [key]);
        return owner ? 'owner' : borrowed ? 'helper' : 'mixed';
      });
    const at = { k9: placed('k9'), k11: placed('k11') };
    save('helper-placement', at);
    expect(new Set([...at.k9, ...at.k11]).has('mixed'), 'each key is wholly in one pair of blocks').toBe(false);
    expect(at.k9[0], 'PRE and POST agree').toBe(at.k9[1]);
    expect(at.k11[0]).toBe(at.k11[1]);
    expect([at.k9[0], at.k11[0]].toSorted(), 'one key on the owner, one on the helper').toEqual(['helper', 'owner']);
    await session.expectNoFault('RATTLE sites: a helper track');
  });
});

describeOn('dt2', 'RATTLE insert sites: CANOPY', () => {
  // CANOPY renders on track 1's stock voice through core/instrument-play and the track keyboard (finding 343: the source PCM is
  // normalized before the stock track effects and the common envelope applied at the AMP hook). A held MIDI note is captured
  // continuously under each setting.
  vi.setConfig({ hookTimeout: 600_000 });
  const moduleFile = moduleArtifact('dt2', 'digikit/canopy');
  const seed = cardSeed('rattle-canopy-card-', async (dir) => {
    copySamples(dir);
    await seedModules(dir, 'dt2', [{ file: moduleFile, name: 'canopy.dkm', needs: ['machines', 'instrument', 'track-keyboard'] }]);
  });
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...options, cardImage: () => seededCard('dt2', options.firmware, seed()), dsp: 'sharc', restart: false });
  test("CANOPY's note on track 1 is in blocks 0 and 1 at PRE and POST", { timeout: 1_800_000 }, async () => {
    const { session } = handle;
    const { syx, plan } = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['test/rattle-probe', 'core/instrument-play', 'core/track-keyboard', 'core/health'],
    });
    await session.client.firmwareLoad({ syx, base_sha256: plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath });
    await session.client.call('run.mode', { mode: 'free' });
    const dk = liveProtocol(session);
    await dk.select(['modules/canopy.dkm']);
    const epoch = Number((await session.status()).epoch);
    await dk.restart();
    await dk.waitForBoot();
    const sym = await instrumentSymbols(session, plan);
    const cf = async (name: string, index = 0) => {
      const value = await session.client.memPeek(sym(name) + 4 * index);
      if (value === null) throw new Error(`Unreadable ${name}[${index}]`);
      return value >>> 0;
    };
    await waitInstrumentReady(session, cf);
    await expectRuntimeUi(session, plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
    const r = rig(session, plan);
    // CANOPY on track 1 (canopy-panel.ts chooseCanopy): MACHINE SEL, the last entry of the list, YES twice.
    await r.selectTrack1();
    await r.edge('FUNC', true);
    try {
      await r.tap('SRC');
    } finally {
      await r.edge('FUNC', false);
    }
    for (let i = 0; i < 20; i++) await r.tap('DOWN');
    await r.tap('YES');
    await r.tap('YES');
    const admitted = () => Promise.all(Array.from({ length: 4 }, (_, i) => cf('ip_tracks', i)));
    await expect.poll(async () => (await admitted()).includes(0), { timeout: 60_000 }).toBe(true);

    const midi = (bytes: number[]) => session.client.call('midi.usb.in', { bytes });
    const capture = async (label: string) => {
      const file = path.join(session.runDir, `canopy-${label}.wav`);
      await waitEmulated(session, 100);
      await session.client.call('pcm.tap', { action: 'capture', path: file });
      try {
        await waitEmulated(session, 200);
      } finally {
        await session.client.call('pcm.tap', { action: 'capture_stop' });
      }
      return readFloatWav(file);
    };
    const settings: Settings = {
      'pre-0': { pre: { gains: { 0: 0.5 } } },
      'pre-1': { pre: { gains: { 1: 0.5 } } },
      pre: { pre: { gains: track1(0.5) } },
      post: { post: { gains: track1(0.5) } },
      'others-pre': { pre: { gains: allBut([0, 1], 0) } },
      'others-post': { post: { gains: allBut([0, 1], 0) } },
    };
    const canopy: Record<string, [number, number]> = {};
    await midi([0x90, 57, 100]); // channel 1 plays track 1 in the default MIDI config
    try {
      await waitEmulated(session, 400);
      await r.set({});
      const unit = await capture('unit');
      const level: [number, number] = [rms(unit, 0), rms(unit, 1)];
      for (const [name, setting] of Object.entries({ ...settings, again: {} })) {
        await r.set(setting);
        const pcm = await capture(name);
        canopy[name] = [rms(pcm, 0) / level[0], rms(pcm, 1) / level[1]];
      }
      await r.set({});
      save('canopy', { level, pitch: fundamental(unit, 100, 2000), ratios: canopy });
      expect(Math.min(...level), 'CANOPY sounds on both channels').toBeGreaterThan(0.002);
    } finally {
      await midi([0x80, 57, 0]);
    }
    const near = (pair: [number, number] | undefined, want: number) => !!pair && pair.every((ratio) => Math.abs(ratio - want) < 0.02);
    expect(near(canopy.again, 1), 'the held note is steady').toBe(true);
    expect(near(canopy.pre, 0.5), 'PRE halves the note').toBe(true);
    expect(near(canopy.post, 0.5), 'POST halves the note').toBe(true);
    expect(near(canopy['others-pre'], 1), 'nothing of the note is in another block at PRE').toBe(true);
    expect(near(canopy['others-post'], 1), 'nor at POST').toBe(true);
    await session.expectNoFault('RATTLE sites: CANOPY');
  });
});
