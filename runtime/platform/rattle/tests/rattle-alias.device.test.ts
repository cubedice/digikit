import fs from 'node:fs';
import path from 'node:path';
import { repoRoot } from '@digi/test-support';
import { afterAll, beforeAll, expect, test } from 'vitest';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { rpc } from '@digi/regression/runtime/guest-access.ts';
import { seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { readFloatWav } from '@digi/regression/runtime/pcm-files.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { withSession } from '@digi/regression/session-handle.ts';
import { driveCurve, record, type Settings } from './record.ts';
import { aliasing, blackmanHarris, power } from './spectrum.ts';

// The aliasing of RATTLE against the stock overdrive at its maximum (finding 383), in the emulated DTII with the SHARC core. Two cards
// of two one-second mono sines on tracks 1 and 2 (track N plays file N): 3011.7 and 5003.9 Hz, then 8003.9 and 11988.3 Hz (tracks 3
// and 4 of the boot project do not play their files as they are). Each track is captured dry, with
// FX OVER at its maximum, and with RATTLE at PRE (OPEN cabinet, no sag) at the drive gains of DRIVE 32, 64, 95 and 127. The power
// off the harmonics below Nyquist (Blackman-Harris window over 8192 samples) is the aliased power, in dB against the fundamental.
// Results go to out/rattle-alias.json.

const RATE = 48_000;
const DRIVES = [32, 64, 95, 127]; // cooked as src/cf/cook.c does (option 1, finding 383)
const SIZE = 8192;
const hex8 = (value: number) => (value >>> 0).toString(16).padStart(8, '0');

/** A card folder under out/ made before the session starts and removed after it. */
function cardSeed(prefix: string, fill: (dir: string) => void): () => string {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  let seed: string | undefined;
  beforeAll(() => {
    seed = fs.mkdtempSync(path.join(root, prefix));
    fill(seed);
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

/** A one-second mono 16-bit WAV of a sine at about half of full scale. */
function sineWav(frequency: number): Buffer {
  const frames = RATE;
  const bytes = frames * 2;
  const wav = Buffer.alloc(44 + bytes);
  wav.write('RIFF', 0);
  wav.writeUInt32LE(36 + bytes, 4);
  wav.write('WAVEfmt ', 8);
  wav.writeUInt32LE(16, 16);
  wav.writeUInt16LE(1, 20);
  wav.writeUInt16LE(1, 22);
  wav.writeUInt32LE(RATE, 24);
  wav.writeUInt32LE(RATE * 2, 28);
  wav.writeUInt16LE(2, 32);
  wav.writeUInt16LE(16, 34);
  wav.write('data', 36);
  wav.writeUInt32LE(bytes, 40);
  for (let i = 0; i < frames; i++) wav.writeInt16LE(Math.round(16_000 * Math.sin((2 * Math.PI * frequency * i) / RATE)), 44 + 2 * i);
  return wav;
}

const results: Record<string, unknown> = {};
const save = () => fs.writeFileSync(path.join(repoRoot(), 'out', 'rattle-alias.json'), `${JSON.stringify(results, null, 1)}\n`);

/** A describe of its own card: `tones` on tracks 1 and 2, each dry, with OVER at its maximum and with RATTLE at each drive. */
function suite(name: string, tones: [number, number]) {
  describeOn('dt2', `core/rattle aliasing, ${name}`, () => {
    const seed = cardSeed(`rattle-alias-${name}-card-`, (dir) => {
      tones.forEach((frequency, i) => fs.writeFileSync(path.join(dir, `${i + 1}-tone${Math.round(frequency)}.wav`), sineWav(frequency)));
    });
    const options = liveOptions('dt2', { fresh: true });
    const handle = withSession({ ...options, cardImage: () => seededCard('dt2', options.firmware, seed()), dsp: 'sharc', restart: false });
    test(`RATTLE and the stock overdrive at ${tones.map((f) => Math.round(f)).join(' and ')} Hz`, { timeout: 3_600_000 }, async () => {
      const { session } = handle;
      const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
        modules: ['core/rattle', 'core/health'], // core/health brings the runtime (DKRT_BOOT)
      });
      await session.client.firmwareLoad({
        syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto',
        force: true, auto_no: true, card: session.cardPath,
      });
      await session.client.call('run.mode', { mode: 'free' });
      await expectRuntimeUi(session, image.plan, session.runDir);
      const { edge, tap, turn } = acknowledgedPanel(session);
      await tap('NO');
      const select = async (track: number) => {
        await edge('TRK', true);
        try {
          await tap(`TRIG ${track}`);
        } finally {
          await edge('TRK', false);
        }
      };
      const sweep = async (encoder: number, direction: 1 | -1) => {
        for (let i = 0; i < 6; i++) await turn(encoder, 28 * direction);
      };
      const stage = planSymbol(image.plan, '_rt_stage');
      // The kernel publishes after a chunk of the link (_rt_ready); a write past the link marks one: its last signature to -1.
      const sig = planSymbol(image.plan, '_rt_sig');
      // the input pairs (_rt_xb + 8; the plan names only some symbols): _rt_rec, _rt_state (1 and 2 KiB) and _rt_xb follow each other
      const pairs = planSymbol(image.plan, '_rt_rec') + 3072 + 8;
      let sequence = 1;
      const send = async (track: number, s: Settings) => {
        const words = record(track, s, sequence++);
        await session.client.call('run.mode', { mode: 'paused' });
        try {
          const at = stage + 64 * track;
          const old = await dspWords(session, at, 16);
          const lines = words.map((w, i) => `DM ${(at + 4 * i).toString(16)} ${hex8(w)} was ${hex8(old[i]!)}`);
          lines.push(`DM ${sig.toString(16)} ffffffff`);
          await rpc(session, 'dsp.patch', { text: `BASE ${'0'.repeat(64)}\n${lines.join('\n')}\n` });
        } finally {
          await session.client.call('run.mode', { mode: 'free' });
        }
        await waitEmulated(session, 30); // published at the next block, the mix ramps in 10 ms
      };
      /** A capture of track `track` held 50 ms in; with `readPairs`, the input pairs of the last engaged track (the only one) while it sounds. */
      const render = async (label: string, track: number, readPairs = false) => {
        await waitEmulated(session, 1300); // the last note's sample (one second) has ended
        const file = path.join(session.runDir, `alias-${label}.wav`);
        let words: number[] | undefined;
        await edge(`TRIG ${track}`, true);
        try {
          await waitEmulated(session, 50);
          await session.client.call('pcm.tap', { action: 'capture', path: file });
          try {
            await waitEmulated(session, 200);
          } finally {
            await session.client.call('pcm.tap', { action: 'capture_stop' });
          }
          if (readPairs) {
            await session.client.call('run.mode', { mode: 'paused' });
            try {
              words = await dspWords(session, pairs, 64);
            } finally {
              await session.client.call('run.mode', { mode: 'free' });
            }
          }
        } finally {
          await edge(`TRIG ${track}`, false);
        }
        const pcm = readFloatWav(file);
        const left = Array.from({ length: SIZE }, (_, i) => pcm[2 * (pcm.length / 2 - SIZE + i)]!);
        let sum = 0;
        for (const x of left) sum += x * x;
        return { left, rms: Math.sqrt(sum / SIZE), words };
      };
      /** The aliased power and the harmonics against the fundamental, and the frequency of the strongest bin. */
      const measure = (left: number[], frequency: number) => {
        const p = power(blackmanHarris(left));
        let peak = 9;
        for (let b = 9; b < p.length; b++) if (p[b]! > p[peak]!) peak = b;
        return { ...aliasing(p, (frequency * SIZE) / RATE, 8), peak: Math.round((peak * RATE) / SIZE) };
      };
      const rows: Record<string, unknown>[] = [];
      await select(1);
      await tap('FX');
      for (const [i, frequency] of tones.entries()) {
        const track = i + 1;
        await select(track);
        const dry = await render(`${name}-${track}-dry`, track);
        await sweep(2, 1); // FX B OVERDRIVE to its maximum
        const over = await render(`${name}-${track}-over`, track);
        await sweep(2, -1);
        const row: Record<string, unknown> = {
          frequency, dry: { rms: dry.rms, ...measure(dry.left, frequency) }, over: { rms: over.rms, ...measure(over.left, frequency) },
        };
        for (const drive of DRIVES) {
          await send(track - 1, { ...driveCurve(drive), sag: 0 });
          const wet = await render(`${name}-${track}-rattle-${drive}`, track, true);
          row[`rattle${drive}`] = { rms: wet.rms, ...measure(wet.left, frequency) };
          if (wet.words) {
            // a mono sample at PRE: lane x (block 2t) against lane y (block 2t + 1) of each pair
            const f = (w: number) => new Float32Array(new Uint32Array([w]).buffer)[0]!;
            let equal = 0;
            let peak = 0;
            let difference = 0;
            for (let n = 0; n < 32; n++) {
              const [a, b] = [wet.words[2 * n]!, wet.words[2 * n + 1]!];
              if (a === b) equal++;
              peak = Math.max(peak, Math.abs(f(a)));
              difference = Math.max(difference, Math.abs(f(a) - f(b)));
            }
            const checks = (results.mono ??= []) as unknown[];
            checks.push({ capture: `${name}-${track}-${drive}`, equal, of: 32, peak, difference });
          }
        }
        await send(track - 1, { drive: 1, version: 0 });
        rows.push(row);
        results[name] = rows;
        save();
      }
      for (const row of rows) {
        const dry = row.dry as { alias: number; peak: number };
        expect(Math.abs(dry.peak - (row.frequency as number)), 'the track plays its tone').toBeLessThan(20);
        for (const drive of DRIVES) expect(Number.isFinite((row[`rattle${drive}`] as { alias: number }).alias)).toBe(true);
      }
    });
  });
}

suite('low', [3011.71875, 5003.90625]);
suite('high', [8003.90625, 11988.28125]);
