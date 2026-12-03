/** The RATTLE record as the cook writes it, and the frame update the ColdFire sends (the layouts are in the header of src/dsp/rattle.s). */

export const f2w = (x: number) => new Uint32Array(new Float32Array([x]).buffer)[0]!;
export const w2f = (w: number | null) => new Float32Array(new Uint32Array([w ?? 0]).buffer)[0]!;

export interface Settings {
  route?: 0 | 1;
  cab?: 0 | 1 | 2;
  mix?: number;
  drive?: number;
  bias?: number;
  sag?: number;
  low?: number;
  high?: number;
  out?: number;
  /** the pre-emphasis k (record word 9): 0.5 is the first kernel's fixed value */
  pre?: number;
  version?: number;
}

/** 16 words: head, flags, mix, drive, bias, sag, (low - high) out, high out, owner, pre-emphasis k, 5 spare, tail (= head). */
export function record(track: number, s: Settings, sequence = 1, owner = track): number[] {
  const low = s.low ?? 1;
  const high = s.high ?? 1;
  const out = s.out ?? 1;
  const head = (((s.version ?? 1) << 24) | sequence) >>> 0;
  const words = [
    head,
    (s.route ?? 0) | ((s.cab ?? 0) << 1),
    f2w(s.mix ?? 1),
    f2w(s.drive ?? 2),
    f2w(s.bias ?? 0.12),
    f2w(s.sag ?? 0),
    f2w((low - high) * out),
    f2w(high * out),
    owner,
    f2w(s.pre ?? 0.5),
  ];
  return [...words, 0, 0, 0, 0, 0, head];
}

/** DRIVE 0..127 as src/cf/cook.c cooks it: the drive gain 2^(8 x - 3 x^2) and the pre-emphasis k = 0.5 - 0.38 x^2, x = DRIVE / 127
 * (finding 383, option 1); `first` is the first cooking, 2^(8 x) with k 0.5. */
export function driveCurve(drive: number, first = false): { drive: number; pre: number } {
  const x = Math.min(Math.max(drive, 0), 127) / 127;
  return first ? { drive: 2 ** (8 * x), pre: 0.5 } : { drive: 2 ** (x * (8 - 3 * x)), pre: 0.5 - 0.38 * x * x };
}

/** The seven values of a Sound, as the view shows them. */
export interface Values {
  drive: number;
  tone: number;
  sag: number;
  cab: number;
  out: number;
  rout: number;
  rat: number;
}
export const INITIAL: Values = { drive: 40, tone: 64, sag: 20, cab: 1, out: 0, rout: 0, rat: 0 };

export const FRAME_SALT = 0x2c1b3c6d;
export const FRAME_HASH = 0x9e3779b1;
/** The 7-bit check of an update's W and the 9 bits CORS << 1 | step (src/cf/follow.c rattle_frame_check, src/dsp/rattle.s). */
export const frameCheck = (w: number, body: number) => (Math.imul((w ^ (body << 23) ^ FRAME_SALT) >>> 0, FRAME_HASH) >>> 25) & 127;

/** One track's update in the frame: W (tail word 18) and P (the pad halfword), as src/cf/follow.c encodes it. */
export function frameUpdate(track: number, step: boolean, v: Values): { w: number; p: number } {
  const cors = (v.cab * 25 + v.out + 18) * 2 + v.rout;
  const body = (cors << 1) | (step ? 1 : 0);
  const w = ((v.drive << 25) | (v.tone << 18) | (v.sag << 11) | (v.rat << 4) | (track & 15)) >>> 0;
  return { w, p: ((body << 7) | frameCheck(w, body)) & 0xffff };
}
