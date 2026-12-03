/**
 * A float32 model of one engaged RATTLE track (src/dsp/rattle.s) at its own site, operation for operation in the kernel's order,
 * for the rig test that compares the kernel with it sample by sample. Only the decisions an engaged track makes are modelled
 * (records that come as steps, the route that of the site; a glide's motion is the rig test's own), and RECIPS and RSQRTS are taken
 * as exact, so the gain and the envelope differ from the kernel's in the last bits.
 */
import { w2f } from './record.ts';

const f = Math.fround;
const clip = (x: number, c: number) => (Math.abs(x) < c ? x : Math.sign(x) * c);

export interface ModelRecord {
  flags: number;
  mix: number;
  drive: number;
  bias: number;
  sag: number;
  w6: number;
  w7: number;
  /** the pre-emphasis k (word 9) */
  pre: number;
}

/** The cabinet coefficients (b0 b1 b2 a1 a2 each) from the `.PKHEX _rt_cabs` line of the source, where every word is twice. */
export function cabinets(source: string): number[][] {
  const hex = /\.PKHEX _rt_cabs, ([0-9a-f]+);/.exec(source)![1]!;
  const words = Array.from({ length: hex.length / 8 }, (_, i) => {
    const b = hex.slice(8 * i, 8 * i + 8);
    return parseInt(b.slice(6, 8) + b.slice(4, 6) + b.slice(2, 4) + b.slice(0, 2), 16);
  });
  return [0, 1, 2].map((c) => [0, 1, 2, 3, 4].map((k) => w2f(words[10 * c + 2 * k]!)));
}

interface Lane {
  x1: number;
  d: number;
  lp: number;
  z1: number;
  z2: number;
  dcx: number;
  z1n: number;
  z2n: number;
}
const lane = (): Lane => ({ x1: 0, d: 0, lp: 0, z1: 0, z2: 0, dcx: 0, z1n: 0, z2n: 0 });

export class TrackModel {
  mix = 0;
  env = 0;
  gain = 0;
  cab = 0;
  next = 0;
  xf = 0;
  live = false;
  /** the last block was a silent one after the tail, left as it was */
  skipped = false;
  lanes: [Lane, Lane] = [lane(), lane()];
  readonly cabs: number[][];
  constructor(cabs: number[][]) {
    this.cabs = cabs;
  }

