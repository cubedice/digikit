// core/rattle's ColdFire side on the host: the cooking model of the seven settings into a record (src/cf/cook.c, which the SHARC's
// cook equals: tests/follow.rig.test.ts) against the formulas in its header, the DSP following the Sound (src/cf/follow.c: the frame
// update, the copy and due clients, the UI pass, the tail writer; tests/cf_harness.c checks its cases itself), the values with every
// Sound (src/cf/store.c through core/copy-watch's and core/sound-watch's dispatch, checked in the harness too), and the model of the
// view's controls (src/cf/controls.c).
import { buildCHarness } from '@digi/test-support/c-harness';
import { describe, expect, test } from 'vitest';
import { frameUpdate, w2f } from './record.ts';

const harness = buildCHarness({
  sources: ['runtime/platform/rattle/tests/cf_harness.c', 'runtime/platform/rattle/src/cf/cook.c', 'runtime/platform/rattle/src/cf/controls.c'],
  includes: ['runtime/platform/rattle/src/cf'],
  optimize: '-O2',
});

/** The makeup gain at DRIVE 0, 16, ..., 128 in dB (cook.c's rt_makeup, findings 382 and 383). */
const MAKEUP = [-5.6, -10.4, -13.1, -14.1, -14.4, -14.6, -14.7, -14.7, -14.7];

function makeupDb(drive: number): number {
  const d = Math.min(drive, 127);
  const k = d >> 4;
  return MAKEUP[k]! + ((d & 15) / 16) * (MAKEUP[k + 1]! - MAKEUP[k]!);
}

interface Case {
  drive: number;
  tone: number;
  sag: number;
  cab: number;
  out: number;
  rout: number;
  rat: number;
  on: boolean;
  pattern: number;
  track: number;
  seq: number;
}

function cook(c: Case): number[] {
  const line = [c.drive, c.tone, c.sag, c.cab, c.out, c.rout, c.rat, c.on ? 1 : 0, c.pattern, c.track, c.seq].join(' ');
  const [out] = harness.run({ args: ['cook'], input: [line] }).lines;
  return out!.split(' ').map((h) => parseInt(h, 16));
}

/** The record the header of cook.c describes, as floats where the record has floats. */
function expected(c: Case) {
  const drive = Math.min(c.drive, 127);
  const x = drive / 127;
  const t = Math.max(-1, Math.min(1, (Math.min(c.tone, 127) - 64) / 63));
  const high = 2 ** (1.5 * t);
  const low = 2 ** -t;
  const out = Math.max(-18, Math.min(6, c.out));
  const gain = 2 ** ((out + makeupDb(drive)) / (20 * Math.log10(2)));
  return {
    flags: (c.rout & 1) | ((c.cab > 2 ? 1 : c.cab) << 1),
    mix: Math.min(c.rat, 127) / 127,
    drive: 2 ** (x * (8 - 3 * x)),
    pre: 0.5 - 0.38 * x * x,
    bias: 0.12,
    sag: (8 * Math.min(c.sag, 127)) / 127,
    lowMinusHigh: (low - high) * gain,
    high: high * gain,
  };
}

const close = (got: number, want: number) => expect(Math.abs(got - want)).toBeLessThanOrEqual(3e-4 * Math.abs(want) + 1e-7);

const base: Case = { drive: 40, tone: 64, sag: 20, cab: 1, out: 0, rout: 0, rat: 0, on: true, pattern: 3, track: 0, seq: 1 };

