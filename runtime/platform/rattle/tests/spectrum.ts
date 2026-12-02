/** Spectra for the RATTLE aliasing measurements (finding 383): the power of each bin, and the aliased power of a sine against it. */

/** The power of each bin 0..n/2 of a real signal of a power-of-two length (iterative radix-2 FFT). */
export function power(x: ArrayLike<number>): number[] {
  const n = x.length;
  const re = Array.from(x);
  const im = Array.from({ length: n }, () => 0);
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) [re[i], re[j]] = [re[j]!, re[i]!];
  }
  for (let len = 2; len <= n; len <<= 1) {
    const angle = (-2 * Math.PI) / len;
    for (let i = 0; i < n; i += len) {
      for (let k = 0; k < len / 2; k++) {
        const wr = Math.cos(angle * k);
        const wi = Math.sin(angle * k);
        const h = i + k + len / 2;
        const ar = re[h]! * wr - im[h]! * wi;
        const ai = re[h]! * wi + im[h]! * wr;
        re[h] = re[i + k]! - ar;
        im[h] = im[i + k]! - ai;
        re[i + k] = re[i + k]! + ar;
        im[i + k] = im[i + k]! + ai;
      }
    }
  }
  return Array.from({ length: n / 2 + 1 }, (_, b) => re[b]! ** 2 + im[b]! ** 2);
}

/** The 4-term Blackman-Harris window (sidelobes at -92 dB, main lobe 4 bins either side). */
export function blackmanHarris(x: ArrayLike<number>): number[] {
  const n = x.length;
  return Array.from(x, (v, i) => {
    const t = (2 * Math.PI * i) / (n - 1);
    return v * (0.35875 - 0.48829 * Math.cos(t) + 0.14128 * Math.cos(2 * t) - 0.01168 * Math.cos(3 * t));
  });
}

/**
 * The power off the harmonics of a sine (its aliases and the noise floor) and the harmonics above the fundamental, against the
 * fundamental, in dB. `bin` is the fundamental's (fractional) bin; a bin within `width` of a harmonic below Nyquist counts as that
 * harmonic, and the bins within `width` of DC are left out. Width 0: exact bins (a rectangular window on bin-centred tones).
 */
export function aliasing(p: number[], bin: number, width = 0) {
  const top = p.length - 1;
  const near = (b: number, centre: number) => Math.abs(b - centre) <= width + 0.5;
  let fundamental = 0;
  let alias = 0;
  let harmonic = 0;
  p.forEach((v, b) => {
    if (b <= width) return;
    let h = 0;
    for (let k = 1; k * bin < top - width; k++) {
      if (near(b, k * bin)) {
        h = k;
        break;
      }
    }
    if (h === 1) fundamental += v;
    else if (h > 1) harmonic += v;
    else alias += v;
  });
  const db = (v: number) => 10 * Math.log10(v / fundamental);
  return { alias: db(alias), harmonics: db(harmonic) };
}