  /** One block of the two voice blocks of the track (`step`: the record came as a step before it); returns the two output blocks. */
  block(r: ModelRecord, a: number[], b: number[], step = false): [number[], number[]] {
    const recCab = Math.min((r.flags >> 1) & 3, 2);
    if (!this.live) {
      this.lanes = [lane(), lane()];
      this.xf = 0;
      this.cab = this.next = recCab;
      this.gain = f(r.drive);
      this.live = true;
    }
    // a step: the target at the end of this block, and the drive gain at the record's; otherwise a glide of 3 % a block
    const m7 = this.mix;
    let m9 = f(r.mix);
    if (step) this.gain = f(r.drive);
    else {
      m9 = f(m7 + f(f(f(r.mix) - m7) * f(0.03)));
      if (Math.abs(f(f(r.mix) - m9)) < 0.00048828125) m9 = f(r.mix);
    }
    this.mix = m9;
    const ms = f(f(m9 - m7) * 0.03125);
    let x3 = this.xf;
    if (x3 === 0 && recCab !== this.cab) {
      this.next = recCab;
      for (const l of this.lanes) l.z1n = l.z2n = 0;
    }
    let x4 = Math.min(f(x3 + 0.125), 1);
    if (recCab === this.cab && x3 === 0) x4 = 0;
    const xs = f(f(x4 - x3) * 0.03125);
    // the kernel ORs the input words without their sign bits: +0 and -0 are silent
    const silent = [...a, ...b].every((x) => x === 0);
    const quiet =
      x4 === 0 && this.lanes.every((l) => Math.max(Math.abs(l.x1), Math.abs(l.d), Math.abs(l.lp), Math.abs(l.z1), Math.abs(l.z2)) < 1e-7);
    let pk2 = 0;
    let out: [number[], number[]] = [a.slice(), b.slice()];
    this.skipped = silent && quiet;
    if (!this.skipped) {
      // the drive gain moves only on a block that is processed: a silent one leaves it as it is
      const d = f(f(f(r.sag) * this.env) + 1);
      const g = f(f(f(f(f(1 / d) * f(r.drive)) - this.gain) * 0.5) + this.gain);
      this.gain = g;
      const sg = f(g * f(0.70710677));
      const kg = f(sg * f(r.pre));
      const G1 = f(sg + kg);
      const G2 = -kg;
      const B = f(f(r.bias) * f(0.70710677));
      const C = f(0.70710677);
      const th = f(f(r.w7) * f(1.41421356));
      const tld = f(f(r.w6) * f(1.41421356));
      const c1 = f(0.9124429);
      const R = f(0.995);
      const aT = f(0.0875571);
      const run = (l: Lane, x: number[]) => {
        const w: number[] = [];
        const wn: number[] = [];
        const [b0, b1, b2, a1, a2] = this.cabs[this.cab]!;
        const [n0, n1, n2, na1, na2] = this.cabs[this.next]!;
        for (let n = 0; n < x.length; n++) {
          const xn = f(x[n]!);
          pk2 = Math.max(pk2, f(xn * xn));
          const t = f(f(f(xn * G1) + f(l.x1 * G2)) + B);
          l.x1 = xn;
          const q = clip(t, C);
          const y1 = f(q * f(1.5 - f(q * q)));
          const q2 = clip(f(y1 + B), C);
          const y = f(q2 * f(1.5 - f(q2 * q2)));
          const dn = f(f(y - l.dcx) + f(R * l.d));
          l.dcx = y;
          l.d = dn;
          l.lp = f(f(c1 * l.lp) + f(aT * dn));
          const v = f(f(th * dn) + f(tld * l.lp));
          const yc = f(f(f(b0!) * v) + l.z1);
          l.z1 = f(f(f(f(b1!) * v) + l.z2) - f(f(a1!) * yc));
          l.z2 = f(f(f(b2!) * v) - f(f(a2!) * yc));
          w.push(yc);
          if (x4 !== 0) {
            const yn = f(f(f(n0!) * v) + l.z1n);
            l.z1n = f(f(f(f(n1!) * v) + l.z2n) - f(f(na1!) * yn));
            l.z2n = f(f(f(n2!) * v) - f(f(na2!) * yn));
            wn.push(yn);
          }
        }
        if (x4 !== 0) {
          let xf = x3;
          for (let n = 0; n < w.length; n++) {
            w[n] = f(w[n]! + f(f(wn[n]! - w[n]!) * xf));
            xf = f(xf + xs);
          }
        }
        return w;
      };
      const wa = run(this.lanes[0], a);
      const wb = run(this.lanes[1], b);
      if (ms === 0 && m7 === 1) out = [wa, wb];
      else {
        let m = m7;
        const oa: number[] = [];
        const ob: number[] = [];
        for (let n = 0; n < a.length; n++) {
          oa.push(f(f(a[n]!) - f(f(f(a[n]!) - wa[n]!) * m)));
          ob.push(f(f(b[n]!) - f(f(f(b[n]!) - wb[n]!) * m)));
          m = f(m + ms);
        }
        out = [oa, ob];
      }
    }
    this.env = Math.max(f(this.env * f(0.97)), f(Math.sqrt(pk2)));
    this.xf = x4;
    if (x4 >= 1) {
      this.cab = this.next;
      for (const l of this.lanes) {
        l.z1 = l.z1n;
        l.z2 = l.z2n;
      }
      this.xf = 0;
    }
    return out;
  }
}
