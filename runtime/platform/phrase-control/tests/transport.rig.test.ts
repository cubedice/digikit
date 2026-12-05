import { execFileSync } from 'node:child_process';
import { beforeAll, expect, test } from 'vitest';

type Op = Record<string, unknown>;
type Request = { transport: true; ops: Op[] };
type Call = { returned: boolean; ctx_bad: string[]; regs_bad: string[]; regs: Record<string, number> };
type Result = { observed: Record<string, number[] | Call>; symbols: Record<string, number> };
const requests: Record<string, Request> = {};
let results: Record<string, Result>;
const rx = 0x20080000,
  record = 0x20082000;
const input = rx + 0x8b4;
const sentinel = 0xdeadbeef;
const carrier = [0x5f4, 0x5f8, 0x648, 0x64c, 0x69c, 0x6a0, 0x6f0, 0x6f4, 0x9e4, 0x9e8, 0xa38, 0xa3c, 0xa8c, 0xa90];
const legacy = carrier.map((_, i) => (i === 0 ? 0x4f564c32 : 0x12000000 + i));
const put = (at: number | string, word: number, offset = 0): Op => ({ op: 'poke', at, word, offset });
const read = (tag: string, at: number | string, count: number): Op => ({ op: 'read', tag, at, count });
const putWords = (at: number | string, words: number[]): Op[] => words.map((word, i) => put(at, word, 4 * i));
const checksum = (words: number[]) => words.slice(0, 63).reduce((check, value) => (check ^ value) >>> 0, 0x73509c21);
// A status snapshot's check (dk_phrase.inc, PH_REPLY_CHECK): the reply's magic, rotated left by 5 and XORed with each word.
const sign = (snapshot: number[]) =>
  snapshot.reduce((check, value) => (((check << 5) | (check >>> 27)) ^ value) >>> 0, 0x50485231);
// A packet's tag (dk_phrase.inc): (serial & 0x3fff) << 2 | part, and in the high half the packet's own check over its twelve
// words, seeded with the magic XOR the low half, the high half of the result folded onto its low half.
const tag = (part: number, serial: number, words: number[]) => {
  const low = (((serial & 0x3fff) << 2) | part) >>> 0;
  const check = words.reduce((c, value) => (((c << 5) | (c >>> 27)) ^ value) >>> 0, (0x50485231 ^ low) >>> 0);
  return ((((check >>> 16) ^ (check & 0xffff)) << 16) | low) >>> 0;
};
function frame(sequence = 1): number[] {
  const data = Array.from({ length: 64 }, (_, i) => (0x13000000 + i * 997) >>> 0);
  data[0] = 0x50484331;
  data[1] = 3; // PH_VERSION
  data[2] = 256;
  data[3] = sequence;
  data[4] = 1;
  data[62] = sequence;
  data[63] = checksum(data);
  return data;
}
const receive = (tag: string): Op => ({
  op: 'call',
  tag,
  entry: '_test_receive',
  regs: { I3: rx },
  // The real position hook pins L0/L1 and clears SIMD/ALUSAT; unrelated DAG
  // contexts remain hostile. MODIFY(...)(NW) must not depend on M5/M6.
  ctx: { L0: 0, L1: 0, L2: 12, L3: 24, L4: 16, L5: 32, M5: 9, M6: 7, MODE1: 0x1011800 },
});
// R0 is the block's beat (core/dsp-link's _dl_beat), the clock of the reply's schedule.
const reply = (tag: string, beat: number): Op => ({
  op: 'call',
  tag,
  entry: '_test_reply',
  regs: { I4: record, R0: beat },
  // dsp-link guarantees only L2/L3=0, M5=0, M6=1. Preserve the live I4/R1/R2
  // and all inherited length context, especially the previously unpinned L5.
  ctx: { L0: 12, L1: 16, L2: 0, L3: 0, L4: 24, L5: 4, MODE1: 0x1011800 },
});

