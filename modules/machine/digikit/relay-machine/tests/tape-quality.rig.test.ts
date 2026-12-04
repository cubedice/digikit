import { readFileSync } from 'node:fs';
import path from 'node:path';
import { expect, it } from 'vitest';
import { RawRig, f2w, w2f } from '@digi/sharc-rig-kit';

const q16 = 65536;

async function openTape() {
  const root = path.resolve(import.meta.dirname, '../../../../..');
  const storage = 'runtime/platform/relay-storage/src/dsp';
  const tapeDsp = 'runtime/platform/relay-track/src/dsp';
  const files = [storage + '/storage.s', storage + '/pool.s', tapeDsp + '/audio.s', tapeDsp + '/engine.s'];
  const external = 0x20110000;
  const command = external + 512;
  const status = command + 256;
  const timing = status + 768;
  const rig = await RawRig.open({
    objects: files.map((file, i) => ({
      text: readFileSync(path.join(root, file), 'utf8').replaceAll('\r\n', '\n'),
      includes: [path.join(root, 'sdk/dsp/contract'), path.join(root, tapeDsp)],
      base: 0xb90000 + i * 0x2000,
    })),
    externs: {
      _relay_external: external,
      _relay_main: external + 10240,
      _rtm_command: command,
      _relay_status: status,
      _relay_request: status + 256,
      _relay_response: status + 512,
      _relay_timing: timing,
      _pattern_position_info: status + 1024,
      _rtm_bus: external + 4096,
      _rtm_mod_frame: external + 12288,
      _tk_pool_head_owner: 0,
      _mi_envelope_records: 0,
    },
    returnSw: 0xb9f100,
  });
  const track = 3;
  const tape = rig.data._rtm_tapes! / 4 + track * 128;
  const trackRow = rig.data._rtm_tracks! / 4 + track * 16;
  let sequence = 0;
  let peakInstructions = 0;
  async function block(op = 0, source = 0, rate = 0, arg = 0, end = 0, target = track) {
    if (op === 1 && end) {
      const clock = (status + 1024) / 4;
      rig.poke(clock, 0x50504f53);
      rig.poke(clock + 3, sequence + 1);
      rig.poke(clock + 5, 3);
      rig.poke(clock + 7, 0);
      rig.poke(clock + 8, end);
    }
    [0, ++sequence, op, target, source, rate, arg, end].forEach((v, i) => rig.poke(command / 4 + i, v >>> 0));
    const result = await rig.call('_rtm_block', { M6: 1, M5: 0 }, { maxSteps: 300000, reads: [[tape + 32, 64]] });
    expect(result.halt, `command ${op}, PC ${result.final_pc.toString(16)}`).toBe('breakpoint');
    peakInstructions = Math.max(peakInstructions, result.instructions);
    return result.reads[0]!.map((word) => w2f(word!));
  }
  // Initialize the input and link mailboxes, including the transport header.
  for (let i = 0; i < 480; ++i) rig.poke(external / 4 + i, 0);
  return { rig, block, external, timing, status, tape, trackRow, peakInstructions: () => peakInstructions };
}

