// RATTLE's lock codes (src/cf/lock.c, step 4f) for the device tests: a lane's 15-bit mixed-radix code, each field "unlocked" or a
// value, low byte never zero. Lane 0 (index 0) RAT and DRIVE, lane 1 (index 69) TONE and SAG, lane 2 (index 70) CAB, OUT and ROUT.

export type Locks = Partial<Record<'drive' | 'tone' | 'sag' | 'cab' | 'out' | 'rout' | 'rat', number>>;

export const LANE_INDEX = [0, 69, 70] as const;
const MAX = [16640, 16640, 311];

const f = (v: number | undefined, low = 0) => (v === undefined ? 0 : v - low + 1);

/** The code of lane `lane` for the fields of `l` it carries, or -1 when none is locked. */
export function lockCode(lane: number, l: Locks): number {
  const n =
    lane === 0
      ? f(l.rat) * 129 + f(l.drive)
      : lane === 1
        ? f(l.tone) * 129 + f(l.sag)
        : (f(l.cab) * 26 + f(l.out, -18)) * 3 + f(l.rout);
  if (!n) return -1;
  const m = n - 1;
  return (Math.floor(m / 255) << 8) | ((m % 255) + 1);
}

/** The fields of a code of lane `lane`, or null when it is no code of the lane (a stock value, -1, out of range). */
export function lockDecode(lane: number, code: number): Locks | null {
  if (code <= 0 || code > 0x7fff || !(code & 0xff)) return null;
  const n = (code >> 8) * 255 + (code & 0xff);
  if (n > MAX[lane]!) return null;
  const out: Locks = {};
  const set = (k: keyof Locks, v: number, low = 0) => {
    if (v) out[k] = v - 1 + low;
  };
  if (lane === 0) {
    set('rat', Math.floor(n / 129));
    set('drive', n % 129);
  } else if (lane === 1) {
    set('tone', Math.floor(n / 129));
    set('sag', n % 129);
  } else {
    set('rout', n % 3);
    set('out', Math.floor(n / 3) % 26, -18);
    set('cab', Math.floor(n / 78));
  }
  return out;
}