describe('cooking', () => {
  test.each<[string, Partial<Case>]>([
    ['the initial values', {}],
    ['dark, full sag, RADIO, POST, OUT below its range', { drive: 127, tone: 0, sag: 127, cab: 2, out: -30, rout: 1, rat: 127, track: 7, seq: 5 }],
    ['bright, no drive, OPEN, OUT at its top', { drive: 0, tone: 127, sag: 0, cab: 0, out: 6, rat: 64, pattern: 127, track: 15, seq: 0xffffff }],
    ['every value past its range', { drive: 200, tone: 200, sag: 200, cab: 9, out: 100, rout: 3, rat: 200, pattern: 1, track: 2, seq: 7 }],
  ])('%s', (_name, change) => {
    const c = { ...base, ...change };
    const rec = cook(c);
    const want = expected(c);
    const head = ((1 << 24) | (c.seq & 0xffffff)) >>> 0;
    expect(rec[0]).toBe(head);
    expect(rec[15]).toBe(head);
    expect(rec[1]).toBe(want.flags);
    close(w2f(rec[2]!), want.mix);
    close(w2f(rec[3]!), want.drive);
    close(w2f(rec[4]!), want.bias);
    close(w2f(rec[5]!), want.sag);
    close(w2f(rec[6]!), want.lowMinusHigh);
    close(w2f(rec[7]!), want.high);
    expect(rec[8]).toBe(((c.pattern << 8) | c.track) >>> 0);
    close(w2f(rec[9]!), want.pre);
    expect(rec.slice(10, 15)).toEqual([0, 0, 0, 0, 0]);
  });

  test('a cleared track is version 0 with its owner and nothing else', () => {
    const rec = cook({ ...base, on: false, rat: 100, pattern: 9, track: 4, seq: 3 });
    expect(rec).toEqual([3, 0, 0, 0, 0, 0, 0, 0, (9 << 8) | 4, 0, 0, 0, 0, 0, 0, 3]);
  });

  test('at TONE 64 the tone is flat and the wet gain is OUT plus the makeup of the DRIVE', () => {
    for (const drive of [0, 8, 40, 64, 127]) {
      const rec = cook({ ...base, drive, out: -6 });
      expect(w2f(rec[6]!)).toBe(0);
      close(20 * Math.log10(w2f(rec[7]!)), -6 + makeupDb(drive));
    }
  });

  test('the makeup falls with the drive and settles once the stages saturate', () => {
    for (let k = 1; k < MAKEUP.length; k++) expect(MAKEUP[k]!).toBeLessThanOrEqual(MAKEUP[k - 1]!);
    expect(MAKEUP[8]! - MAKEUP[3]!).toBeGreaterThan(-1);
  });

  test('2^x is within 2e-4 of exact over the range the cooking uses', () => {
    const xs = Array.from({ length: 70 }, (_, i) => -12 + i * 0.37);
    const lines = harness.run({ args: ['exp2'], input: xs.map(String) }).lines;
    for (const l of lines) {
      const [x, y] = l.split(' ').map(Number);
      expect(Math.abs(y! / 2 ** x! - 1)).toBeLessThan(2e-4);
    }
  });
});

test('the DSP follows the Sound: boot, a queued switch, copies, steps before glides, the due client, edits, loads (follow.c, step 4e)', () => {
  expect(harness.run({ args: ['follow'] }).lines).toEqual(['ok']);
});

test("the frame update's encoding is the rig's (record.ts frameUpdate), every control at its edges", () => {
  const rows: number[][] = [];
  for (const drive of [0, 1, 64, 127])
    for (const tone of [0, 64, 127])
      for (const cab of [0, 1, 2])
        for (const out of [-18, 0, 6])
          for (const rout of [0, 1]) rows.push([(drive + tone) & 15, (drive >> 1) & 1, drive, tone, 127 - drive, cab, out, rout, tone, 1]);
  const lines = harness.run({ args: ['encode'], input: rows.map((r) => r.join(' ')) }).lines;
  for (const [i, r] of rows.entries()) {
    const [track, step, drive, tone, sag, cab, out, rout, rat] = r as [number, number, number, number, number, number, number, number, number];
    const { w, p } = frameUpdate(track, step === 1, { drive, tone, sag, cab, out, rout, rat });
    expect(lines[i], JSON.stringify(r)).toBe(`${w.toString(16).padStart(8, '0')} ${p.toString(16).padStart(4, '0')}`);
  }
});

test('every Sound keeps its values: slots, sealed temporaries, copies, fills, init, loads, a type change keeps them (store.c, step 4c)', () => {
  expect(harness.run({ args: ['store'] }).lines).toEqual(['ok']);
});

