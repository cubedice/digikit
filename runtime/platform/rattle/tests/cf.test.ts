// core/rattle's ColdFire side on the host: the cooking of the seven settings into a record (src/cf/cook.c) against the formulas in its
// header, and the control link (src/cf/link.c) over a fake core/dsp-link (tests/cf_harness.c checks the link's cases itself).
import { buildCHarness } from '@digi/test-support/c-harness';
import { describe, expect, test } from 'vitest';
import { w2f } from './record.ts';

const harness = buildCHarness({
  sources: ['runtime/platform/rattle/tests/cf_harness.c', 'runtime/platform/rattle/src/cf/cook.c'],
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

test('the control link sends spans of dirty tracks, waits while in flight, and sends again what it could not confirm', () => {
  expect(harness.run({ args: ['link'] }).lines).toEqual(['ok']);
});
