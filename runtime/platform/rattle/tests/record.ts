/** The RATTLE record as the control link stages it (the layout is in the header of src/dsp/rattle.s). */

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
  version?: number;
}

/** 16 words: head, flags, mix, drive, bias, sag, (low - high) out, high out, owner, 6 spare, tail (= head). */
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
  ];
  return [...words, 0, 0, 0, 0, 0, 0, head];
}