requests.copy = {
  transport: true,
  ops: [
    ...putWords(input, frame()),
    receive('call'),
    read('copied', '_phrase_control_info', 64),
    read('sequence', '_ph_last_sequence', 1),
  ],
};
const invalids: Record<string, number[]> = {};
for (const name of ['magic', 'version', 'size', 'closing', 'checksum', 'duplicate', 'backward']) {
  const packet = frame(name === 'duplicate' ? 1 : name === 'backward' ? 0 : 2);
  if (name === 'magic') packet[0] = 0;
  if (name === 'version') packet[1] = 2;
  if (name === 'size') packet[2] = 252;
  if (name === 'closing') packet[62] = 3;
  packet[63] = checksum(packet);
  if (name === 'checksum') packet[63] = (packet[63]! ^ 1) >>> 0;
  invalids[name] = packet;
  requests[name] = {
    transport: true,
    ops: [
      ...putWords(input, frame()),
      receive('first'),
      ...putWords(input, packet),
      receive('reject'),
      read('copied', '_phrase_control_info', 64),
      read('sequence', '_ph_last_sequence', 1),
      ...putWords(input, frame(3)),
      receive('recover'),
      read('recovered', '_phrase_control_info', 64),
    ],
  };
}
// The 750th refusal in a row (PH_RX_GRACE, half a second of blocks) ends the link: the mailbox loses its magic and enabled word.
requests.grace = {
  transport: true,
  ops: [
    ...putWords(input, frame()),
    receive('first'),
    put('_ph_refused', 748),
    ...putWords(input, frame(1)),
    receive('749th'),
    read('kept', '_phrase_control_info', 64),
    receive('750th'),
    read('ended', '_phrase_control_info', 64),
    read('refused', '_ph_refused', 1),
    ...putWords(input, frame(2)),
    receive('recover'),
    read('recovered', '_phrase_control_info', 64),
    read('refusedAfter', '_ph_refused', 1),
  ],
};
requests.wrap = {
  transport: true,
  ops: [
    put('_ph_last_sequence', 0xfffffffe),
    ...putWords(input, frame()),
    receive('call'),
    read('copied', '_phrase_control_info', 64),
  ],
};
requests.halfRange = {
  transport: true,
  ops: [
    ...putWords(input, frame(0x80000000)),
    receive('call'),
    read('copied', '_phrase_control_info', 64),
    read('sequence', '_ph_last_sequence', 1),
  ],
};

const statuses = Array.from({ length: 2 }, (_, n) =>
  Array.from({ length: 32 }, (_, i) => 0x20000000 + n * 0x10000 + i * 43),
);
// The beats the reply is called with: from 8, so that the first blocks come before any snapshot (the link came up in the
// middle of a turn), for four and a half turns. The status changes after the first latch (beat 20) and again later.
const FIRST_BEAT = 8;
const BEATS = 72;
const CHANGE_AT = 30;
const carrierSeed = (): Op[] => carrier.map((offset, i) => put(record, legacy[i]!, offset));
const replies: Op[] = [
  put('_phrase_control_info', 1, 16),
  { op: 'fill', at: record, word: sentinel, count: 704 },
  ...putWords('_phrase_status', statuses[0]!),
];
for (let beat = FIRST_BEAT; beat < FIRST_BEAT + BEATS; beat++) {
  if (beat === CHANGE_AT) replies.push(...putWords('_phrase_status', statuses[1]!));
  replies.push(
    ...carrierSeed(),
    reply(`call${beat}`, beat),
    ...carrier.map((offset, i) => read(`cell${beat}_${i}`, record, 1)).map((op, i) => ({ ...op, offset: carrier[i]! })),
  );
}
requests.pages = {
  transport: true,
  ops: [
    ...replies,
    read('record', record, 704),
    read('snapshot', '_ph_reply_snapshot', 36),
    read('serial', '_ph_reply_serial', 1),
  ],
};
requests.disabled = {
  transport: true,
  ops: [
    { op: 'fill', at: record, word: sentinel, count: 704 },
    ...carrierSeed(),
    put('_phrase_control_info', 0, 16),
    reply('call', 4),
    read('record', record, 704),
  ],
};

beforeAll(() => {
  if (!process.env.PATCHKIT_BIN) {
    throw new Error('Run core/phrase-control:test-dsp to provide the prebuilt Patchkit CLI');
  }
  results = JSON.parse(
    execFileSync('uv', ['run', 'python', '-m', 'tools.patchkit.pk_phrase_transport_probe'], {
      input: JSON.stringify(requests),
      encoding: 'utf8',
      maxBuffer: 4 * 1024 * 1024,
      timeout: 120_000,
    }),
  ) as Record<string, Result>;
}, 130_000);
function words(name: string, tag: string): number[] {
  return results[name]!.observed[tag] as number[];
}