// The values on the card (src/cf/card.c, step 4d), checked in the harness: the Sound record's payload and its codec, the kit record's
// RTKT and the pool's RTPL with their seals, the +Drive preset's trailer RTPR across a write and a read, the working copy two seconds
// after an edit.
test('the values on the card: payload, kit and pool entries, the preset trailer, the working copy (card.c, step 4d)', () => {
  expect(harness.run({ args: ['card'] }).lines).toEqual(['ok']);
});

// The parameter locks (src/cf/lock.c, step 4f), checked in the harness: the lane codes of every field combination, the due event's
// locks, both lane writers with RATTLE's lanes as unused entries, RTLK sparse and dense and its rebuild (a stale entry, a taken
// position, a refused CRC), the capacity of 48 dense lanes, the preset save of a held trig, and the due client's notes, trigless
// locks and edits over a lock.
test('parameter locks: codes, lane writers, RTLK and the rebuild, capacity, the snapshot, the due client (lock.c, step 4f)', () => {
  expect(harness.run({ args: ['lock'] }).lines).toEqual(['ok']);
});

// The controls of the RATTLE view (src/cf/controls.c): what the Track FX cell and the detail view show and change (step 3).
describe('controls', () => {
  const controls = (input: string[]) => harness.run({ args: ['controls'], input }).lines;
  const [DRIVE, TONE, SAG, CAB, OUT, ROUT, NONE, RAT] = [0, 1, 2, 3, 4, 5, 6, 7];

  test('the cells A to H, their ranges and the initial values of the plan', () => {
    expect(controls([0, 1, 2, 3, 4, 5, 6, 7].map((c) => `c ${c}`))).toEqual([
      'DRIVE 0 127 40 1',
      'TONE 0 127 64 1',
      'SAG 0 127 20 1',
      'CAB 0 2 1 2',
      'OUT -18 6 0 1',
      'ROUT 0 1 0 2',
      '- 0 0 0 0',
      'RAT 0 127 0 1',
    ]);
    // DRIVE 40, TONE 64, SAG 20, CAB BOX, OUT 0 dB, ROUT PRE, RAT 0, RATTLE_ON, and the pattern given
    expect(controls(['d 5'])).toEqual(['40 64 20 1 0 0 0 1 5']);
  });

  test('a turn moves a knob by its steps within its range and a choice by one step', () => {
    const turn = (cell: number, value: number, steps: number) => Number(controls([`t ${cell} ${value} ${steps}`])[0]);
    expect(turn(RAT, 0, 5)).toBe(5);
    expect(turn(RAT, 120, 16)).toBe(127);
    expect(turn(RAT, 3, -8)).toBe(0);
    expect(turn(DRIVE, 40, -4)).toBe(36);
    expect(turn(OUT, 0, 9)).toBe(6);
    expect(turn(OUT, 0, -30)).toBe(-18);
    expect(turn(CAB, 1, 3), 'a fast turn of a choice is one step').toBe(2);
    expect(turn(CAB, 1, -1)).toBe(0);
    expect(turn(CAB, 2, 1)).toBe(2);
    expect(turn(ROUT, 0, 2)).toBe(1);
    expect(turn(ROUT, 1, 0)).toBe(1);
    expect(turn(NONE, 0, 5), 'G has no control').toBe(0);
    expect(turn(SAG, 20, 0)).toBe(20);
  });

  test('put stores a value limited to its range, and get reads it back', () => {
    expect(controls(['p 0 200', 'p 4 -30', 'p 4 3', 'p 3 9', 'p 7 99', 'p 1 0', 'p 6 5'])).toEqual([
      '127 127',
      '-18 -18',
      '3 3',
      '2 2',
      '99 99',
      '0 0',
      '0 0',
    ]);
  });

  test('the texts of the values', () => {
    expect(
      controls([`x ${CAB} 0`, `x ${CAB} 1`, `x ${CAB} 2`, `x ${ROUT} 0`, `x ${ROUT} 1`, `x ${OUT} 3`, `x ${OUT} 0`, `x ${OUT} -18`, `x ${RAT} 127`, `x ${TONE} 64`]),
    ).toEqual(['OPEN', 'BOX', 'RADIO', 'PRE', 'POST', '+3', '0', '-18', '127', '64']);
  });
});
