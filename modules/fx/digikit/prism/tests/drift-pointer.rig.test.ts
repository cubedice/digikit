import { readFileSync } from 'node:fs';
import path from 'node:path';
import { RawRig, f2w } from '@digi/sharc-rig-kit';
import { expect, it } from 'vitest';
import { BANK, BLOCK, PRISM } from './engine-rig.ts';

it('reads identical fractional audio on either side of the tape wrap guard', async () => {
  const src = path.resolve(import.meta.dirname, '../src');
  const contract = path.resolve(src, '../../../../../sdk/dsp/contract');
  const ret = 0xb9f100;
  const state = 0x200c0000;
  const capacity = 4096;
  const reference = 768;
  const interior = 256;
  const rig = await RawRig.open({
    objects: [
      {
        text: readFileSync(path.join(src, 'dsp/heads.s'), 'utf8').replaceAll('\r\n', '\n'),
        includes: [src, contract],
        base: 0xb90000,
      },
    ],
    externs: { _pr_recip: ret },
    returnSw: ret,
  });
  const set = (field: string, value: number, offset = 0) => rig.poke(state / 4 + offset + PRISM[field]!, value);
  const wrap = (frame: number) => (frame + capacity) % capacity;
  const row = [PRISM.PS_CH_L!, PRISM.PS_CH_R!];

  try {
    set('PS_BANK', BANK);
    set('PS_CAPACITY', capacity);
    set('PS_REF', reference);
    set('PS_WADV', 1);
    const render = async (reader: number, fraction: number, velocity: number) => {
      for (const [side, start] of [reader, interior].entries()) {
        const delay = wrap(reference - start);
        const fields = {
          CH_A_KIND: 1,
          CH_A_DINT: delay,
          CH_A_FRAC: f2w(fraction),
          CH_A_DIR: 1,
          CH_VEL: f2w(velocity),
          CH_TARGET: delay + Math.sign(velocity) * 84,
          CH_DRIFT: f2w(0.125),
          CH_GLIDE: 1,
          CH_FADE_LEFT: 0,
          CH_SEAM: 64,
        };
        for (const [field, value] of Object.entries(fields)) set(field, value, row[side]);
        for (let offset = -2; offset <= 64; offset++) {
          const sample = Math.sin(offset * 1.234) * (offset + 7) / 80;
          rig.poke(BANK + 4 * (side * capacity + wrap(start + offset)), f2w(sample));
        }
      }
      const output = state / 4 + PRISM.PS_Y!;
      const result = await rig.call(
        '_prism_heads',
        { I5: state, MODE1: 0x10000, M5: 0, M6: 1, M7: -1, L2: 0 },
        { reads: [[output, 2 * BLOCK], ...row.map(word => [state / 4 + word, 9] as [number, number])] },
      );
      expect(result.halt).toBe('breakpoint');
      const [pcm, left, right] = result.reads;
      expect(pcm!.slice(0, BLOCK)).toEqual(pcm!.slice(BLOCK));
      expect(left![PRISM.CH_A_FRAC!]).toBe(right![PRISM.CH_A_FRAC!]);
      expect(left![PRISM.CH_VEL!]).toBe(right![PRISM.CH_VEL!]);
      expect(left![PRISM.CH_A_DINT!]! - wrap(reference - reader)).toBe(
        right![PRISM.CH_A_DINT!]! - wrap(reference - interior),
      );
      return result.instructions;
    };
    for (const fraction of [0, 0.25, 0.75, 0.999]) {
      for (const velocity of [-0.5, 0.5]) {
        const cached = await render(interior, fraction, velocity);
        for (const reader of [0, 1, 2, capacity - 65, capacity - 64, capacity - 1]) {
          const cost = await render(reader, fraction, velocity);
          if (reader < 2 || reader >= capacity - 64) expect(cost).toBeGreaterThan(cached);
        }
      }
    }
  } finally {
    await rig.close();
  }
});
