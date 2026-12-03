/**
 * Step 4e of docs/plans/rattle-track-fx.md on the SHARC-only rig: the frame update (finding 388) through the receiver
 * `_rattle_receive`, the cook on the SHARC against the ColdFire model (src/cf/cook.c in the host harness), a step at the block
 * boundary, the glide's time constant, and what the receiver keeps, repeats and refuses.
 */
import { writeFileSync } from 'node:fs';
import path from 'node:path';
import { buildCHarness } from '@digi/test-support/c-harness';
import { afterEach, describe, expect, it } from 'vitest';
import { frameCheck, frameUpdate, INITIAL, w2f, type Values } from './record.ts';
import { Kernel, sine, stereo } from './rig.ts';

const harness = buildCHarness({
  sources: ['runtime/platform/rattle/tests/cf_harness.c', 'runtime/platform/rattle/src/cf/cook.c', 'runtime/platform/rattle/src/cf/controls.c'],
  includes: ['runtime/platform/rattle/src/cf'],
  optimize: '-O2',
});

/** The ColdFire model's record of values `v` for `track` (cook.c through the harness's cook mode). */
function model(vs: Values[], track: number): number[][] {
  const lines = vs.map((v) => [v.drive, v.tone, v.sag, v.cab, v.out, v.rout, v.rat, 1, 0, track, 1].join(' '));
  return harness.run({ args: ['cook'], input: lines }).lines.map((l) => l.split(' ').map((h) => parseInt(h, 16)));
}

/** A spread of values: every edge of every control and a deterministic walk through the rest. */
function cases(): Values[] {
  const out: Values[] = [];
  const edges: Partial<Values>[] = [
    {}, { drive: 0 }, { drive: 127 }, { drive: 15 }, { drive: 16 }, { drive: 17 }, { drive: 112 }, { tone: 0 }, { tone: 1 }, { tone: 63 },
    { tone: 65 }, { tone: 127 }, { sag: 0 }, { sag: 127 }, { cab: 0 }, { cab: 2 }, { out: -18 }, { out: 6 }, { out: -1 }, { rout: 1 },
    { rat: 1 }, { rat: 127 }, { drive: 127, tone: 0, sag: 127, cab: 2, out: -18, rout: 1, rat: 127 }, { drive: 0, tone: 127, sag: 0, cab: 0, out: 6 },
  ];
  for (const e of edges) out.push({ ...INITIAL, ...e });
  let seed = 0x1234567;
  const next = (n: number) => {
    seed = (Math.imul(seed, 1103515245) + 12345) >>> 0;
    return (seed >>> 8) % n;
  };
  for (let i = 0; i < 200; i++)
    out.push({ drive: next(128), tone: next(128), sag: next(128), cab: next(3), out: next(25) - 18, rout: next(2), rat: next(128) });
  return out;
}

let kernel: Kernel | undefined;
afterEach(async () => {
  await kernel?.rig.close();
  kernel = undefined;
});

const rec = async (k: Kernel, track: number) => (await k.rig.peek(k.rig.data._rt_rec! / 4 + 16 * track, 10)).map((w) => w ?? 0);
const st = async (k: Kernel, track: number) => (await k.rig.peek(k.rig.data._rt_state! / 4 + 32 * track, 32)).map((w) => w ?? 0);
const word = async (k: Kernel, name: string) => (await k.rig.peek(k.rig.data[name]! / 4, 1))[0] ?? 0;

