/**
 * The measurement build RATTLE_L1 (src/dsp/rattle.s, finding 383): the same kernel with its records, its state, its work buffers and
 * its SIMD register save in L1 block 2 (from 0x310000), to measure on the device what L2 costs it. On the rig it must render bit for
 * bit what the production build renders, start from a range it zeroed itself, keep its state where its defines put it, and leave the
 * words around the range alone.
 */
import { afterEach, describe, expect, it } from 'vitest';
import { Kernel, sine, stereo, variant } from './rig.ts';

const RT_L1 = 0x310000;
const RT_L1_WORDS = 1140;
const STATE = RT_L1 + 0x400;

let kernels: Kernel[] = [];
afterEach(async () => {
  for (const k of kernels) await k.rig.close();
  kernels = [];
});

describe('RATTLE_L1 (a measurement build)', () => {
  it('renders what the production build renders, from L1 block 2', async () => {
    const prod = await Kernel.open();
    const l1 = await Kernel.open(variant(['RATTLE_L1']));
    kernels = [prod, l1];
    // what nothing loads: words in the range that the first call must clear, and words around it that must stay
    for (let i = 0; i < RT_L1_WORDS; i++) l1.rig.poke(RT_L1 / 4 + i, (0x7fc00000 + i) >>> 0);
    const around = [RT_L1 - 8, RT_L1 - 4, RT_L1 + 4 * RT_L1_WORDS, RT_L1 + 4 * RT_L1_WORDS + 4];
    around.forEach((a, i) => l1.rig.poke(a / 4, (0x5a5a0000 + i) >>> 0));

    // tracks at PRE and at POST, every cabinet, a partial mix, a silent track and a mono one; then a cabinet change (the
    // crossfade), a release to dry and the idle blocks after it
    for (const k of kernels) {
      k.set(0, { drive: 6, sag: 2 });
      k.set(3, { drive: 3, mix: 0.5, cab: 2, route: 1 });
      k.set(7, { drive: 4, cab: 1 });
      k.set(9, { drive: 8, cab: 0 });
    }
    const input = (b: number) => (v: number, n: number) => (v === 14 || v === 15 ? 0 : v === 18 || v === 19 ? sine(0.4, 220, b)(v, n) : stereo(0.3, b)(v, n));
    let compared = 0;
    for (let b = 0; b < 70; b++) {
      if (b === 25) for (const k of kernels) k.set(0, { drive: 6, sag: 2, cab: 1 }, 2);
      if (b === 45) for (const k of kernels) k.set(7, { drive: 4, cab: 1, version: 0 }, 2);
      for (const site of ['pre', 'post'] as const) {
        const a = await prod.block(site, input(b));
        const c = await l1.block(site, input(b));
        expect(c.out, `block ${b} ${site}`).toEqual(a.out);
        compared++;
      }
    }
    expect(compared).toBe(140);
    const prodState = (await prod.rig.peek(prod.rig.data._rt_state! / 4, 512)).map((w) => w ?? 0);
    const l1State = (await l1.rig.peek(STATE / 4, 512)).map((w) => w ?? 0);
    expect(l1State, 'the state of the 16 tracks, in L1').toEqual(prodState);
    const prodRec = (await prod.rig.peek(prod.rig.data._rt_rec! / 4, 256)).map((w) => w ?? 0);
    const l1Rec = (await l1.rig.peek(RT_L1 / 4, 256)).map((w) => w ?? 0);
    expect(l1Rec, 'the published records, in L1').toEqual(prodRec);
    expect((await l1.rig.peek(l1.rig.data._rt_l1_ready! / 4, 1))[0], 'zeroed once').toBe(1);
    for (const [i, a] of around.entries()) expect((await l1.rig.peek(a / 4, 1))[0], `the word at ${a.toString(16)}`).toBe((0x5a5a0000 + i) >>> 0);
  });
});
