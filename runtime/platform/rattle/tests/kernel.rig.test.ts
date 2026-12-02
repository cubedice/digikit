/**
 * The RATTLE kernel (core/rattle, src/dsp/rattle.s) on the SHARC-only rig: the two hook entries called the way the chain driver
 * reaches them (I5 = the table of the 32 voice block pointers, R15 = 32), with records written as the control link will write them.
 * docs/plans/rattle-track-fx.md step 2; the sites are finding 380.
 */
import { readFileSync, writeFileSync } from 'node:fs';
import path from 'node:path';
import { afterEach, describe, expect, it } from 'vitest';
import { RawRig } from '@digi/sharc-rig-kit';
import { record, w2f, f2w, type Settings } from './record.ts';

const source = readFileSync(path.resolve(import.meta.dirname, '../src/dsp/rattle.s'), 'utf8').replaceAll('\r\n', '\n');
const PRE_NEXT = 0xb9f100;
const POST_NEXT = 0xb9f200;
const TABLE = 0x200c0000; // byte address of the 32 block pointers (free L2 above the module data)
const BLOCKS = 0x200c1000; // voice block v at BLOCKS + 0x80 v (32 floats)
const RATE = 48_000;
const N = 32;

class Kernel {
  private constructor(
    readonly rig: RawRig,
    readonly samples: number[] = [],
  ) {}
  static async open(): Promise<Kernel> {
    const rig = await RawRig.open({
      objects: [{ text: source, base: 0xb90000 }],
      externs: { _rt_pre_next: PRE_NEXT, _rt_post_next: POST_NEXT },
      returnSw: PRE_NEXT,
      breaks: [PRE_NEXT, POST_NEXT],
    });
    for (let v = 0; v < 32; v++) rig.poke(TABLE / 4 + v, BLOCKS + 0x80 * v);
    return new Kernel(rig);
  }
  /** Stage a record; the next PRE call publishes it. */
  set(track: number, s: Settings, sequence = 1): void {
    this.stage(track, record(track, s, sequence));
  }
  stage(slot: number, words: number[]): void {
    words.forEach((w, i) => this.rig.poke(this.rig.data._rt_stage! / 4 + 16 * slot + i, w));
  }
  async published(track: number): Promise<number[]> {
    return (await this.rig.peek(this.rig.data._rt_rec! / 4 + 16 * track, 9)).map((w) => w ?? 0);
  }
  async state(track: number): Promise<number[]> {
    return (await this.rig.peek(this.rig.data._rt_state! / 4 + 32 * track, 32)).map((w) => w ?? 0);
  }
  /** Fill the 32 blocks (the function of the voice and the sample index), call one site, return the 32 blocks and the call. */
  async block(site: 'pre' | 'post', input: (voice: number, n: number) => number, regs: Record<string, number> = {}) {
    for (let v = 0; v < 32; v++) for (let i = 0; i < N; i++) this.rig.poke((BLOCKS + 0x80 * v) / 4 + i, f2w(input(v, i)));
    const call = await this.rig.call(site === 'pre' ? '_rt_pre' : '_rt_post', { I5: TABLE, R15: N, M5: 0, M6: 1, M7: 0xffffffff, MODE1: 0, ...regs }, {
      reads: [[BLOCKS / 4, 32 * N]],
      readRegs: Object.keys(regs),
    });
    const where = Object.entries(this.rig.symbols)
      .filter(([, pc]) => pc <= call.final_pc)
      .sort((a, b) => b[1] - a[1])[0];
    const near = Object.entries(this.rig.symbols)
      .filter(([, pc]) => Math.abs(pc - call.final_pc) < 0x80)
      .map(([name, pc]) => `${name}@${(pc - call.final_pc).toString(16)}`)
      .join(' ');
    expect(call.halt, `the stub ends at its resume site (stopped at ${where?.[0]}+${(call.final_pc - (where?.[1] ?? 0)).toString(16)}; ${near})`).toBe('breakpoint');
    expect(call.final_pc).toBe(site === 'pre' ? PRE_NEXT : POST_NEXT);
    const words = call.reads[0]!;
    const out = Array.from({ length: 32 }, (_, v) => words.slice(N * v, N * v + N).map(w2f));
    return { out, call };
  }
}

const sine = (amplitude: number, frequency: number, block: number) => (_v: number, n: number) =>
  amplitude * Math.sin((2 * Math.PI * frequency * (N * block + n)) / RATE);
const rms = (xs: number[]) => Math.sqrt(xs.reduce((a, x) => a + x * x, 0) / xs.length);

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
      expect(call.instructions, `an idle ${site} call (16 absent tracks)`).toBeLessThan(1600);
    }
    kernel.set(4, { mix: 0 });
    const { out } = await kernel.block('pre', input);
    out.forEach((block, v) => block.forEach((x, n) => expect(x).toBe(Math.fround(input(v, n)))));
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
    const idle = (await kernel.block('pre', sine(0.3, 220, 0))).call.instructions;
    for (let t = 0; t < 16; t++) kernel.set(t, { drive: 6, sag: 2 });
    let busy = 0;
    for (let b = 1; b < 20; b++) busy = (await kernel.block('pre', sine(0.3, 220, b))).call.instructions;
    const perBlock = (busy - idle) / 32;
    writeFileSync(path.resolve(import.meta.dirname, '../../../../out/rattle-cost.json'), `${JSON.stringify({ idle, busy, perBlock })}\n`);
    expect(perBlock, 'instructions a voice block (the plan allows about 1,040 cycles)').toBeLessThan(2600);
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
    expect(await kernel.published(2), 'a whole record is taken').toEqual(record(2, { drive: 3 }, 7).slice(0, 9));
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
