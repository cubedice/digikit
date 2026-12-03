import { describe, expect, it } from 'vitest';
import { placeAligned } from '../src/raw.ts';
import type { SharcObject } from '../src/toolchain.ts';

const object = (over: Partial<SharcObject>): SharcObject => ({
  text: '',
  parcels: 0,
  symbols: {},
  data: {},
  dataSymbols: {},
  ...over,
});

describe('placeAligned', () => {
  it('puts each data run at its alignment and a symbol at its run plus offset', () => {
    const a = object({
      data: { '.A': { bytes: new Uint8Array(6), bss: false, align: 4 } },
      dataSymbols: { _a: { section: '.A', offset: 2 } },
    });
    const b = object({
      data: { '.B': { bytes: new Uint8Array(8), bss: true, align: 64 }, '.C': { bytes: new Uint8Array(1), bss: true } },
      dataSymbols: { _b: { section: '.B', offset: 4 }, _c: { section: '.C', offset: 0 } },
    });
    const { data, inits } = placeAligned([a, b], 0x1000);
    expect(data).toEqual({ _a: 0x1002, _b: 0x1040 + 4, _c: 0x1048 });
    expect(inits.map((i) => i.address)).toEqual([0x1000, 0x1040, 0x1048]);
  });

  it('puts an object with a base of its own there, and the shared runs on after the object before it', () => {
    const a = object({
      data: { '.A': { bytes: new Uint8Array(6), bss: false } },
      dataSymbols: { _a: { section: '.A', offset: 0 } },
    });
    const l1 = object({
      data: { '.L': { bytes: new Uint8Array(16), bss: false, align: 8 } },
      dataSymbols: { _l: { section: '.L', offset: 8 } },
    });
    const b = object({
      data: { '.B': { bytes: new Uint8Array(4), bss: false } },
      dataSymbols: { _b: { section: '.B', offset: 0 } },
    });
    const { data, inits } = placeAligned([a, l1, b], 0x1000, [undefined, 0x300004]);
    expect(data).toEqual({ _a: 0x1000, _l: 0x300008 + 8, _b: 0x1008 });
    expect(inits.map((i) => i.address)).toEqual([0x1000, 0x300008, 0x1008]);
  });
});
