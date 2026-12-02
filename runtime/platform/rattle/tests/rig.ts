/**
 * The RATTLE kernel (src/dsp/rattle.s) on the SHARC-only rig, as the chain driver reaches it: the two hook entries called with
 * I5 = the table of the 32 voice block pointers and R15 = 32, records staged as the control link will write them.
 */
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { expect } from 'vitest';
import { applyConditionals, RawRig } from '@digi/sharc-rig-kit';
import { record, w2f, f2w, type Settings } from './record.ts';

const raw = readFileSync(path.resolve(import.meta.dirname, '../src/dsp/rattle.s'), 'utf8').replaceAll('\r\n', '\n');
/** The production kernel, and the source with the build options `defines` (RATTLE_BENCH, RATTLE_BENCH_POST). */
export const source = applyConditionals(raw, []);
export const variant = (defines: string[]) => applyConditionals(raw, defines);
/** The kernel's data object (src/dsp/rattle-l1.s): the records, the state, the work buffers and the register save. */
export const l1Source = readFileSync(path.resolve(import.meta.dirname, '../src/dsp/rattle-l1.s'), 'utf8').replaceAll('\r\n', '\n');
/** Where the device image puts it: the start of the port's dsp.l1 region (L1 block 2 below its cache). */
export const L1_DATA = 0x300000;
const PRE_NEXT = 0xb9f100;
const POST_NEXT = 0xb9f200;
const TABLE = 0x200c0000; // byte address of the 32 block pointers (free L2 above the module data)
const BLOCKS = 0x200c1000; // voice block v at BLOCKS + 0x80 v (32 floats)
/** Stand-ins for core/dsp-link's stats control words (`_dl_stctl`: on, clear generation, period) and stats window (`_dk_stats`, 104 words). */
export const STCTL = 0x200c3000;
export const STATS = 0x200c3100;
/** Stand-ins for core/dsp-link's transfer words `_dl_xid` and `_dl_cum`: the kernel publishes only when they changed (`link`). */
export const XID = 0x200c3300;
export const CUM = 0x200c3304;
export const RATE = 48_000;
export const N = 32;

export class Kernel {
  readonly rig: RawRig;
  private constructor(rig: RawRig) {
    this.rig = rig;
  }
  /**
   * The kernel of `text` (the production source by default) with its data object at `l1` (the device's place, L1 block 2, by
   * default; `null`: in the shared L2 runs with the kernel's own data); `externs` adds stand-ins for its other imports.
   */
  static async open(text = source, externs: Record<string, number> = {}, l1: number | null = L1_DATA): Promise<Kernel> {
    const rig = await RawRig.open({
      objects: [
        { text, base: 0xb90000 },
        { text: l1Source, base: 0xb98000, ...(l1 === null ? {} : { dataBase: l1 }) },
      ],
      externs: { _rt_pre_next: PRE_NEXT, _rt_post_next: POST_NEXT, _dl_stctl: STCTL, _dk_stats: STATS, _dl_xid: XID, _dl_cum: CUM, ...externs },
      returnSw: PRE_NEXT,
      breaks: [PRE_NEXT, POST_NEXT],
    });
    for (let v = 0; v < 32; v++) rig.poke(TABLE / 4 + v, BLOCKS + 0x80 * v);
    for (let i = 0; i < 3; i++) rig.poke(STCTL / 4 + i, 0); // stats off
    for (let i = 0; i < 104; i++) rig.poke(STATS / 4 + i, 0);
    rig.poke(XID / 4, 0);
    rig.poke(CUM / 4, 0);
    return new Kernel(rig);
  }
  private chunks = 0;
  /** core/dsp-link took a chunk (a write into the stage, or window 3's clear generation): the next PRE call publishes. */
  link(): void {
    this.rig.poke(CUM / 4, ++this.chunks);
  }
  /** Stage a record as the link writes it; the next PRE call publishes it. */
  set(track: number, s: Settings, sequence = 1): void {
    this.stage(track, record(track, s, sequence));
  }
  stage(slot: number, words: number[]): void {
    words.forEach((w, i) => this.rig.poke(this.rig.data._rt_stage! / 4 + 16 * slot + i, w));
    this.link();
  }
  async published(track: number): Promise<number[]> {
    return (await this.rig.peek(this.rig.data._rt_rec! / 4 + 16 * track, 10)).map((w) => w ?? 0);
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

export const sine = (amplitude: number, frequency: number, block: number) => (_v: number, n: number) =>
  amplitude * Math.sin((2 * Math.PI * frequency * (N * block + n)) / RATE);
/** A different signal in each voice block (a stereo sample: the two blocks of a track differ). */
export const stereo = (amplitude: number, block: number) => (v: number, n: number) =>
  amplitude * Math.sin((2 * Math.PI * (180 + 37 * v) * (N * block + n)) / RATE + v);
export const rms = (xs: number[]) => Math.sqrt(xs.reduce((a, x) => a + x * x, 0) / xs.length);
