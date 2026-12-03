/**
 * The aliasing of the RATTLE kernel on the SHARC-only rig (finding 383): a sine of 0.25 (the block level of the makeup table in
 * src/cf/cook.c) on one track, engaged at PRE with the OPEN cabinet, captured over 4096 samples once it has settled. Each tone sits on
 * a DFT bin of odd index, so its harmonics and their images fall on bins of their own and a rectangular window has no leakage: the
 * power off the harmonics below Nyquist is the aliased power. DRIVE 32, 64, 95 and 127, cooked as src/cf/cook.c does now (option 1: the
 * eased drive curve and the falling pre-emphasis) and as it did first (2^(8 DRIVE / 127), k 0.5).
 */
import { writeFileSync } from 'node:fs';
import path from 'node:path';
import { afterEach, describe, expect, it } from 'vitest';
import { Kernel, N, RATE } from './rig.ts';
import { driveCurve } from './record.ts';
import { aliasing, power } from './spectrum.ts';

const SIZE = 4096;
const BINS = [257, 427, 683, 1023]; // 3011.7, 5003.9, 8003.9 and 11988.3 Hz
const DRIVES = [32, 64, 95, 127];
const AMPLITUDE = 0.25;

let kernel: Kernel | undefined;
afterEach(async () => {
  await kernel?.rig.close();
  kernel = undefined;
});

describe('RATTLE kernel aliasing', () => {
  it('measures the aliased power of a sine at 3, 5, 8 and 12 kHz', { timeout: 600_000 }, async () => {
    const results: Record<string, number | string>[] = [];
    for (const bin of BINS) {
      for (const [cooking, first] of [['first', true], ['option1', false]] as const)
      for (const drive of DRIVES) {
        kernel = await Kernel.open();
        kernel.set(0, { ...driveCurve(drive, first), sag: 0 });
        const tone = (block: number) => (_v: number, n: number) => AMPLITUDE * Math.sin((2 * Math.PI * bin * (N * block + n)) / SIZE);
        const settle = 40;
        const out: number[] = [];
        for (let b = 0; b < settle + SIZE / N; b++) {
          const { out: blocks } = await kernel.block('pre', tone(b));
          if (b >= settle) out.push(...blocks[0]!);
        }
        await kernel.rig.close();
        kernel = undefined;
        results.push({ cooking, frequency: Math.round((bin * RATE * 10) / SIZE) / 10, drive, ...aliasing(power(out), bin) });
      }
    }
    writeFileSync(path.resolve(import.meta.dirname, '../../../../out/rattle-alias-rig.json'), `${JSON.stringify(results, null, 1)}\n`);
    for (const r of results) expect(Number.isFinite(r.alias as number)).toBe(true);
  });
});
