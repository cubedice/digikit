/**
 * The RATTLE kernel (core/rattle, src/dsp/rattle.s) on the SHARC-only rig: the two hook entries called the way the chain driver
 * reaches them (I5 = the table of the 32 voice block pointers, R15 = 32), with records written as the control link will write them.
 * docs/plans/rattle-track-fx.md step 2; the sites are finding 380, the kernel findings 381 and 383.
 */
import { writeFileSync } from 'node:fs';
import path from 'node:path';
import { afterEach, describe, expect, it } from 'vitest';
import { f2w, record, w2f, type Settings } from './record.ts';
import { Kernel, N, rms, sine, source, stereo } from './rig.ts';
import { cabinets, TrackModel, type ModelRecord } from './kernel-model.ts';

// MODE1 at both sites (finding 380): secondary registers, circular buffering, RND32; SIMD off
const SITE_MODE1 = 0x39011cf8;

const modelRecord = (s: Settings): ModelRecord => {
  const w = record(0, s).map(w2f);
  const words = record(0, s);
  return { flags: words[1]!, mix: w[2]!, drive: w[3]!, bias: w[4]!, sag: w[5]!, w6: w[6]!, w7: w[7]!, pre: w[9]! };
};

let kernel: Kernel | undefined;
afterEach(async () => {
  await kernel?.rig.close();
  kernel = undefined;
});