test('receiver copies all64 words with their original offsets and accepts a fresh sequence', () => {
  expect(words('copy', 'copied')).toEqual(frame());
  expect(words('copy', 'sequence')).toEqual([1]);
});
test.each(Object.keys(invalids))('receiver refuses %s, keeps the last good mailbox, and takes a later valid frame', (name) => {
  // a repeated, late or torn frame on the device must not take the engine's controls away for a block
  expect(words(name, 'copied')).toEqual(frame());
  expect(words(name, 'sequence')).toEqual([1]);
  expect(words(name, 'recovered')).toEqual(frame(3));
});
test('half a second of refused frames in a row ends the link; the next good frame restores it', () => {
  expect(words('grace', 'kept')).toEqual(frame());
  const ended = frame();
  ended[0] = 0;
  ended[4] = 0;
  expect(words('grace', 'ended')).toEqual(ended);
  expect(words('grace', 'refused')).toEqual([750]);
  expect(words('grace', 'recovered')).toEqual(frame(2));
  expect(words('grace', 'refusedAfter')).toEqual([0]);
});
test('sequence ordering accepts forward wrap and rejects ambiguous half-range jumps', () => {
  expect(words('wrap', 'copied')).toEqual(frame());
  expect(words('halfRange', 'copied')).toEqual(Array<number>(64).fill(0));
  expect(words('halfRange', 'sequence')).toEqual([0]);
});
test('reply holds each packet for four blocks in groups 1 and 2 of each turn, a snapshot every third turn, each packet with its own check', () => {
  // the DSP side's own schedule (dk_phrase.inc): the turn starts at beat 4 of 16, the first one after the link came up
  // latches; every third turn after it latches again. Groups 0 and 3 leave the cells to Overloop's carrier and RELAY.
  let turn = 0;
  let serial = 0;
  let latched: number[] = [];
  let status = statuses[0]!;
  for (let beat = FIRST_BEAT; beat < FIRST_BEAT + BEATS; beat++) {
    if (beat === CHANGE_AT) status = statuses[1]!;
    const slot = beat & 15;
    const group = slot >> 2;
    if (group && slot === 4) {
      turn = serial ? (turn + 1) % 3 : 0;
      if (turn === 0) {
        serial += 1;
        latched = [...status, sign(status), 0, 0, 0];
      }
    }
    const cells = carrier.map((_, i) => words('pages', `cell${beat}_${i}`)[0]!);
    if (!group || group === 3 || !serial) {
      expect(cells, `beat ${beat}: the carrier stays`).toEqual(legacy);
      continue;
    }
    const part = (2 * turn + group - 1) % 3;
    const payload = latched.slice(part * 12, part * 12 + 12);
    expect(cells, `beat ${beat}: part ${part} of snapshot ${serial}`).toEqual([0x50485231, tag(part, serial, payload), ...payload]);
  }
  expect(serial).toBe(2);
  const actual = words('pages', 'record');
  const carrierWords = new Set(carrier.map((offset) => offset / 4));
  actual.forEach((value, index) => {
    if (!carrierWords.has(index)) expect(value, `word${index}`).toBe(sentinel);
  });
  expect(words('pages', 'snapshot')).toEqual([...statuses[1]!, sign(statuses[1]!), 0, 0, 0]);
  expect(words('pages', 'serial')).toEqual([2]);
});
test('disabled phrase status leaves every native/legacy reply word untouched', () => {
  const actual = words('disabled', 'record');
  const expected = Array<number>(704).fill(sentinel);
  carrier.forEach((offset, index) => {
    expected[offset / 4] = legacy[index]!;
  });
  expect(actual).toEqual(expected);
});
test('transport calls preserve inherited context and reply preserves live I4/R1/R2', () => {
  for (const [name, result] of Object.entries(results))
    for (const [tag, observation] of Object.entries(result.observed)) {
      if (Array.isArray(observation)) continue;
      expect(observation.returned, `${name}/${tag}`).toBe(true);
      expect(observation.ctx_bad, `${name}/${tag}`).toEqual([]);
      expect(observation.regs_bad, `${name}/${tag}`).not.toContain('I4');
      if (name === 'pages' || name === 'disabled') {
        expect(observation.regs.R1).toBe(0x7001);
        expect(observation.regs.R2).toBe(0x7002);
      }
    }
});
