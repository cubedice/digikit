import { readFileSync } from 'node:fs';
import path from 'node:path';
import { expect, it } from 'vitest';
import { RawRig, f2w, w2f } from '@digi/sharc-rig-kit';

it('prints spaced stereo echoes, punches immediately, parks, reverses and undoes on the real tape path', async () => {
  const root = path.resolve(import.meta.dirname, '../../../../..');
  const adapter = 'runtime/platform/relay-track/src/dsp';
  const files = [
    'runtime/platform/relay-storage/src/dsp/storage.s',
    'runtime/platform/relay-storage/src/dsp/pool.s',
    'runtime/platform/relay-track/src/dsp/audio.s',
    adapter + '/engine.s',
    adapter + '/capture.s',
    'modules/machine/digikit/relay-machine/src/dsp/voice.s',
  ];
  const ext = 0x20110000,
    cmd = ext + 512,
    status = cmd + 256,
    timing = status + 768,
    ret = 0xb9f100;
  const rig = await RawRig.open({
    objects: [
      ...files.map((f, i) => ({
        text: readFileSync(path.join(root, f), 'utf8').replaceAll('\r\n', '\n'),
        includes: [path.join(root, 'sdk/dsp/contract'), path.join(root, adapter)],
        base: 0xb90000 + i * 0x2000,
      })),
      {
        text: '.SECTION/PM seg_pmco;\n.GLOBAL _tape_test_read;\n_tape_test_read: I0 = R4; R0 = DM(0,I0); RTS;',
        base: 0xb9c000,
      },
    ],
    externs: {
      _relay_external: ext,
      _relay_main: ext + 10240,
      _rtm_command: cmd,
      _relay_status: status,
      _relay_request: status + 256,
      _relay_response: status + 512,
      _relay_timing: timing,
      _pattern_position_info: status + 1024,
      _rtm_bus: ext + 4096,
      _rtm_mod_frame: ext + 12288,
      _tk_pool_head_owner: 0,
      _mi_envelope_records: 0,
      _dv_exp2: 0,
    },
    returnSw: ret,
  });
  const track = 3,
    tape = rig.data._rtm_tapes! / 4 + track * 128,
    row = rig.data._rtm_tracks! / 4 + track * 16;
  const modFrame = (ext + 12288) / 4;
  function setLanes(values: number[]) {
    const params = modFrame + 24 * track;
    const packed = (low: number, high: number) => ((high << 16) | low) >>> 0;
    rig.poke(params + 55, packed(values[0]!, values[1]!));
    rig.poke(params + 56, packed(values[2]!, 0));
    rig.poke(params + 57, packed(0, values[3]!));
    rig.poke(params + 58, packed(values[4]!, values[5]!));
  }
  let sequence = 0;
  const clock = (status + 1024) / 4;
  let clockSequence = 0;
  function patternStart(steps = 16) {
    rig.poke(clock, 0x50504f53);
    rig.poke(clock + 3, ++clockSequence);
    rig.poke(clock + 5, 3);
    rig.poke(clock + 7, 0);
    rig.poke(clock + 8, steps);
  }
  function input(hit = false) {
    for (let i = 0; i < 32; ++i) {
      rig.poke(ext / 4 + i, f2w(hit && !i ? 0.5 : 0));
      rig.poke(ext / 4 + 32 + i, f2w(hit && !i ? -0.25 : 0));
    }
  }
  async function block(op = 0, source = 0, rate = 0, arg = 0, end = 0, target = track) {
    [0, ++sequence, op, target, source, rate, arg, end].forEach((v, i) => rig.poke(cmd / 4 + i, v >>> 0));
    const b = await rig.call(
      sequence === 1 ? '_rtm_capture' : '_rtm_block',
      { M6: 1, M5: 0 },
      {
        maxSteps: 300000,
        reads: [
          [status / 4, 14],
          [tape + 32, 64],
        ],
      },
    );
    expect(
      b.halt,
      'command ' +
        op +
        ' at ' +
        b.final_pc.toString(16) +
        ' ' +
        Object.entries(rig.symbols)
          .filter(([, v]) => v <= b.final_pc)
          .toSorted((a, b) => b[1] - a[1])[0],
    ).toBe('breakpoint');
    const statusWords = b.reads[0]!.map((word) => {
      if (word === null) throw new Error('Unreadable RELAY tape status word');
      return word;
    });
    const words = [...statusWords];
    const tag = (words[3]! >>> 24) | ((words[13]! >>> 16) & 0xff00);
    words[3] = words[3]! & 0xffffff;
    words[13] = words[13]! & 0xffffff;
    const hash = words.slice(1).reduce((acc, word) => (Math.imul(acc, 31) + word) >>> 0, 0);
    expect(tag).toBe((hash ^ (hash >>> 16)) & 65535);
    expect(words[13] & 255).toBe(0);
    return { status: statusWords, audio: b.reads[1]!.map((w) => w2f(w ?? 0)) };
  }
  const controls = (speed: number, head: number, feedback = 50, mix = 100) =>
    block(11, (100 << 5) | (feedback << 12) | (mix << 19), speed, head);
  const wave = (words: (number | null)[]) => (words[13]! >>> 8) & 0xffff;
  async function reset() {
    const state = ext + 2048,
      abi = ext + 2304;
    rig.poke(abi / 4 + 4, track);
    const r = await rig.call('_relay_note_on', { R4: state, R8: abi, M13: 0, I13: ret });
    expect(r.halt).toBe('breakpoint');
  }
  try {
    for (let i = 0; i < 480; ++i) rig.poke(ext / 4 + i, 0);
    rig.poke(timing / 4 + 1, 512);
    input();
    const regs = { R1: 0x1234, R8: ext, I4: ext + 256, M5: 0, M6: 1 };
    const idle = await rig.call('_rtm_capture', regs, { readRegs: Object.keys(regs), reads: [[status / 4, 14]] });
    expect(idle.halt).toBe('breakpoint');
    expect(idle.regs).toMatchObject(regs);
    expect(idle.reads[0]).toEqual(Array(14).fill(0));
    await controls(65536, 4096);
    input(true);
    rig.poke(clock, 0x50504f53);
    let b = await block(15, 0, 0, 512, 16);
    expect(b.status[2]! & 31).toBe(17);
    expect((await block()).status[5]).toBe(0);
    expect((await block(15)).status[2]! & 31).toBe(0); // Second WRITE cancels a stopped arm.
    await block(15, 0, 0, 512, 16);
    patternStart();
    b = await block(); // No track trig is needed.
    expect(b.status[5]).toBe(512);
    expect(b.status[12]).toBe(0);
    expect(wave(b.status)).toBe(0xc060); // −0.25 from the right and +0.5 from the left.
    input();
    for (const [i, amp] of [0.5, 0.25, 0.125].entries()) {
      if (i === 1) rig.poke(status / 4, 0); // The link handed the previous window to ColdFire.
      b = await block();
      expect(b.audio[0]).toBeCloseTo(amp, 5);
      expect(b.audio[32]).toBeCloseTo(-amp / 2, 5);
      expect(b.status[12]).toBe(i === 0 ? 0 : 64);
      // The stored echo has 50% feedback applied after the read head outputs it.
      expect(wave(b.status)).toBe(i === 0 ? 0xc060 : 0x9078);
    }
    for (let i = 4; i < 16; ++i) b = await block();
    expect(b.status[2]! & 15).toBe(0);
    expect(b.status[11]! >>> 8).toBe(16);
    expect(wave(b.status)).toBe(0x00ff);
    // A transport launch binds the voice first. A played note is an independent reset.
    await reset();
    await controls(65536, 65536, 0);
    await reset();
    b = await block();
    expect(b.status[6]).toBe(32);
    input(true);
    await block(1);
    input();
    b = await block(2);
    expect(b.status[5]).toBe(512);
    expect(b.status[11]! & 1).toBe(1);
    b = await block(4);
    expect(b.status[10]! & 1).toBe(1);
    b = await controls(0, 65536);
    const parked = b.status[6]!;
    b = await block();
    expect(b.status[6]).toBe(parked);
    expect(b.audio.every((x) => x === 0)).toBe(true);
    b = await controls(-32768, 65536);
    expect(b.status[6]).toBe((parked + 512 - 16) % 512);
    // A dry monitor is immediate even when the motor is parked.
    input(true);
    b = await controls(0, 65536, 50, 0);
    expect(b.audio[0]).toBeCloseTo(0.5, 5);
    expect(b.audio[32]).toBeCloseTo(-0.25, 5);
    // After the transition, the parked monitor still passes gain and dry mix.
    b = await block(11, (50 << 5) | (50 << 19), 0, 65536);
    const dryPosition = b.status[6];
    b = await block();
    expect(b.status[6]).toBe(dryPosition);
    expect(b.audio[0]).toBe(0.125);
    expect(b.audio[32]).toBe(-0.0625);
    expect(await rig.peek(row, 1)).toEqual([512]);
    // Read the stored native PCM, independent of the dry/wet monitor.
    async function sample(frame: number, slot = 9 + track) {
      const p = await rig.call('_relay_pool', { R4: 4, R8: slot, R12: frame, M6: 1 }, { readRegs: ['R0'] });
      expect(p.halt).toBe('breakpoint');
      const value = await rig.call('_tape_test_read', { R4: p.regs.R0! >>> 0 }, { readRegs: ['R0'] });
      expect(value.halt).toBe('breakpoint');
      return value.regs.R0! >>> 0;
    }
    expect(await sample(0)).toBe(0x4000e000);
    expect(await sample(32)).toBe(0x2000f000);
    // Move the native position destination by 1/8 lap (64 frames). A
    // known stereo impulse must arrive 64 samples earlier at the output.
    rig.poke(modFrame + 37 + (track >> 1), 21 << 16);
    setLanes([0x4000, 0x4000, 0x4000, 0x4000, 0x4000, 0x4800]);
    const modControls = (speed: number) => block(11, (21 << 26) | (100 << 5) | (100 << 19), speed, 65536);
    await modControls(0);
    await block(18, 0, 0, 0, 512);
    await block(16, 0, 0, -80, 512);
    input();
    b = await modControls(65536);
    expect(b.audio[16]).toBeCloseTo(0.5, 5);
    expect(b.audio[48]).toBeCloseTo(-0.25, 5);
    await reset();
    // Play the recorded impulse from an independently moved reader. Placing
    // the impulse 16 samples after launch also clears the seek crossfade.
    await controls(0, 65536, 0);
    b = await block(18, 0, 0, 0, 512);
    const originalWriter = b.status[6]!;
    await block(16, 0, 0, -16, 512);
    b = await block(17, 0, 0, 32, 512);
    expect(b.status[6]).toBe((originalWriter + 32) % 512);
    input();
    b = await controls(65536, 65536, 0);
    expect(b.audio[16]).toBeCloseTo(0.5, 5);
    expect(b.audio[48]).toBeCloseTo(-0.25, 5);
    // Return both cues to zero for the aligned endpoint tests below.
    await block(17, 0, 0, -32, 512);
    await block(18, 0, 0, 0, 512);
    await reset();
    // At zero distance the wet monitor hears the frame just written.
    input();
    await controls(131072, 0, 0);
    await reset();
    input(true);
    b = await block(1);
    input();
    await block(2);
    expect(await sample(0)).toBe(0x4000e000);
    expect(await sample(1), '2x writes the skipped physical cell').toBe(0x4000e000);
    expect(await sample(100), 'frames beyond the punch remain intact').toBe(0);
    await block(4);
    expect(await sample(1), 'undo restored the pre-punch frame').toBe(0);
    // Negative 2x fills the cell before frame zero on wrap.
    await controls(-131072, 0, 0);
    await reset();
    input(true);
    await block(1);
    input();
    await block(2);
    expect(await sample(511)).toBe(0x4000e000);
    await block(4);
    // Prove endpoint causality on an already running voice with no reset fade.
    await controls(65536, 0, 0);
    input();
    await block();
    input(true);
    b = await block(1);
    expect(b.audio[0]).toBeCloseTo(0.5, 5);
    expect(b.audio[32]).toBeCloseTo(-0.25, 5);
    // The retired local PLAY cannot affect an open punch. Transport STOP on a
    // sustained stereo take still fades the final wet block to zero.
    for (let i = 0; i < 32; ++i) {
      rig.poke(ext / 4 + i, f2w(0.5));
      rig.poke(ext / 4 + 32 + i, f2w(-0.25));
    }
    b = await block(3);
    expect(b.status[2]! & 15).toBe(2);
    expect(b.status[7]! & 1).toBe(1);
    for (let i = 0; i < 16; ++i) await block();
    b = await block(15);
    expect(b.status[2]! & 15).toBe(0);
    input();
    rig.poke(clock + 5, 0);
    b = await block();
    expect(b.status[7]! & 1).toBe(0);
    expect(b.audio[0]).toBeCloseTo(0.5, 5);
    expect(b.audio[8]).toBeCloseTo(0.25, 5);
    expect(b.audio[16]).toBe(0);
    expect(b.audio[40]).toBeCloseTo(-0.125, 5);
    await reset();
    b = await block(13);
    expect(b.status[7]! & 1).toBe(0);
    const stopped = b.status[6];
    b = await block();
    expect(b.status[6]).toBe(stopped);
    rig.poke(clock + 5, 3);
    b = await block();
    expect(b.status[7]! & 1).toBe(1);
    expect(b.status[6]).toBe(32);
    b = await block(15);
    expect(b.status[2]! & 15).toBe(2);
    const punchPosition = b.status[6]!;
    expect(punchPosition).toBeGreaterThan(0);
    await reset();
    expect(await rig.peek(row + 1, 1)).toEqual([punchPosition]);
    rig.poke(clock, 0);
    rig.poke(clock + 5, 0);
    b = await block(13);
    expect(b.status[2]! & 15).toBe(2);
    rig.poke(clock, 0x50504f53);
    b = await block();
    expect(b.status[2]! & 15).toBe(0);
    expect(b.status[7]! & 1).toBe(0);
    // Stopped seeks change one head at a time, including across frame zero.
    const writer = b.status[6]!;
    const slip = (s: number[]) => (s[2]! >>> 16) | ((s[4]! & 0xff00) << 8);
    b = await block(16, 0, 0, -32, 512);
    expect(b.status[6]).toBe(writer);
    expect(slip(b.status)).toBe(480);
    b = await block(17, 0, 0, 64, 512);
    expect(b.status[6]).toBe((writer + 64) % 512);
    expect(slip(b.status)).toBe(416);
    b = await block(18, 0, 0, 0, 512);
    expect((b.status[6]! + slip(b.status)) % 512).toBe(0);
    expect(b.status[7]! & 1).toBe(0);
    expect((await block(3)).status[7]! & 3).toBe(0);
    b = await block(14);
    expect(b.status[7]! & 1).toBe(0);
    // All six mirrors come from this track of the completed native frame.
    rig.poke(modFrame + 37 + (track >> 1), 21 << 16);
    setLanes(Array(6).fill(0x4000));
    await block(11, (21 << 26) | (50 << 5) | (50 << 12) | (50 << 19), 0, 32768);
    await block();
    const effective = () => rig.peek(tape + 19, 6);
    const neutral = await effective();
    expect(neutral).toEqual([0, 32768, f2w(0.5), f2w(0.5), f2w(0.5), 0]);
    setLanes([0x5000, 0x3000, 0x6000, 0x2000, 0x4800, 0x3800]);
    input(true);
    b = await block();
    expect(await effective()).toEqual([65536, 16384, f2w(1), 0, f2w(0.625), f2w(-0.125)]);
    expect(b.audio[0]).toBeCloseTo(0.3125, 5);
    expect(b.audio[32]).toBeCloseTo(-0.15625, 5);
    // A foreign type cannot borrow modulation. The first returning frame is also neutral.
    rig.poke(modFrame + 37 + (track >> 1), 9 << 16);
    await block();
    expect(await effective()).toEqual(neutral);
    rig.poke(modFrame + 37 + (track >> 1), 21 << 16);
    await block();
    expect(await effective()).toEqual(neutral);
    setLanes(Array(6).fill(0x4000));
    await block();
    expect(await effective()).toEqual(neutral);

    // The dB trim takes precedence over the legacy 50% field, including with neutral MOD.
    const trimSettings = (db: number, feedback = 0, mix = 0) =>
      block(11, (21 << 26) | (50 << 5) | (feedback << 12) | (mix << 19), 65536, ((db + 19) << 25) | 65536);
    for (let db = -18; db <= 6; ++db) {
      const gain = Math.fround(10 ** (db / 20));
      b = await trimSettings(db);
      expect(b.audio[0], `left monitor at ${db} dB`).toBe(0.5 * gain);
      expect(b.audio[32], `right monitor at ${db} dB`).toBe(-0.25 * gain);
    }
    const boost = Math.fround(10 ** (6 / 20));
    setLanes([0x4000, 0x4000, 0x7f00, 0x7f00, 0x7f00, 0x4000]);
    await trimSettings(6, 100, 100);
    expect((await effective()).slice(2, 5)).toEqual([f2w(1), f2w(1), f2w(boost)]);
    setLanes(Array(6).fill(0x4000));
    rig.poke(clock + 5, 0);
    await block(14);
    await block(9);
    rig.poke(timing / 4 + 1, 64);
    await trimSettings(6);
    rig.poke(ext / 4 + 1, f2w(0.75));
    rig.poke(ext / 4 + 33, f2w(-0.75));
    patternStart();
    await block(15, 0, 0, 64, 16);
    b = await block();
    expect(b.status[5]).toBe(64);
    const printed = await sample(0);
    expect((printed >> 16) / 32768).toBeCloseTo(0.5 * boost, 4);
    expect(((printed << 16) >> 16) / 32768).toBeCloseTo(-0.25 * boost, 4);
    expect(await sample(1), 'stereo PCM saturates at full scale under boost').toBe(0x7fff8000);

    // A half-speed first pass keeps its exact duration, downsampling each
    // pair of arrivals instead of overwriting the first with the second.
    rig.poke(clock + 5, 0);
    await block(14);
    await block(9);
    rig.poke(timing / 4 + 1, 65); // The first pass latches the current pattern length at its boundary.
    await controls(32768, 0, 0);
    for (let i = 0; i < 32; ++i) {
      rig.poke(ext / 4 + i, f2w(i % 2 === 0 ? 0.5 : 0));
      rig.poke(ext / 4 + 32 + i, f2w(i % 2 === 0 ? 0 : -0.25));
    }
    patternStart();
    b = await block(1, 0, 0, 65, 16);
    expect(b.status[5]).toBe(65);
    expect(b.audio.slice(0, 2)).toEqual([0.5, 0]);
    expect(b.audio.slice(32, 34)).toEqual([0, -0.25]);
    await block();
    b = await block();
    expect(b.status[2]! & 15).toBe(0);
    expect(b.status[5]).toBe(65);
    expect(await sample(0)).toBe(0x2000f000);
    expect(await sample(31)).toBe(0x2000f000);
    expect(await sample(32), 'final partial cell').toBe(0x40000000);
    expect(await sample(33), 'untouched part of the tape').toBe(0);

    // At FULL, fractional monitoring must not recirculate the neighboring
    // cell into an otherwise silent unity-feedback punch in either direction.
    input();
    const checkCells = [0, 31, 32, 33, 64];
    const beforePunch = [0x2000f000, 0x2000f000, 0x40000000, 0, 0];
    for (const rate of [32768, -32768]) {
      await controls(rate, 65536, 100);
      await reset();
      await block(1);
      for (let i = 0; i < 4; ++i) await block();
      b = await block(2);
      expect(b.status[2]! & 15).toBe(0);
      for (const [i, cell] of checkCells.entries())
        expect(await sample(cell), `FULL punch at Q16 rate ${rate}, frame ${cell}`).toBe(beforePunch[i]);
    }

    // Closing a slow punch before the current cell boundary still prints the
    // arrivals from that last partial cell and leaves later cells untouched.
    await controls(24248, 0, 0); // about +0.37x
    await reset();
    for (let i = 0; i < 32; ++i) {
      rig.poke(ext / 4 + i, f2w(0.125));
      rig.poke(ext / 4 + 32 + i, f2w(-0.25));
    }
    b = await block(1);
    expect(b.status[6]).toBe(11);
    input();
    await block(2);
    expect(await sample(11)).toBe(0x1000e000);
    expect(await sample(12)).toBe(0x2000f000);

    // MAIN captures the final stereo tap. It is never passed back through dry monitoring.
    rig.poke(clock + 5, 0);
    await block(14);
    await block(9);
    input(true);
    for (let i = 0; i < 32; ++i) {
      rig.poke((ext + 10240) / 4 + i, f2w(0.125));
      rig.poke((ext + 10240) / 4 + 32 + i, f2w(-0.25));
    }
    const main = 19 | (100 << 5);
    b = await block(11, main, 65536, 65536);
    expect(b.audio.every((sample) => sample === 0)).toBe(true);
    expect((await block(3, 19)).status[5]).toBe(0); // PLAY with no take is a no-op.
    patternStart();
    b = await block(15, 19, 0, 65, 16);
    expect(b.status[2]! & 15).toBe(1);
    b = await block(3, 19);
    expect(b.status[2]! & 15).toBe(1); // PLAY cannot close the first pass.
    expect(b.audio.every((sample) => sample === 0)).toBe(true);
    b = await block();
    expect(b.status[2]! & 15).toBe(0);
    expect(b.status[5]).toBe(65);
    expect(await sample(0)).toBe(0x1000e000);
    expect(await sample(64)).toBe(0x1000e000);

    // A shortened loop wraps at the selected prefix. The complete take stays in the pool.
    b = await block(11, main | (100 << 19), 65536, 65536, (32768 << 16) | 16);
    expect(b.status[5]).toBe(65);
    const quarter = (await block()).status[6]!;
    expect(quarter).toBeLessThan(32);
    expect((await block()).status[6]).toBe(quarter);
    expect(await sample(64)).toBe(0x1000e000);
    b = await block(11, main | (100 << 19), 65536, 65536, 16);
    expect((await block()).status[6]).not.toBe(b.status[6]);
    expect(await sample(64)).toBe(0x1000e000);

    // Shorten a first RESET pass behind the current clock. Keep the partial
    // slow-write cell, but do not admit another sample after the new cutoff.
    rig.poke(clock + 5, 0);
    await block(14);
    await block(9);
    const captureFrames = 256,
      shortFrames = 32,
      slowQ16 = 24248;
    const plain = (100 << 5) | (100 << 19); // 100% gain, no feedback, 100% wet.
    rig.poke(timing / 4 + 1, captureFrames);
    await block(11, plain, slowQ16, 65536);
    input();
    for (let i = 0; i < 32; ++i) rig.poke(ext / 4 + i, f2w(0.25));
    patternStart(8);
    b = await block(1, 0, 0, captureFrames, 8);
    expect(b.status[2]! & 15).toBe(1);
    b = await block(16, 0, 0, -16, captureFrames);
    expect(slip(b.status)).toBe(240);
    const partialFrame = b.status[6]!;
    const [arrivals] = await rig.peek(tape + 26, 1); // T_WRITE_COUNT
    expect(arrivals).toBe(1);

    for (let i = 0; i < 32; ++i) rig.poke(ext / 4 + i, f2w(0.5));
    const shortFraction = (shortFrames * 65536) / captureFrames;
    b = await block(11, plain, slowQ16, 65536, shortFraction << 16);
    expect(b.status[2]! & 15, 'the shorter LEN closes the first recording immediately').toBe(0);
    expect(b.status[5]).toBe(captureFrames);
    expect(await sample(partialFrame), 'LEN preserves the final partial write').toBe(0x20000000);
    expect(await sample(50), 'unwritten frames remain silent').toBe(0);

    for (let i = 0; i < 5; ++i) {
      b = await block();
      expect(b.status[6]).toBeLessThan(shortFrames);
      expect(slip(b.status), 'earlier seek stays inside the shortened tape').toBe(16);
      expect(b.audio.every(Number.isFinite)).toBe(true);
    }

    // THROW arms a moving tape. Stock note edges admit the input, and closing
    // that gate still prints feedback at the independent playback head.
    rig.poke(clock + 5, 0);
    await block(14);
    await block(9);
    const noteGate = rig.data._rtm_note_gate! / 4;
    const throwSettings = (1 << 24) | 8192; // Playback 32 frames behind on this 256-frame tape.
    await block(11, plain | (50 << 12), 65536, throwSettings);
    input(true);
    patternStart(8);
    b = await block(15, 0, 0, captureFrames, 8);
    expect(b.status[2]! & 15).toBe(1);
    expect(b.status[11]! & 2).toBe(0);
    rig.poke(noteGate, 1 << (track + 1));
    b = await block();
    expect(b.audio[0]).toBe(0);
    expect(b.status[11]! & 2).toBe(0);
    rig.poke(noteGate, 1 << track);
    b = await block();
    expect(b.status[6]).toBe(96);
    expect(b.status[11]! & 2).toBe(2);
    rig.poke(noteGate, 0);
    b = await block(); // The still-hot source should contribute nothing to this lap.
    expect(b.status[11]! & 2).toBe(0);
    expect(b.audio[0]).toBeCloseTo(0.5, 5);
    b = await block();
    expect(b.audio[0]).toBeCloseTo(0.25, 5);
    expect(b.audio[32]).toBeCloseTo(-0.125, 5);
    for (let i = 0; i < 4; ++i) b = await block();
    expect(b.status[2]! & 15).toBe(1);
    b = await block(15);
    expect(b.status[2]! & 15).toBe(0);
    expect(await sample(0)).toBe(0x0100ff80); // Feedback wraps into the first block.
    expect(await sample(32)).toBe(0);
    expect(await sample(64)).toBe(0x4000e000);
    expect(await sample(96)).toBe(0x2000f000);

    const revision = b.status[9];
    b = await block(15);
    expect(b.status[2]! & 15).toBe(2);
    b = await block(15);
    expect(b.status[2]! & 15).toBe(0);
    expect(b.status[9]).toBe(revision);
    expect(await sample(64)).toBe(0x4000e000);

    // An eight-step pattern with four steps of THROW. The only note falls
    // in the second half. The T01 bus stays hot even when its gate is shut.
    rig.poke(clock + 5, 0);
    await block(14);
    await block(9);
    input();
    const t01 = 3;
    const throwTrack = plain | t01 | (100 << 12);
    const oneLap = (1 << 24) | 65536;
    await block(11, throwTrack, 65536, oneLap, 32768 << 16);
    const bus = (ext + 4096) / 4;
    rig.poke(bus, f2w(0.375));
    rig.poke(bus + 32, f2w(-0.125));
    b = await block(15, t01, 0, captureFrames, 8);
    expect(b.status[2]! & 31).toBe(17);
    rig.poke(clock + 5, 2); // PLAY before the first valid master step.
    rig.poke(clock + 8, 0);
    b = await block();
    expect(b.status[11]! >>> 8, 'keep the armed grid on early PLAY').toBe(8);
    patternStart(8);
    for (let i = 1; i < 4; ++i) await block();
    rig.poke(noteGate, 1 << track);
    b = await block();
    expect(b.status[11]! & 2).toBe(2);
    rig.poke(noteGate, 0);
    for (let i = 1; i < 4; ++i) await block();
    b = await block();
    expect(b.audio[0], 'the late T01 hit repeats after LEN, with WRITE still open').toBeCloseTo(0.375, 5);
    expect(b.audio[32]).toBeCloseTo(-0.125, 5);
    expect(b.status[6]).toBe(32);
    b = await block(11, throwTrack, 65536, oneLap, 16384 << 16);
    expect(b.status[6], 'a live edit to two steps wraps both heads').toBe(0);
    rig.poke(clock + 5, 0);
    b = await block();
    expect(b.status[2]! & 15).toBe(0);
    expect(b.status[5]).toBe(captureFrames);
    expect(await sample(0)).toBe(0x3000f000);
    expect(await sample(32), 'closed gate rejects the next T01 hit').toBe(0);
    expect(await sample(128), 'the rest of the pattern stays empty').toBe(0);

    // Arm a fresh THROW with a note already firing away from step one.
    await block(9);
    await block(17, 0, 0, 49152); // Stale WRITE cue outside the two-step loop.
    await block(16, 0, 0, 32768); // PLAY should remain one step ahead.
    patternStart(8);
    rig.poke(clock + 7, 3);
    rig.poke(noteGate, 1 << track);
    b = await block(15, t01, 0, captureFrames, 8);
    expect(b.status[11]! & 2, 'the arm block admits the sequenced note').toBe(2);
    rig.poke(noteGate, 0);
    expect(b.status[6]).toBe(32);
    expect(slip(b.status)).toBe(32);
    b = await block(15, t01);
    expect(slip(b.status), 'closing preserves the live offset').toBe(32);
    expect(await sample(0)).toBe(0x3000f000);
    rig.poke(bus, 0);
    rig.poke(bus + 32, 0);

    // The first RESET recording and both cued heads use LEN immediately.
    rig.poke(clock + 5, 0);
    await block(14);
    await block(9);
    rig.poke(timing / 4 + 1, 512);
    await block(11, plain, 65536, 16384, 32768 << 16);
    await block(17, 0, 0, 8192);
    b = await block(16, 0, 0, 32768);
    expect(b.status[5], 'cueing leaves the tape empty').toBe(0);
    input(true);
    patternStart(8);
    b = await block(15, 0, 0, 512, 8);
    expect(b.status[6], 'first block starts printing at frame 64').toBe(96);
    expect((b.status[6]! + slip(b.status)) % 512, 'reader starts at frame 128').toBe(160);
    input();
    for (let i = 1; i < 7; ++i) b = await block();
    expect(b.status[2]! & 15).toBe(1);
    b = await block();
    expect(b.status[2]! & 15, 'LEN ends recording at frame 256').toBe(0);
    expect(b.status[5], 'the backing store retains full pattern capacity').toBe(512);
    expect(await sample(0)).toBe(0);
    expect(await sample(64)).toBe(0x4000e000);
    b = await block();
    expect((b.status[6]! + slip(b.status)) % 256, 'the PLAY cue survives the shorter playback wrap').toBe(160);

    // E and F are independent starts, even when a previous pass stopped
    // partway through the loop. The status reports the next frame to render.
    const heads = (s: number[], span = 256) => [s[6], (s[6]! + slip(s)) % span];
    rig.poke(clock + 5, 0);
    expect(heads((await block()).status), 'STOP shows the two cues').toEqual([64, 128]);
    patternStart(8);
    expect(heads((await block()).status), 'PLAY restores both cues').toEqual([96, 160]);
    await reset(); // Acknowledge the synthetic launch without rewinding again.
    expect(heads((await block()).status)).toEqual([128, 192]);
    await reset();
    expect(heads((await block()).status), 'RESET uses the same cues as PLAY').toEqual([96, 160]);
    await block(17, 0, 0, 32, 256);
    await block(16, 0, 0, -80, 256);
    await reset();
    b = await block();
    expect(heads(b.status), 'live E/F edits update both starts').toEqual([128, 80]);
    expect(b.audio[16], 'the F cue reads the recorded impulse after the reset fade').toBe(0.5);
    expect(b.audio[48]).toBe(-0.25);
    rig.poke(clock + 5, 0);
    expect(heads((await block()).status)).toEqual([96, 48]);
    // Sound recall restores both starts in one command, including a take
    // saved before the panel ever resolved its blank-tape Q16 cues.
    const savedCues = (32768 << 16) | 8192;
    b = await block(20, 0, savedCues, -1, -1);
    expect(heads(b.status), 'WRITE uses the full tape, PLAY uses LEN').toEqual([64, 128]);
    b = await block(20, 0, savedCues, 256, 17);
    expect(heads(b.status), 'out-of-range WRITE does not clear PLAY').toEqual([0, 17]);
    b = await block(20, 0, savedCues, 96, 48);
    expect(heads(b.status), 'recorded starts override the blank cues').toEqual([96, 48]);
    await block(18, 0, 0, 0, 256);
    patternStart(8);
    expect(heads((await block()).status), 'F press homes only the reader').toEqual([128, 32]);
    await reset();
    await block(15);
    await reset();
    input(true);
    b = await block();
    expect(heads(b.status), 'RESET moves a running overdub').toEqual([128, 32]);
    expect(b.status[2]! & 31, 'RESET keeps WRITE open').toBe(2);
    expect(b.status[12], 'the new waveform window starts at E').toBe(96);
    input();
    expect(heads((await block()).status), 'a held note only resets once').toEqual([160, 64]);
    await block(15);
    expect(await sample(96), 'the retrigger writes at E').toBe(0x4000e000);
    rig.poke(clock + 5, 0);
    await block();
    await block(16, 0, 0, 32, 256);
    await block(11, plain, -32768, 65536, 8192 << 16);
    patternStart(8);
    expect(heads((await block()).status, 64), 'LEN trims only E before reverse PLAY').toEqual([48, 16]);

    // A panel arm survives STOP. A THROW waits for a note without tying up
    // the recorder, then starts at the moving head rather than frame zero.
    rig.poke(clock + 5, 0);
    await block(14);
    await block(9);
    await block(17);
    await block(16);
    const armed = 1 << 30;
    const grid = 0x8000 | 8;
    const half = (32768 << 16) | grid;
    await block(11, throwTrack, 65536, oneLap | armed, half);
    patternStart(8);
    for (let i = 0; i < 3; ++i) b = await block();
    expect(b.status[2]! & 31).toBe(0);
    expect(b.status[5]).toBe(0);
    expect(b.status[6], 'empty THROW reports the next write position').toBe(96);
    rig.poke(bus, f2w(0.375));
    rig.poke(noteGate, 1 << track);
    b = await block();
    expect(b.status[6]).toBe(128);
    expect(b.status[11]! & 2).toBe(2);
    rig.poke(clock + 5, 0);
    b = await block();
    expect(b.status[2]! & 31).toBe(0);
    expect(await sample(96)).toBe(0x30000000);
    expect(await sample(0)).toBe(0);
    patternStart(8);
    expect((await block()).status[2]! & 31).toBe(0);
    rig.poke(noteGate, 1 << track);
    expect((await block()).status[2]! & 31, 'second THROW without rearming').toBe(2);
    b = await block(11, throwTrack, 65536, oneLap, 32768 << 16);
    expect(b.status[2]! & 31).toBe(0);
    rig.poke(clock + 5, 0);
    await block();
    patternStart(8);
    rig.poke(noteGate, 1 << track);
    expect((await block()).status[2]! & 31, 'manual disarm survives PLAY').toBe(0);

    // Reproduce T09 unmuting after two silent laps of a nine-step RESET
    // loop on a 32-step pattern. The route stays selected on every tick.
    rig.poke(clock + 5, 0);
    await block();
    await block(9);
    const t09 = 11, sourceBus = bus + 8 * 64;
    const nineSteps = 18432 << 16, source = plain | t09 | (50 << 12);
    rig.poke(timing / 4 + 1, 1024);
    rig.poke(timing / 4, 1 << 8);
    for (let i = 0; i < 64; ++i) rig.poke(sourceBus + i, 0);
    b = await block(11, source, 65536, 65536 | armed, nineSteps | 0x8020);
    expect(b.status[2]! & 31).toBe(17);
    patternStart(32);
    for (let i = 0; i < 18; ++i) b = await block(0, t09);
    expect(b.status[2]! & 31, 'REC stays open through two silent laps').toBe(1);
    expect(b.status[6], 'both laps wrapped at step nine').toBe(0);
    rig.poke(timing / 4, 0);
    rig.poke(sourceBus, f2w(0.375));
    rig.poke(sourceBus + 32, f2w(-0.125));
    await block(0, t09);
    rig.poke(sourceBus, 0);
    rig.poke(sourceBus + 32, 0);
    for (let i = 0; i < 9; ++i) b = await block(0, t09);
    expect(b.audio[0], 'a later lap plays the unmuted source').toBe(0.375);
    expect(b.audio[32]).toBe(-0.125);
    b = await block(11, source, 65536, 65536 | armed, 4096 << 16);
    expect(b.status[2]! & 31, 'shortening LEN keeps REC open').toBe(1);
    b = await block(11, source, 65536, 65536, 4096 << 16);
    expect(b.status[2]! & 31, 'disarm closes the writer').toBe(0);
    expect(await sample(0), 'the new material decays at 50% feedback').toBe(0x1800f800);
    expect(await sample(288), 'the rest of the master stays empty').toBe(0);

    // STOP keeps a partial first take and the latch. PLAY resumes the overdub.
    rig.poke(clock + 5, 0);
    await block();
    await block(14);
    await block(9);
    rig.poke(timing / 4 + 1, 512);
    await block(11, plain, 65536, 65536 | armed, half);
    b = await block(11, plain, 65536, 32768 | armed, half);
    expect(b.status[2]! & 31, 'a head edit cannot complete an empty pending take').toBe(17);
    input(true);
    patternStart(8);
    await block();
    input();
    rig.poke(clock + 5, 0);
    expect((await block()).status[5]).toBe(512);
    expect(await sample(0)).toBe(0x4000e000);
    patternStart(8);
    expect((await block()).status[2]! & 31, 'explicit RESET arm resumes overdubbing').toBe(2);
    await block(11, plain, 65536, 32768, 32768 << 16);
    rig.poke(clock + 5, 0);
    await block();
    patternStart(8);
    expect((await block()).status[2]! & 31, 'disabled RESET stays off').toBe(0);

    // A mode change can leave the arm high. It must still replace the
    // transport trigger with the note trigger and release RESET ownership.
    rig.poke(clock + 5, 0);
    await block();
    await block(11, plain, 65536, 65536 | armed, half);
    await block(14);
    await block(11, throwTrack, 65536, oneLap | armed, half);
    patternStart(8);
    expect((await block()).status[2]! & 31, 'RESET to THROW waits for a trig').toBe(0);
    rig.poke(noteGate, 1 << track);
    expect((await block()).status[11]! & 2, 'the new THROW arm takes the first note').toBe(2);

    // An idle THROW leaves the recorder free for a second track. If a note
    // collides with that RESET pass, its tail must not start a delayed take.
    const second = track + 1;
    rig.poke(clock + 5, 0);
    await block();
    b = await block(11, plain, 65536, 65536 | armed, half, second);
    expect(b.status[2]! & 0xffff).toBe((second << 8) | 17);
    patternStart(8);
    rig.poke(noteGate, 1 << track);
    for (let i = 0; i < 7; ++i) b = await block();
    expect(b.status[2]! & 0xffff, 'the RESET track owns the active writer').toBe((second << 8) | 1);
    await block(11, plain, 65536, 65536, 32768 << 16, second);
    expect((await block()).status[2]! & 31, 'a held tail cannot take over').toBe(0);
    rig.poke(noteGate, 0);
    await block();
    rig.poke(noteGate, 1 << track);
    expect((await block()).status[2]! & 0xffff, 'the next THROW note can punch in').toBe((track << 8) | 2);

    // The write position must follow the virtual motor, including reverse
    // travel, on a loop that does not evenly divide the master pattern.
    rig.poke(clock + 5, 0);
    await block();
    await block(11, plain, 65536, 65536, 0, second);
    await block(9);
    await block(11, throwTrack, -32768, oneLap | armed, (24576 << 16) | grid);
    patternStart(8);
    for (let i = 0; i < 16; ++i) b = await block();
    expect(b.status[6], 'three-step loop has 192 frames, reverse travel was 256').toBe(128);
    patternStart(8);
    rig.poke(noteGate, 1 << track);
    b = await block();
    expect(b.status[6], 'a new master lap does not reset the virtual writer').toBe(112);
    rig.poke(clock + 5, 0);
    await block();
    expect(await sample(128), 'first admitted frame is at the previewed head').toBe(0x30000000);

    await block(9);
    await block(11, plain, 65536, 65536, 32768 << 16);
    b = await block(20, 0, savedCues, -1, -1);
    expect(b.status[5], 'restoring blank cues creates no tape').toBe(0);
    patternStart(8);
    b = await block(15, 0, 0, 512, 8);
    expect(heads(b.status), 'the next take uses both recalled blank cues').toEqual([96, 160]);
  } finally {
    await rig.close();
  }
}, 90000);