it('retains each in-range head and resets each outside head before reading the shortened loop', async () => {
  const { rig, block, external, timing, status, tape, trackRow } = await openTape();
  const full = 256, short = 128;
  const settings = (rate: number, span: number) =>
    block(11, (100 << 5) | (100 << 19), rate, 0, span === full ? 0 : 32768 << 16);
  const heads = async (span: number) => {
    const [writer] = await rig.peek(trackRow + 1);
    const [offset] = await rig.peek(tape + 25);
    return [writer!, (writer! + offset!) % span];
  };
  const wrap = (frame: number) => (frame + short) % short;
  try {
    rig.poke(timing / 4 + 1, full);
    await settings(q16, full);
    for (let start = 0; start < full; start += 32) {
      for (let i = 0; i < 32; ++i) {
        const value = (start + i + 1) / 512;
        rig.poke(external / 4 + i, f2w(value));
        rig.poke(external / 4 + 32 + i, f2w(-value));
      }
      if (start === 0) await block(1, 0, 0, full, 16);
      else await block();
    }
    for (const [writer, reader, direction] of [[199, 37, 1], [41, 200, -1], [128, 222, 1], [127, 56, -1]]) {
      await settings(0, full);
      const [previousWriter] = await heads(full);
      await block(17, 0, 0, writer! - previousWriter!, full);
      await block(18, 0, 0, 0, full);
      await block(16, 0, 0, reader, full);
      expect(await heads(full)).toEqual([writer, reader]);
      const newWriter = writer! < short ? writer! : 0, newReader = reader! < short ? reader! : 0;
      const audio = await settings(direction! * q16, short);
      expect(await heads(short)).toEqual([wrap(newWriter + 32 * direction!), wrap(newReader + 32 * direction!)]);
      for (let i = 16; i < 32; ++i) {
        const expected = (wrap(newReader + i * direction!) + 1) / 512;
        expect(audio[i]).toBe(expected);
        expect(audio[32 + i]).toBe(-expected);
      }
    }
    await settings(0, full);
    const [writerBeforeFraction] = await heads(full);
    await block(17, 0, 0, 199 - writerBeforeFraction!, full);
    await block(18, 0, 0, 0, full);
    await block(16, 0, 0, 37, full);
    await settings(q16 / 64, full); // Advance both heads by one half-frame.
    expect((await rig.peek(tape + 2))[0]).toBe(q16 / 2);
    const fractional = await settings(q16 / 2, short);
    expect(await heads(short)).toEqual([16, 53]);
    expect((await rig.peek(tape + 2))[0]).toBe(q16 / 2);
    expect(fractional[16]).toBe((37.5 + 8 + 1) / 512);
    rig.poke((status + 1024) / 4 + 5, 0);
    await block();
    await settings(q16, full);
    const [previousWriter] = await heads(full);
    await block(17, 0, 0, 177 - previousWriter!, full);
    await block(18, 0, 0, 0, full);
    await block(16, 0, 0, 38, full);
    await settings(q16, short);
    expect(await heads(short)).toEqual([0, 38]);
  } finally {
    await rig.close();
  }
});

