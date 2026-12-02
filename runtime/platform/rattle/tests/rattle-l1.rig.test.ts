/**
 * The kernel's data object (src/dsp/rattle-l1.s) in L1: module.toml places it in the port's dsp.l1 region (L1 block 2 below its
 * cache), where the boot stream loads it with zeros (finding 383). The kernel must render the same wherever that object is: from
 * L1 block 2 as on the device, and from L2 with the kernel's own data. It keeps its records and state in that object, starts
 * from the zeros the boot stream loads (there is no zeroing of its own), and leaves the words around the object alone.
 */
import { afterEach, describe, expect, it } from 'vitest';
import { Kernel, L1_DATA, sine, stereo } from './rig.ts';

/** The object's size: the records (256 words), the state (512), the work buffers (340) and the register save (32). */
const L1_WORDS = 1140;

let kernels: Kernel[] = [];
afterEach(async () => {
  for (const k of kernels) await k.rig.close();
  kernels = [];
});

describe("the kernel's data in L1", () => {
  it('renders what it renders with the data in L2, and keeps its state in L1', async () => {
    const l1 = await Kernel.open();
    const l2 = await Kernel.open(undefined, {}, null);
    kernels = [l1, l2];
    expect(l1.rig.data._rt_rec, 'the records open the object').toBe(L1_DATA);
    expect(l1.rig.data._rt_state).toBe(L1_DATA + 0x400);
    expect(l1.rig.data._rt_sv_rs! + 128, 'the register save closes it').toBe(L1_DATA + 4 * L1_WORDS);
    expect(l2.rig.data._rt_rec! >= 0x2000_0000, 'the other kernel has them in L2').toBe(true);
    // the words after the object up to the end of the region (it opens block 2: below it is no memory), which the kernel must
    // leave alone
    const around = [L1_DATA + 4 * L1_WORDS, L1_DATA + 4 * L1_WORDS + 4, 0x31bff8, 0x31bffc];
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
        const a = await l2.block(site, input(b));
        const c = await l1.block(site, input(b));
        expect(c.out, `block ${b} ${site}`).toEqual(a.out);
        expect(c.call.instructions, `block ${b} ${site}: the same instructions`).toBe(a.call.instructions);
        compared++;
      }
    }
    expect(compared).toBe(140);
    const l2State = (await l2.rig.peek(l2.rig.data._rt_state! / 4, 512)).map((w) => w ?? 0);
    const l1State = (await l1.rig.peek(L1_DATA / 4 + 256, 512)).map((w) => w ?? 0);
    expect(l1State, 'the state of the 16 tracks, in L1').toEqual(l2State);
    const l2Rec = (await l2.rig.peek(l2.rig.data._rt_rec! / 4, 256)).map((w) => w ?? 0);
    const l1Rec = (await l1.rig.peek(L1_DATA / 4, 256)).map((w) => w ?? 0);
    expect(l1Rec, 'the published records, in L1').toEqual(l2Rec);
    for (const [i, a] of around.entries()) expect((await l1.rig.peek(a / 4, 1))[0], `the word at ${a.toString(16)}`).toBe((0x5a5a0000 + i) >>> 0);
  });
});