describe('RATTLE kernel', () => {
  it('leaves every block and register as they were with absent records and with zero mix', async () => {
    kernel = await Kernel.open();
    const input = (v: number, n: number) => 0.01 * (v + 1) * Math.sin(0.3 * n + v);
    for (const site of ['pre', 'post'] as const) {
      // At PRE the displaced R7 = PASS R5 sets R7 and the flags as the stock instruction does; at POST every register returns.
      const regs: Record<string, number> = { R0: 0x1111, R1: 0x2222, R5: 0x5555, R7: 0x7777, R8: 0x8888, R13: 0xdddd, R14: 0xeeee, I0: 0x200d0000, I1: 0x200d0010, I4: 0x200d0040 };
      if (site === 'post') regs.ASTATX = 0x83;
      const { out, call } = await kernel.block(site, input, regs);
      out.forEach((block, v) => block.forEach((x, n) => expect(x).toBe(Math.fround(input(v, n)))));
      const expected: Record<string, number> = { ...regs };
      if (site === 'pre') expected.R7 = regs.R5!;
      for (const [name, value] of Object.entries(expected)) expect(call.regs[name], name).toBe(value);
      expect(call.instructions, `an idle ${site} call (16 absent tracks)`).toBeLessThan(600);
    }
    kernel.set(4, { mix: 0 });
    const { out } = await kernel.block('pre', input);
    out.forEach((block, v) => block.forEach((x, n) => expect(x).toBe(Math.fround(input(v, n)))));
  });

  it('restores every register, the mode, the stickies and the loop counter after an engaged call', async () => {
    kernel = await Kernel.open();
    kernel.set(5, { drive: 6, sag: 1, mix: 0.5, route: 1 });
    for (let b = 0; b < 3; b++) {
      await kernel.block('pre', stereo(0.3, b));
      await kernel.block('post', stereo(0.3, b));
    }
    // At POST the stub ends with the displaced I3 = MODIFY(I5, M5), so I3 is left out; MODE1 as at the sites, without the
    // secondary register sets (the rig sets the primary ones).
    const regs: Record<string, number> = { MODE1: SITE_MODE1 & 0x0101f000, ASTATX: 0x83, ASTATY: 0x41, STKYX: 0x5000000, STKYY: 0x5000000 };
    for (let r = 0; r < 16; r++) regs[`R${r}`] = 0x10000 + 0x111 * r;
    regs.R15 = N;
    for (let r = 0; r < 16; r++) regs[`S${r}`] = 0x20000 + 0x111 * r;
    for (const r of [0, 1, 2, 4, 8, 9, 12]) regs[`I${r}`] = 0x200d0000 + 0x40 * r;
    for (const r of [0, 1, 2, 3, 4, 8, 9, 12]) regs[`L${r}`] = 0;
    Object.assign(regs, { M4: 3, M5: 0, M6: 1, M8: 5, M10: 7, LCNTR: 9 });
    const { out, call } = await kernel.block('post', stereo(0.3, 3), regs);
    for (const [name, value] of Object.entries(regs)) expect(call.regs[name], name).toBe(value);
    expect(out[10]!.some((x, n) => x !== Math.fround(stereo(0.3, 3)(10, n))), 'track 5 is engaged at POST').toBe(true);
  });

  it('ramps an engaged track from dry over 15 blocks and touches only its two blocks at its own site', async () => {
    kernel = await Kernel.open();
    kernel.set(3, { drive: 6 });
    const first = await kernel.block('pre', sine(0.3, 220, 0));
    const dry = sine(0.3, 220, 0);
    for (let v = 0; v < 32; v++) {
      const delta = Math.max(...first.out[v]!.map((x, n) => Math.abs(x - Math.fround(dry(v, n)))));
      if (v === 6 || v === 7) expect(delta, 'the first block is nearly dry').toBeLessThan(0.07);
      else expect(delta, `voice block ${v} untouched`).toBe(0);
    }
    for (let b = 1; b < 15; b++) await kernel.block('pre', sine(0.3, 220, b));
    expect(w2f((await kernel.state(3))[0]!), 'the mix after 15 blocks').toBeCloseTo(1, 5);
    const post = await kernel.block('post', sine(0.3, 220, 15));
    expect(post.out[6]!.map((x, n) => x - Math.fround(sine(0.3, 220, 15)(6, n))).every((d) => d === 0), 'POST leaves a PRE track alone').toBe(true);
  });

  it('matches the float model sample by sample: both blocks of a stereo track, ramps, sag, a cabinet change, a partial mix, silence', async () => {
    kernel = await Kernel.open();
    const model = new TrackModel(cabinets(source));
    const t = 2; // voice blocks 4 and 5
    const plan: { blocks: number; s: Settings; input: (b: number) => (v: number, n: number) => number }[] = [
      { blocks: 24, s: { drive: 8, sag: 2, bias: 0.15, low: 1.4, high: 0.6, out: 0.8 }, input: (b) => stereo(0.6, b) },
      { blocks: 14, s: { drive: 8, sag: 2, bias: 0.15, low: 1.4, high: 0.6, out: 0.8, cab: 2 }, input: (b) => stereo(0.6, b) },
      { blocks: 10, s: { drive: 3, sag: 0, bias: -0.2, cab: 1, mix: 0.5 }, input: (b) => stereo(0.9, b) },
      { blocks: 160, s: { drive: 3, sag: 0, bias: -0.2, cab: 1, mix: 0.5 }, input: () => () => 0 },
      { blocks: 6, s: { drive: 3, sag: 0, bias: -0.2, cab: 1, mix: 0.5 }, input: (b) => stereo(0.4, b) },
    ];
    let sequence = 1;
    let block = 0;
    let worst = 0;
    let skipped = 0;
    for (const step of plan) {
      kernel.set(t, step.s, sequence++);
      for (let i = 0; i < step.blocks; i++, block++) {
        const input = step.input(block);
        const { out } = await kernel.block('pre', input);
        const a = Array.from({ length: N }, (_, n) => Math.fround(input(2 * t, n)));
        const b = Array.from({ length: N }, (_, n) => Math.fround(input(2 * t + 1, n)));
        const [ma, mb] = model.block(modelRecord(step.s), a, b);
        if (model.skipped) skipped++;
        for (let n = 0; n < N; n++) {
          worst = Math.max(worst, Math.abs(out[2 * t]![n]! - ma[n]!), Math.abs(out[2 * t + 1]![n]! - mb[n]!));
          expect(Number.isFinite(out[2 * t]![n]!)).toBe(true);
        }
        expect(worst, `block ${block}`).toBeLessThan(2e-5);
      }
    }
    expect(skipped, 'silent blocks after the tail are left as they are').toBeGreaterThan(30);
  });

  it('stays bounded and finite at full drive and removes a constant offset', async () => {
    kernel = await Kernel.open();
    kernel.set(0, { drive: 60 });
    let peak = 0;
    for (let b = 0; b < 40; b++) {
      const { out } = await kernel.block('pre', sine(2, 110, b));
      for (const x of [...out[0]!, ...out[1]!]) {
        expect(Number.isFinite(x)).toBe(true);
        peak = Math.max(peak, Math.abs(x));
      }
    }
    expect(peak, 'the wet signal of the stages and the cabinet').toBeLessThan(2.5);
    kernel.set(1, { drive: 1, bias: 0 });
    let tail: number[] = [];
    for (let b = 0; b < 200; b++) tail = (await kernel.block('pre', () => 0.3)).out[2]!;
    expect(Math.abs(tail.reduce((a, x) => a + x, 0) / N), 'the DC blocker').toBeLessThan(0.01);
  });

  it('sags under loud input and recovers in silence', async () => {
    kernel = await Kernel.open();
    kernel.set(0, { drive: 8, sag: 4 });
    for (let b = 0; b < 20; b++) await kernel.block('pre', sine(1, 220, b));
    const loud = w2f((await kernel.state(0))[2]!);
    for (let b = 0; b < 150; b++) await kernel.block('pre', () => 0);
    const rested = w2f((await kernel.state(0))[2]!);
    expect(loud, 'the gain under a full-scale sine').toBeLessThan(8 * 0.4);
    expect(rested, 'the gain after 100 ms of silence').toBeGreaterThan(8 * 0.95);
  });

  it('shapes the response by cabinet', async () => {
    const level = async (cab: 0 | 1 | 2, frequency: number) => {
      kernel = await Kernel.open();
      kernel.set(0, { drive: 0.05, bias: 0, cab });
      let last: number[] = [];
      for (let b = 0; b < 60; b++) last = [...last, ...(await kernel.block('pre', sine(0.5, frequency, b))).out[0]!].slice(-8 * N);
      await kernel.rig.close();
      kernel = undefined;
      return rms(last);
    };
    const open = { low: await level(0, 200), mid: await level(0, 2200), high: await level(0, 8000) };
    const box = { mid: await level(1, 2200), high: await level(1, 8000) };
    const radio = { low: await level(2, 200), high: await level(2, 8000) };
    expect(box.mid / open.mid, 'BOX: +6 dB at 2.2 kHz').toBeGreaterThan(1.6);
    expect(box.high / open.high, 'BOX: the highs cut').toBeLessThan(0.15);
    expect(radio.low / open.low, 'RADIO: the lows cut (its bandpass is -19 dB at 200 Hz)').toBeLessThan(0.15);
    expect(radio.high / open.high, 'RADIO: the highs cut').toBeLessThan(0.4);
  });

  it('crossfades a cabinet change and switches routes through dry, without a jump', async () => {
    kernel = await Kernel.open();
    kernel.set(0, { drive: 2, cab: 0 });
    const signal: number[] = [];
    for (let b = 0; b < 30; b++) signal.push(...(await kernel.block('pre', sine(0.3, 150, b))).out[0]!);
    kernel.set(0, { drive: 2, cab: 1 }, 2);
    for (let b = 30; b < 50; b++) signal.push(...(await kernel.block('pre', sine(0.3, 150, b))).out[0]!);
    const state = await kernel.state(0);
    expect(state[4], 'BOX is the cabinet now').toBe(1);
    expect(w2f(state[6]!), 'no crossfade runs').toBe(0);
    kernel.set(0, { drive: 2, cab: 1, route: 1 }, 3);
    for (let b = 50; b < 90; b++) {
      await kernel.block('pre', sine(0.3, 150, b));
      const { out } = await kernel.block('post', () => 0); // the post call sees the pre call's output in the real chain; here only its own blocks
      void out;
    }
    expect((await kernel.state(0))[3], 'the route is POST').toBe(1);
    const steps = signal.slice(1).map((x, i) => Math.abs(x - signal[i]!));
    const steady = Math.max(...steps.slice(10 * N, 29 * N));
    expect(Math.max(...steps.slice(29 * N, 40 * N)), 'the cabinet crossfade').toBeLessThan(2 * steady);
  });

  it('costs this much with all 16 tracks engaged', async () => {
    kernel = await Kernel.open();
    const cost: Record<string, number> = {};
    cost.idlePre = (await kernel.block('pre', stereo(0.3, 0))).call.instructions;
    cost.idlePost = (await kernel.block('post', stereo(0.3, 0))).call.instructions;
    const engaged = async (s: Settings, input: (b: number) => (v: number, n: number) => number, blocks: number, sequence: number) => {
      for (let t = 0; t < 16; t++) kernel!.set(t, s, sequence);
      let busy = 0;
      for (let b = 1; b <= blocks; b++) busy = (await kernel!.block('pre', input(b))).call.instructions;
      return busy;
    };
    const per = (busy: number) => (busy - cost.idlePre!) / 32;
    // a mix ramping in (the first block), then settled at full (the copy of pass 5), then a partial mix
    cost.ramp = per(await engaged({ drive: 6, sag: 2 }, (b) => stereo(0.3, b), 1, 1));
    cost.full = per(await engaged({ drive: 6, sag: 2 }, (b) => stereo(0.3, b), 19, 1));
    cost.partial = per(await engaged({ drive: 6, sag: 2, mix: 0.5 }, (b) => stereo(0.3, b), 19, 2));
    cost.mono = per(await engaged({ drive: 6, sag: 2, mix: 0.5 }, (b) => sine(0.3, 220, b), 4, 2));
    cost.crossfade = per(await engaged({ drive: 6, sag: 2, mix: 0.5, cab: 1 }, (b) => stereo(0.3, b), 1, 3));
    await engaged({ drive: 6, sag: 2, mix: 0.5, cab: 1 }, (b) => stereo(0.3, b), 10, 3); // the crossfade ends
    // silence: the first silent blocks still run (the tail), then each is left as it is
    cost.silentTail = per(await engaged({ drive: 6, sag: 2, mix: 0.5, cab: 1 }, () => () => 0, 1, 3));
    cost.silent = per(await engaged({ drive: 6, sag: 2, mix: 0.5, cab: 1 }, () => () => 0, 160, 3));
    // the other site: 16 tracks with records routed to PRE
    cost.post = ((await kernel.block('post', stereo(0.3, 0))).call.instructions - cost.idlePost!) / 32;
    cost.worst = Math.max(cost.ramp, cost.full, cost.partial, cost.crossfade);
    // Each pass of one track (both of its blocks), called on its own with the registers the work sets up; each includes its RTS.
    await engaged({ drive: 6, sag: 2, mix: 0.5 }, (b) => stereo(0.3, b), 2, 4);
    const { data } = kernel.rig;
    const regs = { I1: data._rt_state!, I3: data._rt_rec!, M4: 2, M5: 0, M6: 1, M8: 2, M10: 1, MODE1: 0x10000, L0: 0, L1: 0, L2: 0, L3: 0, L4: 0, L8: 0, L9: 0, L12: 0 };
    const pass = async (routine: string, more: Record<string, number> = {}) => (await kernel!.rig.call(routine, { ...regs, ...more })).instructions;
    const passes: Record<string, number> = {};
    passes.input = await pass('_rt_in');
    passes.stages = await pass('_rt_shape');
    passes.tilt = await pass('_rt_tilt');
    passes.cabinet = await pass('_rt_cab', { R1: 0, R2: 56, I4: data._rt_wb! });
    passes.blend = await pass('_rt_blend');
    passes.mixPartial = await pass('_rt_mix');
    kernel.rig.poke(data._rt_k_m0! / 4, f2w(1));
    kernel.rig.poke(data._rt_k_ms! / 4, 0);
    passes.mixFull = await pass('_rt_mix');
    writeFileSync(path.resolve(import.meta.dirname, '../../../../out/rattle-cost.json'), `${JSON.stringify({ ...cost, passes })}\n`);
    expect(cost.worst, 'instructions a voice block, stereo, 16 tracks (the plan allows about 1,040 cycles)').toBeLessThan(1040);
    expect(cost.silent, 'a silent block after the tail').toBeLessThan(150);
    expect(cost.idlePre, 'an idle PRE call').toBeLessThan(600);
  });

  it('publishes a staged record only when it is whole, new and its own track', async () => {
    kernel = await Kernel.open();
    const quiet = () => 0;
    const torn = record(2, { drive: 3 }, 7);
    torn[15] = (torn[15]! + 1) >>> 0;
    kernel.stage(2, torn);
    await kernel.block('pre', quiet);
    expect((await kernel.published(2))[0], 'a torn record waits').toBe(0);
    kernel.stage(2, record(2, { drive: 3 }, 7));
    await kernel.block('pre', quiet);
    expect(await kernel.published(2), 'a whole record is taken').toEqual(record(2, { drive: 3 }, 7).slice(0, 10));
    kernel.stage(2, record(2, { drive: 5 }, 7));
    await kernel.block('pre', quiet);
    expect(w2f((await kernel.published(2))[3]!), 'the same sequence is not taken again').toBe(3);
    kernel.stage(5, record(5, { drive: 4 }, 9, 6));
    await kernel.block('pre', quiet);
    expect((await kernel.published(5))[0], "a record naming another track waits").toBe(0);
    kernel.stage(2, record(2, { drive: 5, version: 0 }, 8));
    await kernel.block('pre', quiet);
    expect((await kernel.published(2))[0], 'a cleared record (version 0) is taken').toBe(8);
    for (let b = 0; b < 16; b++) await kernel.block('pre', quiet); // the mix ramps to dry (at most 15 blocks)
    const { out } = await kernel.block('pre', sine(0.3, 220, 3));
    expect(out[4]!.every((x, n) => x === Math.fround(sine(0.3, 220, 3)(4, n))), 'and resolves to zero mix').toBe(true);
    await kernel.block('post', quiet);
    kernel.stage(3, record(3, { drive: 3 }, 1));
    await kernel.block('post', quiet);
    expect((await kernel.published(3))[0], 'POST does not publish').toBe(0);
  });
});