it('starts restored takes on the stock transport, including a second offscreen restore during playback', async () => {
  const { rig, block, status } = await openTape();
  const request = (status + 256) / 4, response = (status + 512) / 4, clock = (status + 1024) / 4;
  const row = (track: number) => rig.data._rtm_tracks! / 4 + 16 * track;
  const tape = (track: number) => rig.data._rtm_tapes! / 4 + 128 * track;
  const tracks = [3, 10];
  const mask = (1 << 3) | (1 << 10);
  let packet = 0;
  async function transfer(op: number, arg: number, length: number, words: number[] = []) {
    [0x524c5831, ++packet, op, arg, length, ...words].forEach((v, i) => rig.poke(request + i, v));
    await block();
    const [id, result] = await rig.peek(response + 1, 2);
    expect(id).toBe(packet);
    expect(result).not.toBe(0xffffffff);
  }
  async function load(track: number, word: number) {
    const frames = 96;
    await transfer(4, track, frames);
    for (let i = 0; i < frames; i += 8) await transfer(5, i, 8, Array(8).fill(word));
    await transfer(6, 0, 0);
  }
  try {
    rig.poke(clock, 0x50504f53);
    for (const track of tracks) await block(11, (100 << 5) | (100 << 19), q16, 0, 0, track);
    await block(13, 0, 0, 0, 0, 1); // View a different track throughout.
    await load(3, 0x4000e000);
    expect(await rig.peek(row(3), 4)).toEqual([96, 0, 12, 0]);
    rig.poke(clock + 5, 3);
    await block();
    expect(await rig.peek(row(3), 4)).toEqual([96, 32, 12, 1]);
    expect((await rig.peek(tape(3) + 32 + 16))[0]).toBe(f2w(0.5));
    await load(10, 0x2000f000);
    expect(await rig.peek(row(10), 4)).toEqual([96, 32, 19, 1]);
    expect((await rig.peek(tape(10) + 32 + 16))[0]).toBe(f2w(0.25));
    const [view, , , flags] = await rig.peek(status / 4 + 4, 4);
    expect(view! & 255).toBe(1);
    expect(view! >>> 16).toBe(mask); // Native AMP gate for both, independent of track trigs.
    expect(flags! >>> 16).toBe(mask);
    expect(flags! & 3).toBe(2); // Global PLAY on a blank displayed track.
    rig.poke(clock + 5, 0);
    await block();
    const stopped = await Promise.all(tracks.map(track => rig.peek(row(track) + 1, 3)));
    await block();
    expect(await Promise.all(tracks.map(track => rig.peek(row(track) + 1, 3)))).toEqual(stopped);
    for (const track of tracks) {
      expect((await rig.peek(row(track) + 3))[0]).toBe(0);
      // A parked track need not overwrite its output cache again. The stop fade
      // reached zero on the stop block, then the native carrier gate dropped.
      expect((await rig.peek(tape(track) + 32 + 31))[0]).toBe(0);
    }
    const [stoppedView, , , stoppedFlags] = await rig.peek(status / 4 + 4, 4);
    expect(stoppedView! >>> 16).toBe(0);
    expect(stoppedFlags).toBe(0);
    await block(15); // Arm a punch on populated track 3 while track 1 is on screen.
    expect((await rig.peek(status / 4 + 2))[0]! & 31).toBe(18);
    expect((await rig.peek(row(3) + 3))[0]).toBe(0);
    rig.poke(clock + 5, 3);
    await block();
    expect((await rig.peek(status / 4 + 2))[0]! & 31).toBe(2);
    expect((await rig.peek(status / 4 + 7))[0]! >>> 16).toBe(mask);
    expect((await rig.peek(row(3) + 1))[0]).toBe(32);
    await block(14); // A delayed second-STOP command cannot override a newer native PLAY.
    expect((await rig.peek(row(3) + 3))[0]).toBe(1);
    await block(15);
    expect((await rig.peek(status / 4 + 2))[0]! & 31).toBe(0);
    expect((await rig.peek(row(3) + 3))[0]).toBe(1);
  } finally {
    await rig.close();
  }
});

it('reconstructs a recorded stereo take at reduced rates through storage and loop boundaries', async () => {
  const { rig, block, external, timing, tape, trackRow, peakInstructions } = await openTape();
  const frames = 513; // The last cell is alone in its storage group.
  const wrap = (frame: number) => ((frame % frames) + frames) % frames;
  const signal = (channel: number, frame: number) =>
    0.6 * Math.sin((2 * Math.PI * (channel === 0 ? 71 : 93) * frame) / frames + channel * 0.35);
  const pcm = (channel: number, frame: number) => Math.round(signal(channel, wrap(frame)) * 32768) / 32768;
  const setRate = (rate: number) => block(11, (100 << 5) | (100 << 19), rate, q16);
  try {
    rig.poke(timing / 4 + 1, frames);
    await setRate(q16);
    for (let start = 0; start < frames; start += 32) {
      for (let i = 0; i < 64; ++i) rig.poke(external / 4 + i, f2w(pcm(i >> 5, start + (i & 31))));
      if (start === 0) await block(1, 0, 0, frames, 16);
      else await block();
    }
    expect(await rig.peek(trackRow, 1)).toEqual([frames]);
    for (let i = 0; i < 64; ++i) rig.poke(external / 4 + i, 0);

    for (const rate of [q16, q16 / 2, -q16 / 2, 45875, -20000, q16 / 32, -q16 / 32]) {
      await setRate(rate);
      let playbackError = 0;
      let linearError = 0;
      for (const boundary of [256, frames]) {
        const nearBoundary = Math.abs(rate) === q16 / 32;
        const start = nearBoundary ? boundary - 0.5 : boundary + (rate < 0 ? 4 : -4) + (rate === q16 ? 0 : 0.5);
        rig.poke(trackRow + 1, wrap(Math.floor(start)));
        rig.poke(tape + 2, (start % 1) * q16); // fractional phase
        rig.poke(tape + 10, 0); // omit the rate-change fade from the comparison
        const audio = await block();
        for (let i = 0; i < audio.length; ++i) {
          const frame = start + ((i & 31) * rate) / q16;
          const index = Math.floor(frame);
          const t = frame - index;
          const [a, b, c, d] = [-1, 0, 1, 2].map((offset) => pcm(i >> 5, index + offset));
          const cubic =
            b! + 0.5 * t * (c! - a! + t * (2 * a! - 5 * b! + 4 * c! - d! + t * (3 * (b! - c!) + d! - a!)));
          expect(audio[i]!, `rate ${rate}, frame ${frame}, channel ${i >> 5}`).toBeCloseTo(cubic, 6);
          const reference = signal(i >> 5, frame);
          playbackError += (audio[i]! - reference) ** 2;
          linearError += (b! + t * (c! - b!) - reference) ** 2;
        }
      }
      if (rate !== q16) expect(Math.sqrt(playbackError / linearError)).toBeLessThan(0.4);
    }
    // Includes reverse cubic reads across the last single-cell storage window.
    expect(peakInstructions()).toBeLessThan(9800);
  } finally {
    await rig.close();
  }
});

