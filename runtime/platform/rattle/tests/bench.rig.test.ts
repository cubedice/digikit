/**
 * The bench build of the RATTLE kernel (rattle.s with RATTLE_BENCH, finding 383) on the SHARC-only rig: the parity of core/dsp-link's
 * stats clear generation (`_dl_stctl` word 1) switches every track between the bench record (odd) and absent (even), through the
 * ordinary publish, ramps and route switch. RATTLE_BENCH_POST routes the bench record to POST.
 */
import { writeFileSync } from 'node:fs';
import path from 'node:path';
import { afterEach, describe, expect, it } from 'vitest';
import { Kernel, N, rms, stereo, variant } from './rig.ts';
import { w2f } from './record.ts';

const STCTL = 0x200c3000; // byte address of the stand-in `_dl_stctl` (on, clear generation, period)
/** Words 1-7 and 9 of the bench record (cf_harness cook "64 64 20 1 0 0 127 1 0 0 1"): PRE, BOX, mix 1, DRIVE 64, SAG 20, k. */
const BENCH = [0x2, 0x3f800000, 0x411a4e01, 0x3df5c28f, 0x3fa14285, 0, 0x3e431e3d, 0x3ece974c];

let kernel: Kernel | undefined;
afterEach(async () => {
  await kernel?.rig.close();
  kernel = undefined;
});

async function open(defines: string[]): Promise<Kernel> {
  const k = await Kernel.open(variant(['RATTLE_BENCH', ...defines]), { _dl_stctl: STCTL });
  for (let i = 0; i < 3; i++) k.rig.poke(STCTL / 4 + i, 0);
  return k;
}
const generation = (k: Kernel, g: number) => k.rig.poke(STCTL / 4 + 1, g);
/** Each voice block against its dry input: the largest difference. */
const moved = (out: number[][], b: number) => out.map((block, v) => Math.max(...block.map((x, n) => Math.abs(x - Math.fround(stereo(0.3, b)(v, n))))));

describe('RATTLE bench build', () => {
  it('leaves every block dry at an even clear generation, engages all 16 tracks at an odd one, and ramps back to dry', async () => {
    kernel = await open([]);
    let b = 0;
    const both = async () => {
      const pre = await kernel!.block('pre', stereo(0.3, b));
      const post = await kernel!.block('post', stereo(0.3, b));
      b++;
      return { pre, post };
    };
    for (let i = 0; i < 3; i++) {
      const { pre, post } = await both();
      expect(Math.max(...moved(pre.out, b - 1)), 'even: PRE leaves every block as it was').toBe(0);
      expect(Math.max(...moved(post.out, b - 1)), 'even: POST too').toBe(0);
    }
    const idle = (await kernel.block('pre', stereo(0.3, b++))).call.instructions;

    generation(kernel, 1);
    await both();
    for (let t = 0; t < 16; t++) {
      const rec = await kernel.published(t);
      expect(rec[0]! >>> 24, `track ${t}: version 1`).toBe(1);
      expect([...rec.slice(1, 8), rec[9]], `track ${t}: the bench record`).toEqual(BENCH);
      expect(rec[8], `track ${t}: its own owner`).toBe(t);
    }
    let engaged = 0;
    for (let i = 0; i < 20; i++) {
      const { pre, post } = await both();
      engaged = pre.call.instructions;
      expect(Math.max(...moved(post.out, b - 1)), 'odd, PRE route: POST leaves the blocks alone').toBe(0);
      if (i === 19) for (const [v, d] of moved(pre.out, b - 1).entries()) expect(d, `odd: voice block ${v} breaks up`).toBeGreaterThan(0.05);
    }
    expect(w2f((await kernel.state(7))[0]!), 'the mix is full').toBeCloseTo(1, 5);

    generation(kernel, 2);
    const mixes: number[] = [];
    let dry = -1;
    for (let i = 0; i < 20; i++) {
      const { pre } = await both();
      mixes.push(w2f((await kernel.state(3))[0]!));
      if (dry < 0 && Math.max(...moved(pre.out, b - 1)) === 0) dry = i;
    }
    for (let i = 1; i < mixes.length; i++) expect(mixes[i]!, 'the mix ramps down').toBeLessThanOrEqual(mixes[i - 1]!);
    expect(dry, 'even again: dry after the 15-block ramp').toBeGreaterThan(10);
    expect(dry).toBeLessThanOrEqual(16);
    expect((await kernel.published(0))[0], 'an absent record, as at boot').toBe(0);
    const back = (await kernel.block('pre', stereo(0.3, b++))).call.instructions;
    expect(back, 'and the idle cost of boot').toBe(idle);
    const report = { idlePre: idle, engagedPre: engaged, perVoiceBlock: (engaged - idle) / 32 };
    writeFileSync(path.resolve(import.meta.dirname, '../../../../out/rattle-bench.json'), `${JSON.stringify(report)}\n`);
  });

  it('RATTLE_BENCH_POST engages every track at POST', async () => {
    kernel = await open(['RATTLE_BENCH_POST']);
    generation(kernel, 3);
    let pre: Awaited<ReturnType<Kernel['block']>> | undefined;
    let post: Awaited<ReturnType<Kernel['block']>> | undefined;
    for (let b = 0; b < 20; b++) {
      pre = await kernel.block('pre', stereo(0.3, b));
      post = await kernel.block('post', stereo(0.3, b));
    }
    expect((await kernel.published(5))[1], 'POST, BOX').toBe(3);
    expect(Math.max(...moved(pre!.out, 19)), 'PRE leaves the blocks alone').toBe(0);
    for (const [v, d] of moved(post!.out, 19).entries()) expect(d, `voice block ${v} breaks up at POST`).toBeGreaterThan(0.05);
    expect(rms(post!.out[0]!.slice(0, N))).toBeGreaterThan(0);
  });
});
