import { expect, test } from 'vitest';
import { matchesNativeAmp } from './canopy-native-amp.ts';

function snapshot() {
  const record = [0, 1, 1, 0x3f000000, 0, 5, 2];
  const input = Array<number>(34).fill(0);
  input[0] = 7;
  input[1] = 136;
  input.splice(24, 10, 2, 0x80000042, 99, 0x80000056, 0x3f000000, 0x80000034, 1, 0, 0x1000, 32);
  const tables = { attackTable: [0x42], holdTable: [40, 99], decayTable: [0x34, 0x56] };
  return { record, input, matches: (after = record) => matchesNativeAmp(record, after, input, tables) };
}

test('the DSP envelope matches the native times, sustain and retrigger setting for the same record', () => {
  const { record, input, matches } = snapshot();
  expect(matches()).toBe(true);
  const replaced = [...record];
  replaced[4] = 1;
  expect(matches(replaced)).toBe(false);
  input[29] = 0x80000056;
  expect(matches()).toBe(false);
});

test('infinite hold has its own sentinel and the control block must be aligned', () => {
  const { record, input, matches } = snapshot();
  record[1] = 127;
  expect(matches()).toBe(false);
  input[26] = 0xffffffff;
  expect(matches()).toBe(true);
  input[32] = 0x1002;
  expect(matches()).toBe(false);
});
