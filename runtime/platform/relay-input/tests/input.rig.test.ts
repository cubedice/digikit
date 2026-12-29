import { readFileSync } from 'node:fs';
import path from 'node:path';
import { expect, it } from 'vitest';
import { RawRig } from '@digi/sharc-rig-kit';

const tap = readFileSync(path.resolve(import.meta.dirname, '../src/dsp/input.s'), 'utf8').replaceAll('\r\n', '\n');
const aux = readFileSync(path.resolve(import.meta.dirname, '../src/dsp/aux-send.s'), 'utf8');
const includes = [path.resolve('sdk/dsp/contract')];
const objects = [{ text: tap, includes, base: 0xb90000 }, { text: aux, includes, base: 0xb92000 }];
const data = 0x20110000;
const tail = 0xb9f100;
const master = data + 0x400;
const externs = {
  _phrase_control_info: 0,
  _phrase_status: 0,
  _pattern_position_info: 0,
  _fx_table: data + 0x1000,
  _fx_blk: data + 0x1800,
  _relay_input_tail: tail,
  _rtm_capture: 0,
  _tk_pool_fold: 0,
  _relay_q31_converter: tail,
  _relay_master_float: master,
};

it.each([0, 0x200000])('preserves the native mixer registers with MODE1=%i', async mode => {
  const rig = await RawRig.open({
    objects,
    externs,
    returnSw: tail,
  });
  try {
    rig.poke(data / 4, data + 128);
    rig.poke(data / 4 + 1, data + 256);
    const samples = Array.from({ length: 64 }, (_, i) => 1600 + i);
    samples.forEach((word, i) => rig.poke((data + 128) / 4 + i, word));
    const regs = { R0: 123456, S0: 654321, R8: data, MODE1: mode, I0: data + 4, I1: data + 8, L0: 0, L1: 0, M6: 3 };
    const result = await rig.call('_relay_input_tap', regs, {
      readRegs: Object.keys(regs), reads: [[rig.data._relay_external! / 4, 64]],
    });
    expect(result.halt).toBe('breakpoint');
    expect(result.regs).toMatchObject(regs);
    expect(result.reads[0]).toEqual(samples);
  } finally {
    await rig.close();
  }
});

it.each([0, 0x200000])('copies the completed master block before the converter with MODE1=%i', async (mode) => {
  const rig = await RawRig.open({
    objects,
    externs,
    returnSw: tail,
  });
  try {
    const samples = Array.from({ length: 64 }, (_, i) => 0x3f000000 + 0x8000 * i + (i >= 32 ? 0x80000000 : 0));
    const source = [0xdeadbeef, ...samples, 0x12345678];
    source.forEach((word, i) => rig.poke(master / 4 - 1 + i, word));
    const regs = {
      R0: 123456,
      S0: 654321,
      R4: 0x1234,
      R8: 0x5678,
      I0: data + 4,
      I1: data + 8,
      B0: data,
      B1: data,
      L0: 8,
      L1: 16,
      M6: 3,
      LCNTR: 17,
      ASTATX: 0x83,
      ASTATY: 0x0a,
      MODE1: mode,
    };
    const result = await rig.call('_relay_main_tap', regs, {
      readRegs: Object.keys(regs),
      reads: [
        [rig.data._relay_main! / 4, 64],
        [master / 4 - 1, source.length],
        [rig.data._relay_external! / 4, 64],
      ],
    });
    expect(result.halt).toBe('breakpoint');
    expect(result.final_pc).toBe(tail);
    expect(result.regs).toMatchObject(regs);
    expect(result.reads[0]).toEqual(samples);
    expect(result.reads[1]).toEqual(source);
    expect(result.reads[2]).toEqual(Array(64).fill(0));
  } finally {
    await rig.close();
  }
});

// Capture exactly the buffer the stock converter sees, then return like the
// stock routine. The physical ring and the USB pack require a device test.
const converter = `
.SECTION/PM seg_pmco;
.GLOBAL _test_render;
.GLOBAL _relay_q31_converter;
.EXTERN _relay_main_tap;
.EXTERN _relay_master_float;
.EXTERN _test_done;
_test_render:
    CALL _relay_main_tap;
    JUMP _test_done;
_relay_q31_converter:
    I0 = _relay_master_float;
    I1 = _analog;
    LCNTR = 64, DO _test_copy UNTIL LCE;
        R0 = DM(I0,M6);
_test_copy: DM(I1,M6) = R0;
    RTS;
.PKDATA _analog, 256;
`;

it.each([1, 2])('reserves the converter only, fails closed and keeps the monitor (mode %i)', async mode => {
  const rig = await RawRig.open({
    objects: [...objects, { text: converter, base: 0xb94000 }],
    externs: { ...externs, _test_done: tail },
    returnSw: tail,
  });
  try {
    const slot = rig.data._aux_v1! / 4;
    const row = externs._fx_table / 4;
    const stereo = (l: number, r: number) => Array.from({ length: 64 }, (_, i) => (i < 32 ? l : r));
    const monitor = stereo(0x3e800000, 0x3f400000);
    const send = stereo(0x3f000000, 0xbe800000);
    const success = mode === 1 ? stereo(0x3f000000, 0x3e000000) : send;
    const mute = mode === 1 ? stereo(0x3f000000, 0) : stereo(0, 0);
    monitor.forEach((v, i) => rig.poke(master / 4 + i, v));
    for (const failure of ['none', 'master', 'send', 'late', 'missing', 'nan', 'inf']) {
      for (const q of [row, row + 24]) {
        rig.poke(q, 0xb94000);
        rig.poke(q + 3, 1);
        rig.poke(q + 12, failure === (q === row ? 'master' : 'send') ? 0 : 1);
        rig.poke(q + 14, 0);
        rig.poke(q + 18, q === row ? 0 : 1);
      }
      rig.poke(externs._fx_blk / 4, 37);
      [mode, 0, 1, 3, row * 4, (row + 24) * 4, 1, failure === 'missing' ? 0 : 1, failure === 'late' ? 36 : 37, 0]
        .forEach((v, i) => rig.poke(slot + i, v));
      send.forEach((v, i) => rig.poke(slot + 16 + i, v));
      if (failure === 'nan') rig.poke(slot + 79, 0x7fc00000);
      if (failure === 'inf') rig.poke(slot + 16, 0xff800000);
      const r = await rig.call('_test_render', { M6: 1, MODE1: 0, L0: 0, L1: 0, L4: 0 }, {
        reads: [[rig.data._analog! / 4, 64], [master / 4, 64], [rig.data._relay_main! / 4, 64], [slot, 10]],
      });
      expect(r.halt).toBe('breakpoint');
      expect(r.reads[0], failure).toEqual(failure === 'none' ? success : mute);
      expect(r.reads[1]).toEqual(monitor);
      expect(r.reads[2]).toEqual(monitor);
      expect(r.reads[3]![0]).toBe(mode);
      expect(r.reads[3]![1]).toBe(failure === 'none' ? 0 : 4);
      expect(r.reads[3]![7]).toBe(0);
      expect(r.reads[3]![9]).toBe(failure === 'none' ? 37 : 0);
    }
  } finally {
    await rig.close();
  }
});