it.each([1, 0.5])('darkens each regenerated echo at %s× without filtering the incoming hit', async (speed) => {
  const { rig, block, external, timing } = await openTape();
  const frames = 512;
  const hit = 16;
  const echoDelay = frames / 8 / speed;
  const toneLoss = 60;
  const alpha = 1 - 0.0095 * toneLoss;
  const feedback = 0.5;
  const mix = 100;
  try {
    rig.poke(timing / 4 + 1, frames);
    await block(11, (100 << 5) | (50 << 12) | (mix << 19), q16 * speed, q16 / 8 | (toneLoss << 17));
    // At half speed the writer averages two arrivals into one tape cell.
    for (let i = 0; i < 1 / speed; ++i) {
      rig.poke(external / 4 + hit + i, f2w(0.5));
      rig.poke(external / 4 + 32 + hit + i, f2w(-0.25));
    }
    const audio = [await block(1, 0, 0, frames, 16)];
    for (let i = 0; i < 64; ++i) rig.poke(external / 4 + i, 0);
    while (audio.length * 32 <= hit + 3 * echoDelay + 1 / speed) audio.push(await block());
    function sample(frame: number, channel: number) {
      return audio[frame >> 5]![32 * channel + (frame & 31)]!;
    }
    for (const [channel, amplitude] of [0.5, -0.25].entries()) {
      const first = hit + echoDelay;
      const second = first + echoDelay;
      const third = second + echoDelay;
      expect(sample(first, channel)).toBeCloseTo(amplitude, 5);
      expect(sample(first + 1 / speed, channel)).toBe(0);
      // A half-speed write samples feedback at the midpoint between cells.
      // The preceding cell then receives half the impulse before the nominal echo.
      const interpolation = 1 - speed;
      const lead = alpha * interpolation;
      const head = alpha * (1 - interpolation) + lead * (1 - alpha);
      const tail = head * (1 - alpha);
      expect(sample(second - 1 / speed, channel)).toBeCloseTo(amplitude * feedback * lead, 4);
      expect(sample(second, channel)).toBeCloseTo(amplitude * feedback * head, 4);
      expect(sample(second + 1 / speed, channel)).toBeCloseTo(amplitude * feedback * tail, 4);
      expect(sample(third, channel)).toBeCloseTo(amplitude * feedback ** 2 * (head ** 2 + 2 * lead * tail), 4);
    }
  } finally {
    await rig.close();
  }
});