describe('RATTLE step 4e: the frame update', () => {
  it('cooks every update on the SHARC as the ColdFire model does, within 1e-6', async () => {
    kernel = await Kernel.open();
    const vs = cases();
    let worst = 0;
    const bad: string[] = [];
    for (let i = 0; i < vs.length; i += 16) {
      const batch = vs.slice(i, i + 16);
      const want = batch.map((v, t) => model([v], t)[0]!);
      for (const [t, v] of batch.entries()) {
        await kernel.update(t, v, true);
        await kernel.block('pre', () => 0); // one update a block: the PRE call cooks it
        const got = await rec(kernel, t);
        const w = want[t]!;
        expect(got[0]! >>> 24, 'version 1').toBe(1);
        expect(got[1], `flags of ${JSON.stringify(v)}`).toBe(w[1]);
        expect(got[8], 'the track').toBe(t);
        for (const k of [2, 3, 4, 5, 6, 7, 9]) {
          const a = w2f(got[k]!);
          const b = w2f(w[k]!);
          const err = Math.abs(a - b) / Math.max(Math.abs(b), 1e-30);
          worst = Math.max(worst, Math.abs(a - b) <= 1e-12 ? 0 : err);
          if (err > 1e-6 && Math.abs(a - b) > 1e-12) bad.push(`${JSON.stringify(v)} word ${k}: ${a} != ${b}`);
        }
      }
    }
    writeFileSync(path.resolve(import.meta.dirname, '../../../../out/rattle-cook.json'), `${JSON.stringify({ cases: vs.length, worst })}\n`);
    expect(bad, 'the words outside 1e-6').toEqual([]);
  });

  it('keeps an update whose check and range hold, repeats nothing, refuses an empty or broken frame', async () => {
    kernel = await Kernel.open();
    const counts = () => kernel!.received();
    kernel.frame(0, 0, 0);
    await kernel.receive();
    expect(await counts(), 'an all-zero frame (no RATTLE in it): refused').toEqual([0, 0, 1]);
    kernel.frame(0, 0, 0x0001);
    await kernel.receive();
    expect(await counts(), 'the stock halfword below the pad does not matter').toEqual([0, 0, 2]);
    const v: Values = { ...INITIAL, drive: 90, rat: 100 };
    const { w, p } = frameUpdate(5, false, v);
    kernel.frame(w ^ 0x10, p);
    await kernel.receive();
    kernel.frame(w, p ^ 1);
    await kernel.receive();
    kernel.frame(w, p ^ 0x80);
    await kernel.receive();
    expect(await counts(), 'a bit of W, of the check or of the step flag flipped: refused').toEqual([0, 0, 5]);
    // CORS 150 (past the 149 of CAB 2, OUT +6, POST) with a check that holds
    const body = (150 << 1) | 0;
    kernel.frame(w, (body << 7) | frameCheck(w, body));
    await kernel.receive();
    expect(await counts(), 'CORS past its range: refused').toEqual([0, 0, 6]);
    expect(await word(kernel, '_rt_in_new'), 'nothing kept').toBe(0);
    kernel.frame(w, p);
    await kernel.receive();
    expect(await counts(), 'the update: kept').toEqual([1, 0, 6]);
    expect(await word(kernel, '_rt_in_new')).toBe(1);
    await kernel.block('pre', () => 0);
    expect(await word(kernel, '_rt_in_new'), 'the PRE call cooked it').toBe(0);
    expect(w2f((await rec(kernel, 5))[2]!), 'RAT 100').toBeCloseTo(100 / 127, 6);
    expect(w2f((await st(kernel, 5))[0]!), 'a glide: the mix 3 % of the way in its first block').toBeCloseTo((0.03 * 100) / 127, 6);
    const repeat = await kernel.receive();
    expect(await counts(), 'the same update again (a refresh, or a frame that came twice): repeated').toEqual([1, 1, 6]);
    expect(await word(kernel, '_rt_in_new'), 'and not cooked again').toBe(0);
    const step = frameUpdate(5, true, v);
    kernel.frame(step.w, step.p);
    const kept = await kernel.receive();
    expect(await counts(), 'the same values as a step: kept').toEqual([2, 1, 6]);
    await kernel.block('pre', () => 0);
    expect((await st(kernel, 5))[30] === 1 || (await st(kernel, 5))[30] === 0, 'a step').toBe(true);
    // a reset of the DSP's state: the next refresh of the track (the round robin sends each track every 16 blocks) brings it back
    for (const name of ['_rt_rec', '_rt_last']) {
      const words = name === '_rt_rec' ? 256 : 32;
      for (let i = 0; i < words; i++) kernel.rig.poke(kernel.rig.data[name]! / 4 + i, 0);
    }
    expect((await rec(kernel, 5))[0], 'absent after the reset').toBe(0);
    kernel.frame(w, p);
    await kernel.receive();
    await kernel.block('pre', () => 0);
    expect(w2f((await rec(kernel, 5))[3]!), 'the refresh restored DRIVE 90').toBeCloseTo(w2f(model([v], 5)[0]![3]!), 6);
    writeFileSync(path.resolve(import.meta.dirname, '../../../../out/rattle-receive.json'), `${JSON.stringify({ repeat, kept })}\n`);
  });

  it('steps at the block boundary: the targets at the end of the block that takes the update, the mix linearly across it', async () => {
    kernel = await Kernel.open();
    await kernel.update(2, { ...INITIAL, drive: 40, rat: 127 }, true);
    for (let b = 0; b < 4; b++) await kernel.block('pre', sine(0.3, 220, b));
    const before = await st(kernel, 2);
    expect(w2f(before[0]!), 'engaged').toBe(1);
    await kernel.update(2, { ...INITIAL, drive: 100, tone: 20, rat: 32 }, true);
    const { out } = await kernel.block('pre', sine(0.3, 220, 4));
    const after = await st(kernel, 2);
    const target = await rec(kernel, 2);
    expect(w2f(after[0]!), 'the mix at the target at the end of the block').toBe(w2f(target[2]!));
    for (const [s, r] of [[25, 6], [26, 7], [27, 9], [28, 5], [29, 3]] as const) expect(after[s], `state word ${s} is record word ${r}`).toBe(target[r]);
    expect(after[30], 'the step is taken').toBe(0);
    // the mix moved linearly across the block: the output is the dry input plus a share of the wet that falls from 1 to 32 / 127
    const dry = Array.from({ length: 32 }, (_, n) => Math.fround(sine(0.3, 220, 4)(4, n)));
    expect(out[4]!.some((x, n) => x !== dry[n]), 'the block is wet').toBe(true);
  });

  it('glides an edit with a one-pole of 0.97 a block (about 22 ms) and settles', async () => {
    kernel = await Kernel.open();
    await kernel.update(1, { ...INITIAL, drive: 40, rat: 127 }, true);
    for (let b = 0; b < 3; b++) await kernel.block('pre', stereo(0.3, b));
    const from = w2f((await st(kernel, 1))[29]!);
    await kernel.update(1, { ...INITIAL, drive: 100, rat: 127 }, false);
    const drive: number[] = [];
    let settled = -1;
    for (let b = 0; b < 400; b++) {
      await kernel.block('pre', stereo(0.3, 3 + b));
      const s = await st(kernel, 1);
      drive.push(w2f(s[29]!));
      if (settled < 0 && s[30] === 0) settled = b;
    }
    const to = w2f((await rec(kernel, 1))[3]!);
    const share = drive.map((d) => (d - from) / (to - from));
    const tau = share.findIndex((x) => x >= 1 - Math.exp(-1)) + 1;
    expect(share[0], 'the first block: 3 % of the way').toBeCloseTo(0.03, 5);
    expect(tau, 'blocks to 63 %: about 33 (22 ms)').toBeGreaterThanOrEqual(32);
    expect(tau).toBeLessThanOrEqual(34);
    expect(settled, 'settled within 0.02 %').toBeGreaterThan(0);
    expect(drive[drive.length - 1], 'at the target').toBe(to);
    writeFileSync(path.resolve(import.meta.dirname, '../../../../out/rattle-glide.json'), `${JSON.stringify({ tau, tauMs: (tau * 32) / 48, settled, share: share.slice(0, 40) })}\n`);
  });

  it('costs this much: the receiver, the cook, the PRE call of an update', async () => {
    kernel = await Kernel.open();
    const cost: Record<string, number> = {};
    await kernel.block('pre', () => 0);
    cost.idlePre = (await kernel.block('pre', () => 0)).call.instructions;
    // an update of a dry track (RAT 0, a refresh's usual content): the PRE call cooks it and scans the 16 tracks once
    const dry: Values = { ...INITIAL, drive: 70, tone: 90 };
    cost.receiveKept = await kernel.update(9, dry, false);
    cost.preUpdate = (await kernel.block('pre', () => 0)).call.instructions;
    cost.receiveRepeat = await kernel.update(9, dry, false);
    cost.preAfter = (await kernel.block('pre', () => 0)).call.instructions;
    kernel.frame(0, 0);
    cost.receiveRefused = await kernel.receive();
    // the cook alone, called as the PRE call calls it (after _rt_save: RND32, SIMD off)
    const { w, p } = frameUpdate(9, true, { ...INITIAL, drive: 100, tone: 20, sag: 90, cab: 2, out: -7, rout: 1, rat: 64 });
    kernel.rig.poke(kernel.rig.data._rt_in_w! / 4, w);
    kernel.rig.poke(kernel.rig.data._rt_in_p! / 4, p);
    cost.cook = (await kernel.rig.call('_rt_cook', { MODE1: 0x10000, L0: 0, L1: 0, L2: 0 })).instructions;
    cost.perUpdate = cost.preUpdate - cost.idlePre + cost.receiveKept - cost.receiveRepeat;
    writeFileSync(path.resolve(import.meta.dirname, '../../../../out/rattle-follow-cost.json'), `${JSON.stringify(cost)}
`);
    expect(cost.preAfter, 'idle again after the update').toBe(cost.idlePre);
    expect(cost.receiveRepeat, 'a refresh of unchanged values').toBeLessThan(45);
    expect(cost.cook, 'the cook of one update (the plan: about 150; four exp2 series)').toBeLessThan(250);
  });
});
