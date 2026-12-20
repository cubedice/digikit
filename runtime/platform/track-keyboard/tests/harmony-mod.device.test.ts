// device-literals: allow — the MOD picker and MIDI LFO fixture are pinned to DTII 1.17.
import { writeFileSync } from 'node:fs';
import path from 'node:path';
import { frameRows, litPixels, oledPng, readViewStack, viewStackFacts } from "@digi/test-support";
import { emulatorRead } from "@digi/test-support/device";
import { portAnchorAddress } from '@digi/regression/runtime/device-data.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { memory } from '@digi/regression/runtime/memory.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { selectDt2, trackType } from '@digi/regression/runtime/project-kit.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { sessionRt } from '@digi/regression/runtime/session-rt.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { expect, test } from 'vitest';
import { TRACK_CONFIG_BYTES, trackKeyboardCard, trackKeyboardSymbols } from './track-card.ts';

const DEVICE = 'dt2';
const CHORD_MEMORY = 0x00a7;
const KEY = 0x00a8;
const LEGACY_TONNETZ = 0x00a9;
const ARP_PATTERN = 0x00aa;
const MIDI_TRACK = 2;
// The two MIDI LFOs read their current parameter words from this stock row.
const MIDI_LFO1 = 0x44e3aff8 + (MIDI_TRACK - 1) * 0x8e;
const CENTER = 0x4000;

describeOn('dt2', 'track keyboard harmony in the native MOD picker', () => {
  const handle = withSession({
    ...trackKeyboardCard(liveOptions(DEVICE, { fresh: true })),
    dsp: 'sharc',
    restart: false,
  });

  test(
    'modulates BUILD and the arp rhythm, records a split and writes manual MAP chord changes',
    async () => {
      const { session } = handle;
      const image = await prepareRuntimePlanModulesOffline(
        session.options,
        session.runDir,
        session.runDir,
        ['DKRT_BOOT', 'pattern_slots', 'pp_position'],
        { modules: ['core/track-keyboard', 'core/health'] },
      );
      await session.client.firmwareLoad({
        syx: image.syx,
        base_sha256: image.plan.base.syx_sha256,
        start: 'auto',
        force: true,
        auto_no: true,
        card: session.cardPath,
      });
      await session.client.call('run.mode', { mode: 'free' });
      await expectRuntimeUi(session, image.plan, session.runDir);
      const sym = await trackKeyboardSymbols(session, image.plan);
      const { cf, half, words, soundParam } = memory(session);
      const { edge, tap, turn } = acknowledgedPanel(session);
      const hold = async (modifier: string, key: string) => {
        await edge(modifier, true);
        try {
          await tap(key);
        } finally {
          await edge(modifier, false);
        }
      };
      const write = (addr: number, bytes: Buffer) =>
        session.client.call('mem.cf.write', { addr, hex: bytes.toString('hex') });
      const writeLong = (addr: number, value: number) => {
        const bytes = Buffer.alloc(4);
        bytes.writeUInt32BE(value);
        return write(addr, bytes);
      };
      const writeHalfwords = (addr: number, ...values: number[]) => {
        const bytes = Buffer.alloc(values.length * 2);
        values.forEach((value, i) => bytes.writeUInt16BE(value, i * 2));
        return write(addr, bytes);
      };
      const setDestination = async (read: () => Promise<number>, target: number, label: string) => {
        await turn(4, 1); // The regular DEST encoder opens the grouped picker.
        for (let row = 0; row < 80; row++) {
          const selected = await read();
          expect(selected, 'the retired Tonnetz slot is absent from the picker').not.toBe(LEGACY_TONNETZ);
          if (selected === target) break;
          await tap('DOWN');
        }
        expect(await read(), label + ' previews in the native picker').toBe(target);
        await tap('YES');
        expect(await read(), label + ' remains selected after confirmation').toBe(target);
      };

      await tap('NO'); // Dismiss the initial stock card acknowledgement.
      await hold('TRK', 'TRIG 1');
      expect(await trackType(session, 1), 'track 1 is a stock sample machine').not.toBe(5);

      // From stock SRC, before either POLY or PROG has been enabled. The selector
      // must retire before the first step press, and the keyboard must stay off.
      await tap('SRC');
      const viewMemory = emulatorRead(session);
      const facts = viewStackFacts(DEVICE)!;
      const stack = () => readViewStack(viewMemory, facts);
      const src = (await stack()).map((v) => v.vptr);
      const project = await cf(0x44f370a0);
      const keyboardMode = (await cf(project + 0x40)) + 0x38;
      const selectedPattern = await cf(0x4316501c);
      const tune = await soundParam(0, 25);
      const splitShortcut = async () => {
        await edge('TRK', true);
        try {
          // The decoder acknowledges TRK before the stock selector is necessarily
          // on the stack. The shortcut only takes KEYBOARD while that view exists.
          const selector = 'TrackSelectionView';
          await pollEmulated(
            session,
            async () => {
              for (const { view } of await stack()) {
                const name = await cf(view + 0x28);
                if (
                  name && !(await viewMemory(view + 0x30, 1))[0] &&
                  Buffer.from(await viewMemory(name, selector.length)).toString('ascii') === selector
                )
                  return true;
              }
              return false;
            },
            (ready) => ready,
            { emulatedMs: 2000, message: 'TRK brings up the track selector before KEYBOARD' },
          );
          await tap('KEYBOARD');
          // The selector consumes the TRK release. Keep it held until the
          // pending shortcut has reached the keyboard service.
          await pollEmulated(
            session,
            async () => (await viewMemory(sym('tk_pattern_page_pending'), 1))[0],
            (pending) => pending === 1,
            { emulatedMs: 1000, message: 'Split shortcut accepted before releasing TRK' },
          );
        } finally {
          await edge('TRK', false);
        }
      };
      const open = async (modifier: 'PTN' | 'TRK' = 'PTN') => {
        const expected = modifier === 'PTN' ? 'PatternChords' : 'KeyboardSplit';
        if (modifier === 'TRK') await splitShortcut();
        else await hold(modifier, 'KEYBOARD');
        await pollEmulated(
          session,
          async () => {
            const [top] = await stack();
            if (!top?.opaque) return '';
            return Buffer.from(await viewMemory(await cf(top.view + 0x28), expected.length)).toString('ascii');
          },
          (name) => name === expected,
          { emulatedMs: 2000, message: `${modifier} + KEYBOARD opens ${expected}` },
        );
      };
      const backOnSrc = () =>
        pollEmulated(session, stack, (views) => views.length === src.length && views.every((v, i) => v.vptr === src[i]), {
          emulatedMs: 2000,
          message: 'the original SRC stack is restored without a pattern selector',
        });
      const light = (pad: number, value: number) =>
        pollEmulated(
          session,
          async () => Buffer.from((await session.leds()).leds, 'hex')[24 + pad],
          (led) => led === value,
          { emulatedMs: 2000, message: `keyboard editor lights TRIG ${pad} with ${value}` },
        );
      const pixels = async () => Buffer.from((await session.client.framebufferGet({ data: true })).data_b64!, 'base64');
      const region = (frame: Buffer, x: number, y: number, width: number, height: number) => {
        const rows = frameRows(frame, y);
        return Array.from({ length: height }, (_, i) => rows.slice(i * 128 + x, i * 128 + x + width)).join('');
      };
      // The chord and pitches share a header above the A–D value cells.
      const chordRow = (frame: Buffer) => region(frame, 23, 12, 104, 6);
      const trackLabel = (frame: Buffer) => region(frame, 109, 0, 18, 10);
      await open();
      await tap('TRIG 5');
      await light(5, 0x71);
      expect(await cf(0x4316501c), 'TRIG 5 selected a step on the same pattern').toBe(selectedPattern);
      const original = chordRow(await pixels());
      await turn(1, 8);
      const draft = await pollEmulated(session, pixels, (f) => chordRow(f) !== original, {
        emulatedMs: 2000,
        message: 'encoder A changes the draft root',
      });
      await hold('TRK', 'TRIG 2');
      await light(5, 0x71);
      const second = await pollEmulated(
        session,
        pixels,
        (f) => trackLabel(f) !== trackLabel(draft) && chordRow(f) === chordRow(draft),
        { emulatedMs: 2000, message: 'the audition track changes in the header, retaining the draft and step' },
      );
      writeFileSync(path.join(session.runDir, 'pattern-chords.png'), oledPng(second));
      await tap('KEYBOARD');
      await light(13, 0x72); // The DIM modifier is available in KEYS.
      expect(await cf(keyboardMode), 'KEYS leaves native KEYBOARD off').toBe(0);
      const draftHeader = (frame: Buffer) => region(frame, 0, 11, 96, 7);
      const keys = await pollEmulated(
        session,
        pixels,
        (frame) =>
          litPixels(frame, 1, 16, 20, 31) >= 44 &&
          litPixels(second, 82, 125, 48, 63) > 300 &&
          region(frame, 82, 48, 43, 15) === region(second, 82, 48, 43, 15),
        { emulatedMs: 2000, message: 'KEYS shows the C pad above the same draft piano' },
      );
      writeFileSync(path.join(session.runDir, 'pattern-keys.png'), oledPng(keys));
      await turn(5, 4);
      await light(16, 0x21);
      const map = await pollEmulated(
        session,
        pixels,
        (frame) => litPixels(frame, 70, 71, 21, 62) === 41 && draftHeader(frame) === draftHeader(keys),
        { emulatedMs: 2000, message: 'E shows the MAP legend and retains the same unsaved chord' },
      );
      writeFileSync(path.join(session.runDir, 'pattern-map.png'), oledPng(map));
      await turn(5, -4);
      await light(13, 0x72);
      await tap('KEYBOARD');
      await light(5, 0x71);
      await hold('TRK', 'TRIG 1');
      await tap('NO');
      await backOnSrc();
      expect(await soundParam(0, 25), 'encoder A did not tune the underlying sample').toBe(tune);
      await open();
      await light(5, 0x71);
      await pollEmulated(session, pixels, (f) => chordRow(f) === original, {
        emulatedMs: 2000,
        message: 'NO discarded the unsaved chord',
      });
      await tap('TRIG 1');
      await hold('PTN', 'KEYBOARD');
      await backOnSrc();
      expect(await cf(keyboardMode), 'the toggle leaves native KEYBOARD off').toBe(0);

      await tap('MOD');
      const audioDestination = () => soundParam(0, 4);
      await setDestination(audioDestination, CHORD_MEMORY, 'audio CHORD MEMORY');
      await setDestination(audioDestination, KEY, 'audio KEY');
      await setDestination(audioDestination, ARP_PATTERN, 'audio ARP PATTERN');

      await hold('TRK', `TRIG ${MIDI_TRACK}`);
      await selectDt2(sessionRt(session), MIDI_TRACK, 5, 6);
      await tap('SRC');
      if (!((await cf(0x44e3b9e8)) & 1)) await hold('FUNC', 'PUSH A'); // Enable the MIDI channel.
      await turn(1, 4);
      expect((await cf(0x44e3b9e8)) & 1).toBe(1);
      await writeLong(0x44e3b9e0, 1); // DIN output.
      await writeLong(0x42936872, 0); // Auto Channel 1.
      await writeLong(0x429368ca, 3); // USB and DIN input.
      await writeLong(0x429368ee, 1); // Receive Notes.

      for (let page = 0; page < 4; page++) await tap('PAGE TRIG');
      await turn(1, 12); // POLY on.
      for (let move = 0; move < 3; move++) await turn(8, 30); // CHRD to its last value, SCALE.
      await turn(8, -20); // SCALE → TONE → ROOT → PROG → USER → BUILD.
      await tap('PUSH H');
      await turn(1, 4); // KEY: C major.
      await tap('LEFT'); // MEMORY.

      const root = (pitch: number, down: boolean) =>
        session.client.call('midi.usb.in', { bytes: [down ? 0x90 : 0x80, pitch, down ? 100 : 0] });
      const outgoing = async () => {
        const { hex } = await session.client.call<{ hex: string }>('midi.out', {});
        return [...Buffer.from(hex.replaceAll(/\s/g, ''), 'hex')].filter((byte) => byte < 0xf8);
      };
      const pitches = (bytes: number[], on: boolean, ordered = false) => {
        const notes: number[] = [];
        for (let i = 0; i + 2 < bytes.length; i++) {
          const command = bytes[i]! & 0xf0;
          const pitch = bytes[i + 1]!;
          const velocity = bytes[i + 2]!;
          if (
            (command === 0x80 || command === 0x90) &&
            pitch < 128 &&
            velocity < 128 &&
            (command === 0x90 && velocity > 0) === on
          )
            notes.push(pitch);
        }
        return ordered ? notes : notes.toSorted((a, b) => a - b);
      };
      const chord = async (trigger: number | string, wanted: number[], label: string, held?: () => Promise<void>) => {
        const play = (down: boolean) => typeof trigger === 'string' ? edge(trigger, down) : root(trigger, down);
        await outgoing();
        const read = async (on: boolean, wire: number[] = []) =>
          pollEmulated(
            session,
            async () => {
              wire.push(...(await outgoing()));
              return pitches(wire, on);
            },
            (actual) => actual.length >= wanted.length,
            { emulatedMs: 3000, intervalMs: 5, message: label },
          );
        await play(true);
        try {
          const onset: number[] = [];
          expect(await read(true, onset), label + ' note-ons').toEqual(wanted);
          expect(pitches(onset, false), label + ' sounds every note before releasing any').toEqual([]);
          if (held) await held();
        } finally {
          await play(false);
        }
        expect(await read(false), label + ' note-offs').toEqual(wanted);
      };
      const snapshot = async (label: string) => {
        // A MIDI note can land mid-refresh. Avoid pairing its new chord
        // name with the previous pitches in the same OLED capture.
        let prior = '';
        const frame = await pollEmulated(
          session,
          pixels,
          (next) => {
            const body = region(next, 23, 11, 100, 53);
            const stable = body === prior;
            prior = body;
            return stable;
          },
          { emulatedMs: 1200, intervalMs: 60, message: label + ' stable OLED' },
        );
        writeFileSync(path.join(session.runDir, label + '.png'), oledPng(frame));
        return frame;
      };
      await chord(60, [60, 64, 67], 'C major used to store M1', () => hold('FUNC', 'TRIG 13'));
      await tap('TRIG 13');
      await tap('PUSH F');
      await chord(62, [62, 66, 69, 72], 'F adds a temporary seventh to the transposed M1');
      await snapshot('performance-memory');
      await tap('TRIG 13');
      await chord(62, [62, 66, 69], 'first tap restores the stored triad');
      await tap('TRIG 13');
      await tap('LEFT');
      await tap('PUSH F');
      await chord(62, [62, 65, 69, 72], 'F adds the diatonic seventh in BUILD');
      await snapshot('performance-chord');
      await tap('PUSH F');
      await tap('NO');

      const rows = Buffer.concat([Buffer.alloc(8, 0x71), Buffer.alloc(8, 0x31)]);
      const panelLeds = async () => Buffer.from((await session.leds()).leds, 'hex');
      const splitLights = () =>
        pollEmulated(
          session,
          panelLeds,
          (leds) => leds[1] === 0x71 && leds.subarray(25, 41).equals(rows),
          { emulatedMs: 2000, message: 'Split lights KEYBOARD, white upper pads and blue lower pads' },
        );
      const regularKeyboard = (on: boolean) =>
        pollEmulated(
          session,
          async () => ({ active: await cf(keyboardMode), leds: await panelLeds(), views: await stack() }),
          ({ active, leds, views }) =>
            Boolean(active) === on && leds[1] === (on ? 0x71 : 0x01) && !leds.subarray(25, 41).equals(rows) &&
            !views.some((v) => v.opaque),
          { emulatedMs: 2000, message: on ? 'plain KB returns to the single-track keyboard' : 'stock KB switches off' },
        );
      const splitPage = (page: 0 | 1 | 2) =>
        pollEmulated(
          session,
          panelLeds,
          (leds) => leds[1] === 0x71 && [0, 1, 2].every((i) => leds[41 + i] === (i === page ? 0x21 : 0x0a)),
          { emulatedMs: 2000, message: 'Split keeps KEYBOARD lit and indicates page ' + (page + 1) },
        );
      const openLinks = async () => {
        await open('TRK');
        await splitPage(0);
        await tap('PAGE');
        await splitPage(1);
        await tap('PAGE');
        await splitPage(2);
        await tap('YES'); // Turn off the two-row split while editing per-track links.
      };
      const targetCell = (frame: Buffer) => region(frame, 0, 14, 32, 12);
      const zoneCell = (frame: Buffer) => litPixels(frame, 96, 128, 38, 64);
      await openLinks();
      const t2 = await snapshot('split-links-t02');
      expect(zoneCell(t2), 'LINKS opens on the selected BUILD track').toBeGreaterThan(0);
      await turn(1, -4); // A selects a destination without changing the active track.
      const t1 = await snapshot('split-links-t01');
      expect(targetCell(t1)).not.toBe(targetCell(t2));
      expect(zoneCell(t1), 'T01 has no BUILD zone').toBe(0);
      await turn(1, 4);
      await turn(8, 24); // H reserves C5 for chord roots on T02.
      const zone = await snapshot('split-links-zone');
      expect(targetCell(zone)).toBe(targetCell(t2));
      expect(region(zone, 96, 38, 32, 26)).not.toBe(region(t2, 96, 38, 32, 26));
      await chord(62, [62, 65, 69], 'C5 zone roots still play the chord');
      await chord(74, [74], 'C6 melody bypasses chord expansion');
      await turn(8, -24); // ZONE off. Only the pattern split should route the next notes.
      await tap('NO');
      await regularKeyboard(false);

      // T02 is a MIDI chord track. Put T01, a stock sample track, on the
      // upper row. The shortcut leaves the stock keyboard and track alone.
      await open('TRK');
      await splitLights();
      expect(await cf(keyboardMode), 'opening Split leaves native KEYBOARD off').toBe(0);
      await chord('TRIG 10', [62, 65, 69], 'Split plays D minor immediately without YES', async () => {
        await light(10, 0x11);
        await tap('KEYBOARD');
        await regularKeyboard(true);
      });
      await chord('TRIG 10', [69, 72, 76], 'the same pad now plays A minor on the selected BUILD track');
      await chord('TRIG 1', [60, 64, 67], 'the upper row plays the BUILD root even in a stock keyboard gap');
      await open('TRK');
      await splitLights();
      await tap('KEYBOARD'); // Already in native KEYBOARD when Split opened.
      await regularKeyboard(true);
      await tap('KEYBOARD');
      await regularKeyboard(false);
      await open('TRK');
      await splitLights();
      await tap('PUSH A');
      await light(3, 0x71);
      await light(1, 0x02);
      await tap('TRIG 1');
      await splitLights();
      await hold('TRK', 'TRIG 1');
      await tap('PUSH E');
      await light(2, 0x71);
      await tap('TRIG 2');
      await hold('TRK', 'TRIG 2');
      await splitLights();
      const caption = (frame: Buffer) => region(frame, 94, 0, 34, 10);
      await splitPage(0);
      const rowCaption = caption(await snapshot('split-rows'));
      await tap('PAGE');
      await splitPage(1);
      const midiPage = await snapshot('split-midi-page');
      const midiCaption = caption(midiPage);
      expect(midiCaption, 'PAGE changes the Split header').not.toBe(rowCaption);
      await tap('LEFT');
      await splitPage(0);
      expect(caption(await snapshot('split-rows-left'))).toBe(rowCaption);
      await tap('PAGE');
      await splitPage(1);
      await tap('PAGE');
      await splitPage(2);
      const linksCaption = caption(await snapshot('split-links-page'));
      expect(linksCaption).not.toBe(midiCaption);
      await tap('PAGE');
      await splitPage(0);
      await tap('LEFT');
      await splitPage(2);
      expect(caption(await snapshot('split-links-left'))).toBe(linksCaption);
      await tap('RIGHT');
      await splitPage(0);
      await tap('RIGHT');
      await splitPage(1);
      const learnPrompt = (frame: Buffer) => region(frame, 32, 56, 96, 8);
      const splitPoint = (frame: Buffer) => region(frame, 0, 16, 32, 10);
      await tap('PUSH A');
      await pollEmulated(
        session,
        pixels,
        (frame) => caption(frame) === midiCaption && learnPrompt(frame) !== learnPrompt(midiPage),
        { emulatedMs: 2000, message: 'Split prompts for a MIDI key' },
      );
      await outgoing();
      await root(70, true);
      try {
        // The UI saves the learned note on its next pass. Closing Split sooner cancels it.
        await pollEmulated(
          session,
          pixels,
          (frame) => learnPrompt(frame) === learnPrompt(midiPage) && splitPoint(frame) !== splitPoint(midiPage),
          { emulatedMs: 2000, message: 'Split displays the new MIDI point and leaves learn mode' },
        );
      } finally {
        await root(70, false);
      }
      expect(caption(await snapshot('split-midi'))).toBe(midiCaption);
      expect(await outgoing(), 'MIDI learn consumes the note').toEqual([]);
      await splitShortcut();
      await regularKeyboard(false);
      expect(await cf(keyboardMode), 'toggling Split leaves native KEYBOARD off').toBe(0);
      const lead = async (down: boolean) =>
        pollEmulated(
          session,
          () => cf(sym('tk_native_audio_active')),
          (mask) => Boolean(mask & 1) === down,
          { emulatedMs: 2000, message: 'T01 lead ' + (down ? 'starts' : 'ends') },
        );
      await chord(62, [62, 65, 69], 'T02 holds D minor under an independent T01 lead', async () => {
        await root(70, true); // The learned split point itself belongs to the upper row.
        try {
          await lead(true);
        } finally {
          await root(70, false);
        }
        await lead(false);
        expect(await outgoing(), 'the melody never doubles onto the MIDI chord track').toEqual([]);
      });
      await tap('KEYBOARD');
      try {
        await splitLights();
        await chord('TRIG 13', [67, 71, 74], 'the fifth degree on pad 13 plays a full chord', async () => {
          await edge('TRIG 2', true);
          try {
            await lead(true);
            await light(2, 0x11);
            await light(13, 0x11);
          } finally {
            await edge('TRIG 2', false);
          }
          await lead(false);
          await light(2, 0x71);
          await light(13, 0x11);
          expect(await outgoing(), 'the lead pad leaves the held chord sounding').toEqual([]);
        });
        await splitLights();
      } finally {
        await tap('KEYBOARD');
      }
      await regularKeyboard(true);
      await tap('KEYBOARD');
      await regularKeyboard(false);
      await open('TRK');
      await splitLights();
      await tap('PUSH A');
      await light(2, 0x02);
      await light(1, 0x71); // Upper row still assigned to T01.
      await tap('NO');
      await tap('YES'); // Split off, preserving both row assignments.
      await tap('NO');
      await regularKeyboard(false);
      const settings = async () => {
        const pattern = await cf(sym('pattern_slots'));
        expect(pattern, 'A01 has a saved track keyboard attachment').toBeGreaterThan(0);
        return words(pattern, (2 * TRACK_CONFIG_BYTES) / 4);
      };
      const saved = await settings();
      await tap('MOD');
      const midiDestination = () => half(MIDI_LFO1 + 8);
      await setDestination(midiDestination, CHORD_MEMORY, 'MIDI CHORD MEMORY');

      // Only prime the oscillator's native controls. The destination must come
      // from the picker above. Zero speed makes either square polarity stable.
      await writeHalfwords(MIDI_LFO1 + 2, CENTER, 0x0c00, CENTER); // SPD, MULT, FADE.
      await writeHalfwords(MIDI_LFO1 + 10, 0x0200, 0, 0, CENTER); // SQR, SPH, FRE, DEP.
      const literal = portAnchorAddress(DEVICE, session.options.firmware, 'cf.track_keys.site.mod_midi_lfo_literal');
      const lfo = (await half(literal)) * 0x10000 + (await half(literal + 2)) + (MIDI_TRACK - 1) * 0x78;
      const output = async (target: number, accept: (value: number) => boolean) =>
        pollEmulated(
          session,
          async () => {
            const dest = (await cf(lfo + 0x18)) | 0;
            const sample = (await cf(lfo + 0x1c)) | 0;
            return { dest, sample };
          },
          ({ dest, sample }) => dest === -target && accept(sample),
          {
            emulatedMs: 3000,
            message: `MIDI LFO delivers the requested depth for 0x${target.toString(16)}`,
          },
        );
      const setDepth = (depth: number) => writeHalfwords(MIDI_LFO1 + 0x10, depth);
      const offset = async (target: number, step: number, range: number) => {
        const steps = (sample: number) => Math.round((Math.abs(sample) * range) / 0x8000);
        const depth = Math.round((0x4000 * step) / range);
        await setDepth(CENTER + depth);
        const { sample } = await output(target, (value) => steps(value) === step);
        if (sample < 0) await setDepth(CENTER - depth);
        await output(target, (value) => value > 0 && steps(value) === step);
      };

      await output(CHORD_MEMORY, (value) => value === 0);
      await chord(62, [62, 65, 69], 'zero depth plays D minor from C major BUILD');
      await offset(CHORD_MEMORY, 1, 4);
      await chord(62, [62, 66, 69], 'M1 modulates the D root to a major chord');
      await setDepth(CENTER);
      await setDestination(midiDestination, KEY, 'MIDI KEY');
      await output(KEY, (value) => value === 0);
      await chord(62, [62, 65, 69], 'changing the destination keeps the saved key at zero depth');
      await offset(KEY, 2, 12);
      await chord(62, [62, 66, 69], 'KEY shifts C major to D major');
      await setDepth(CENTER);
      await output(KEY, (value) => value === 0);
      await chord(62, [62, 65, 69], 'removing modulation restores the saved BUILD');
      expect(await settings(), 'both saved keyboard records retain their exact bytes').toEqual(saved);

      // Compose on the MIDI track so each manual move can be heard on the wire.
      for (let page = 0; page < 4; page++) await tap('PAGE TRIG');
      await turn(8, 8); // CHRD: BUILD → USER → PROG.
      await tap('PUSH H');
      await tap('TRIG 1');
      // Explicit MAJ + 7 (C7) previously disabled
      // all three moves. Test all four actual panel lights and MIDI chords.
      await turn(2, 12);
      await turn(3, 8);
      await snapshot('map-keys');
      await tap('PUSH E');
      await snapshot('map-active');
      await tap('PUSH E');
      await turn(5, 4);
      await snapshot('map-ready');
      await tap('PUSH E');
      await pollEmulated(
        session,
        async () => Buffer.from((await session.leds()).leds, 'hex').subarray(37, 41),
        (v) => v.equals(Buffer.from([0x61, 0x71, 0x71, 0x21])),
        { emulatedMs: 2000, message: 'MAP C7 lights P, L, R and HOME in C major' },
      );
      const degrees = await snapshot('map-degrees');
      const inversion = (frame: Buffer) => region(frame, 72, 11, 22, 6);
      // Exclude the destination list on the right, which flashes the last pad.
      const lattice = (frame: Buffer) => region(frame, 0, 21, 70, 41);
      await turn(4, 4);
      await pollEmulated(
        session,
        pixels,
          (frame) => inversion(frame) !== inversion(degrees) && lattice(frame) === lattice(degrees),
        { emulatedMs: 2000, message: 'D shows the inversion above the unchanged Tonnetz' },
      );
      await turn(4, -4);
      const move = async (pad: number, expected: number[], alternate = false) => {
        await outgoing();
        if (alternate) await hold('FUNC', 'TRIG ' + pad);
        else await tap('TRIG ' + pad);
        const wire: number[] = [];
        const played = await pollEmulated(
          session,
          async () => {
            wire.push(...(await outgoing()));
            return pitches(wire, true);
          },
          (notes) => notes.length >= expected.length,
          { emulatedMs: 2000, message: 'whole MAP chord on TRIG ' + pad },
        );
        expect(played, (alternate ? 'FUNC + ' : '') + 'TRIG ' + pad).toEqual(expected);
      };
      // Only the resting map has the full two-pixel edge between root and
      // fifth. Its second row faces the third, above for major, below for minor.
      // Check where the fold lands even if the host misses intermediate frames.
      const fold = async (pad: number, notes: [number, number, number, ...number[]], label: string) => {
        const y = 40 + Number(notes[1] - notes[0] === 3);
        let prior = lattice(await pixels());
        const frames: Buffer[] = [];
        const [, settled] = await Promise.all([
          move(pad, notes),
          pollEmulated(
            session,
            pixels,
            (frame) => {
              if (litPixels(frame, 26, 43, y, y + 2) === 34) return true;
              const map = lattice(frame);
              if (map !== prior) frames.push(frame);
              prior = map;
              return false;
            },
            { emulatedMs: 2000, intervalMs: 8, message: label + ' settles on the new Tonnetz triangle' },
          ),
        ]);
        frames.forEach((frame, i) => writeFileSync(path.join(session.runDir, label + '-fold-' + i + '.png'), oledPng(frame)));
        writeFileSync(path.join(session.runDir, label + '.png'), oledPng(settled));
        return settled;
      };
      const home = [60, 64, 67, 70];
      const parallel = await fold(13, [60, 63, 67, 70], 'map-parallel'); // Cm7
      // Parallel exchanges the highlighted third across the shared C–G edge.
      const upperTip = (frame: Buffer) => litPixels(frame, 27, 42, 22, 29);
      const lowerTip = (frame: Buffer) => litPixels(frame, 27, 42, 54, 61);
      expect(upperTip(parallel), 'E above the edge loses its highlight').toBeLessThan(upperTip(degrees));
      expect(lowerTip(parallel), 'D# below the edge gains the highlight').toBeGreaterThan(lowerTip(degrees));
      await move(13, home);
      await move(14, [64, 67, 71, 74]); // Em7
      await move(14, home);
      await move(15, [69, 72, 76, 79]); // Am7
      await move(16, home);
      await pollEmulated(session, pixels, (frame) => lattice(frame) === lattice(degrees), {
        emulatedMs: 2000,
        message: 'HOME restores the original C7 Tonnetz after Am7',
      });
      await turn(3, -8); // EXT: C7 back to the C major triad. MAP targets follow the new voicing.
      await move(13, [60, 63, 67]);
      await move(13, [60, 64, 67]);
      await edge('FUNC', true);
      try {
        // FUNC changes the pad destinations, not the chord or the C–G edge.
        // The little 13 below that edge only describes a parallel move.
        const edgeCG = (frame: Buffer) => region(frame, 17, 38, 35, 7);
        const face13 = (frame: Buffer) => litPixels(frame, 32, 37, 47, 52);
        expect(face13(degrees)).toBeGreaterThan(0);
        await pollEmulated(
          session,
          pixels,
          (frame) => face13(frame) === 0 && edgeCG(frame) === edgeCG(degrees),
          { emulatedMs: 2000, message: 'FUNC keeps the C–G edge while switching to transpositions' },
        );
        await snapshot('map-func');
        await move(13, [67, 71, 74]); // Up a fifth.
      } finally {
        await edge('FUNC', false);
      }
      await move(14, [60, 64, 67], true); // Down a fifth.
      await move(15, [62, 66, 69], true); // Up a whole tone, preserving major quality.
      await move(16, [60, 64, 67], true);
      // Without REC, NEXT cannot advance or save. YES returns to the
      // timeline and leaving the draft must not place a change either.
      await tap('PUSH H');
      await tap('YES');
      await light(1, 0x71);
      await tap('RIGHT');
      await light(2, 0x71);
      await light(1, 0x01);
      await tap('LEFT');
      await light(1, 0x71);
      await tap('NO'); // Close the shared editor before opening it through PTN.
      await open(); // Write the same chords from the pattern-level shortcut.
      await light(1, 0x71);
      await turn(5, 4);
      await tap('PUSH E'); // KEYS → MAP.
      const initialMap = await snapshot('chords-map');
      // Borrow the grid for one write, then return to playing MAP.
      const saveNext = async () => {
        await tap('RECORD');
        try {
          await tap('PUSH H');
        } finally {
          await tap('RECORD');
        }
      };
      // NEXT advances one step. Advance three more to leave a beat between
      // changes. Each inherits the saved chord, so 15 → 14 → 13 gives Am → F → Fm.
      const nextBeat = async () => {
        await saveNext();
        for (let step = 0; step < 3; ++step) await tap('RIGHT');
      };
      await nextBeat();

      // Audition a distant draft at step 5 before replacing it with Am. Set
      // MIN first so the root encoder can leave the seven notes of C major.
      await turn(2, -4);
      await turn(1, 24);
      const sharp = await snapshot('map-draft-f-sharp');
      // The highlighted root moves from x=20 to x=61 on the wider audition map.
      const editorRoot = (frame: Buffer) => region(frame, 17, 38, 7, 7);
      const previewRoot = (frame: Buffer) => region(frame, 58, 31, 7, 7);
      const c = editorRoot(initialMap);
      const fs = editorRoot(sharp);
      expect(fs, 'F# and C have distinct root labels').not.toBe(c);
      await outgoing();
      await hold('FUNC', 'PUSH A');
      const start = await pollEmulated(session, pixels, (frame) => previewRoot(frame) === c, {
        emulatedMs: 1000,
        intervalMs: 8,
        message: 'MAP audition starts at the saved C triangle',
      });
      // Count changes to the lattice only. The step and the timeline keep
      // moving even if the camera were to jump directly to the destination.
      const camera = (frame: Buffer) => region(frame, 23, 20, 100, 30);
      const frames = new Map([[camera(start), start]]);
      const jumpWire: number[] = [];
      await pollEmulated(
        session,
        async () => {
          const frame = await pixels();
          jumpWire.push(...(await outgoing()));
          const map = camera(frame);
          if (!frames.has(map)) frames.set(map, frame);
          return previewRoot(frame) === fs && pitches(jumpWire, true).length >= 6;
        },
        (arrived) => arrived,
        { emulatedMs: 1500, intervalMs: 8, message: 'MAP lands on the F#m draft and plays it' },
      );
      await tap('PUSH A');
      jumpWire.push(...(await outgoing()));
      Array.from(frames.values()).forEach((frame, i) =>
        writeFileSync(path.join(session.runDir, 'map-zoom-' + String(i).padStart(2, '0') + '.png'), oledPng(frame)),
      );
      expect(frames.size, 'at least two intermediate views between the two settled triangles').toBeGreaterThanOrEqual(4);
      expect(pitches(jumpWire, true), 'only C and F#m sound during camera travel').toEqual([60, 64, 66, 67, 69, 73]);
      await move(1, [60, 64, 67]); // Restore C on the same step without saving F#m.
      await pollEmulated(session, pixels, (frame) => editorRoot(frame) === c, {
        emulatedMs: 1000,
        message: 'TRIG 1 resets the draft to C',
      });
      const am = await fold(15, [69, 72, 76], 'map-am');
      await nextBeat();
      await fold(14, [65, 69, 72], 'map-f');
      await nextBeat();
      await fold(13, [65, 68, 72], 'map-fm');
      await saveNext();
      // Preview the saved progression with no trigs or transport.
      const sequence = [[60, 64, 67], [69, 72, 76], [65, 69, 72], [65, 68, 72]];
      const playhead = (first: number) =>
        pollEmulated(
          session,
          async () => Buffer.from((await session.leds()).leds, 'hex').subarray(24 + first, 28 + first),
          (lights) => lights.includes(0x71),
          { emulatedMs: 1000, intervalMs: 10, message: 'preview playhead on beat starting at ' + first },
        );
      const previewWire: number[] = [];
      await outgoing();
      await hold('FUNC', 'PUSH A');
      for (const [index, expected] of sequence.entries()) {
        const played = await pollEmulated(
          session,
          async () => {
            previewWire.push(...(await outgoing()));
            return pitches(previewWire, true, true).slice(3 * index, 3 * index + 3);
          },
          (notes) => notes.length === 3,
          { emulatedMs: 1500, intervalMs: 10, message: 'MAP audition chord ' + (index + 1) },
        );
        expect(played.toSorted((a, b) => a - b)).toEqual(expected);
        if (index === 1) {
          await playhead(5);
          const settled = await pollEmulated(session, pixels, (frame) => previewRoot(frame) === editorRoot(am), {
            emulatedMs: 1000,
            intervalMs: 8,
            message: 'the neighbouring fold settles on Am',
          });
          writeFileSync(path.join(session.runDir, 'map-sequence.png'), oledPng(settled));
        }
      }
      await tap('PUSH A'); // Stop without leaving MAP.
      await light(16, 0x21);
      await turn(5, -4); // Same command in active KEYS.
      await outgoing();
      await hold('FUNC', 'PUSH A');
      await playhead(1);
      const piano = await pollEmulated(session, pixels, (frame) => litPixels(frame, 52, 95, 22, 37) > 300, {
        emulatedMs: 1000,
        intervalMs: 8,
        message: 'KEYS keeps its piano keyboard during audition',
      });
      writeFileSync(path.join(session.runDir, 'map-sequence-keys.png'), oledPng(piano));
      const learnWire = await outgoing();
      expect(pitches(learnWire, true)).toEqual(sequence[0]);
      await tap('NO'); // Stop, keep the editor and cursor.
      await pollEmulated(
        session,
        async () => {
          learnWire.push(...(await outgoing()));
          return pitches(learnWire, false);
        },
        (released) => released.length >= 3,
        { emulatedMs: 1000, intervalMs: 10, message: 'NO releases the entire KEYS chord' },
      );
      expect(pitches(learnWire, false)).toEqual(sequence[0]);
      await turn(5, 4);
      await tap('PUSH E'); // Return to step selection after NEXT saved Fm on step 13.
      await light(14, 0x71);
      // Save a temporary Fm on step 16. NEXT stops at the pattern boundary
      // and crosses the page boundary on a longer pattern.
      const length = await half(selectedPattern + 0x1db74);
      expect(length).toBeGreaterThanOrEqual(16);
      await tap('TRIG 16');
      await tap('PUSH E');
      await saveNext();
      await tap('PUSH E');
      await snapshot('map-after-next');
      if (length > 16) {
        await light(1, 0x71); // Step 17 on page 2.
        await tap('LEFT');
      }
      await light(16, 0x41); // Saved steps are yellow outside record mode.
      await hold('FUNC', 'NO'); // An unarmed erase cannot remove Fm.
      await tap('LEFT');
      await light(15, 0x71);
      await light(16, 0x41);
      await tap('RECORD');
      try {
        await light(16, 0x11); // The same stored step turns red on arming.
        await tap('TRIG 16'); // GRID RECORDING clears only the temporary change.
        await light(16, 0x01);
        await tap('TRIG 14'); // Stamp the current Fm, leaving the original at 13.
        await light(14, 0x11);
        await tap('RIGHT');
        await light(14, 0x11);
        await tap('TRIG 14'); // Clear just the stamped change.
        await light(14, 0x01);
        await light(16, 0x01);
        await light(13, 0x11);
      } finally {
        await tap('RECORD');
      }
      await light(14, 0x71); // The empty selection turns white after leaving GRID.
      await tap('TRIG 13');
      await light(13, 0x41);
      await tap('RIGHT'); // The saved change stays yellow with the cursor on or off it.
      await light(14, 0x71);
      await light(13, 0x41);
      await tap('LEFT');
      await light(13, 0x41);
      await light(14, 0x01);
      // Leave the cursor on Fm with MAP set to step selection. There are
      // no trigs, held keys or auditions to drive the camera.
      const position = sym('pp_position');
      const editor = chordRow(await snapshot('map-transport-editor'));
      await outgoing();
      await tap('PLAY');
      try {
        const maps = new Set<string>();
        const playing = await pollEmulated(
          session,
          pixels,
          (frame) => {
            if (maps.size || previewRoot(frame) === c) maps.add(camera(frame));
            return maps.size > 0 && previewRoot(frame) === editorRoot(am);
          },
          { emulatedMs: 1500, intervalMs: 8, message: 'PLAY moves the MAP view from C to Am' },
        );
        const state = await words(position + 20, 3);
        expect(state[0]! & 3, 'local PLAY leaves the regular pattern stopped').toBe(0);
        expect(maps.size, 'the map animates between C and Am').toBeGreaterThan(2);
        writeFileSync(path.join(session.runDir, 'map-transport.png'), oledPng(playing));
      } finally {
        await tap('STOP');
      }
      const local = pitches(await outgoing(), true);
      expect(local, 'the selected track plays C then Am').toEqual(
        [...sequence[0]!, ...sequence[1]!].toSorted((a, b) => a - b),
      );
      await light(13, 0x41);
      await pollEmulated(session, pixels, (frame) => chordRow(frame) === editor, {
        emulatedMs: 1000,
        message: 'STOP restores the original Fm editor and step',
      });

      // In KEYS step selection, the stopped editor shows Fm. During PLAY
      // its encoder values must not overprint the live C chord or piano.
      await turn(5, -4);
      const stoppedKeys = await snapshot('keys-transport-editor');
      const octave = region(piano, 52, 22, 43, 15);
      expect(litPixels(stoppedKeys, 82, 125, 48, 63), 'KEYS shows a piano before PLAY').toBeGreaterThan(300);
      await tap('PLAY');
      try {
        const playing = await pollEmulated(session, pixels, (frame) => region(frame, 82, 48, 43, 15) === octave, {
          emulatedMs: 1500,
          intervalMs: 8,
          message: 'the first live octave matches the clean C piano from audition',
        });
        expect(litPixels(playing, 23, 43, 13, 18), 'live chord name').toBeGreaterThan(0);
        expect(litPixels(playing, 50, 90, 13, 18), 'space between chord name and pitches').toBe(0);
        expect(litPixels(playing, 95, 127, 13, 18), 'live chord spelling').toBeGreaterThan(0);
        for (const x of [33, 59, 85, 111])
          expect(litPixels(playing, x - 10, x + 11, 23, 28), 'visible A–D value').toBeGreaterThan(0);
        writeFileSync(path.join(session.runDir, 'keys-transport.png'), oledPng(playing));
      } finally {
        await tap('STOP');
      }
      const upperRow = (frame: Buffer) => region(frame, 23, 12, 104, 27);
      await pollEmulated(session, pixels, (frame) => upperRow(frame) === upperRow(stoppedKeys), {
        emulatedMs: 1200,
        message: 'STOP restores the Fm draft, keyboard and cursor',
      });

      // The BUILD keyboard has no following note trigs. Read the actual TRIG
      // lights so a stale overlay or a stock repaint can't pass as a chord.
      await tap('NO');
      await turn(8, -8); // PROG → USER → BUILD.
      await tap('PUSH H');
      const builderLights = async (root: number, other: number[], label: string) =>
        pollEmulated(
          session,
          async () => Buffer.from((await session.leds()).leds, 'hex').subarray(25, 37),
          (pads) =>
            pads[root] === 0x41 &&
            other.every((pc) => pads[pc] === 0x72) &&
            pads[2] === 0x42 &&
            pads[1] === 0x01,
          { emulatedMs: 1500, intervalMs: 10, message: 'BUILD lights ' + label + ' during PLAY' },
        );
      await tap('PLAY');
      try {
        await builderLights(0, [4, 7], 'C');
        await builderLights(9, [0, 4], 'Am');
      } finally {
        await tap('STOP');
      }
      await light(3, 0x41); // D is back to its normal scale brightness.
      await tap('NO');
      await turn(8, 8); // Restore PROG.
      await open();
      await tap('TRIG 1');
      for (const pad of [1, 5, 9, 13]) await light(pad, 0x41);
      await tap('NO');
      // Set OCT on the track's KEYS page so the native note defaults do
      // not change the register of the four MIDI chords.
      await turn(5, 20); // NOTE → octave 5.
      const firstPageSteps = async (pattern: number, track: number) => {
        const flags = Buffer.from(await viewMemory(pattern + track * 0x6a5, 32));
        return Array.from({ length: 16 }, (_, step) => step).filter((step) => flags[2 * step + 1]! & 1);
      };
      const midiSteps = () => firstPageSteps(selectedPattern, MIDI_TRACK - 1);
      expect(await midiSteps(), 'CHORDS edits leave the native MIDI steps empty').toEqual([]);
      const beats = [0, 4, 8, 12];
      await tap('RECORD');
      try {
        for (const beat of beats) await tap('TRIG ' + (beat + 1));
      } finally {
        await tap('RECORD');
      }
      await pollEmulated(
        session,
        midiSteps,
        (steps) => steps.length === beats.length && steps.every((step, i) => step === beats[i]),
        { emulatedMs: 1500, message: 'native GRID RECORDING places the four MIDI trigs' },
      );
      await chord(60, [60, 64, 67], 'stopped PROG uses the written chord');
      const throughStep = async (last: number) => {
        const wire: number[] = [];
        await pollEmulated(
          session,
          async () => {
            wire.push(...(await outgoing()));
            return { flags: await cf(position + 20), step: await cf(position + 28) };
          },
          ({ flags, step }) => (flags & 3) === 3 && step >= last,
          { emulatedMs: 2000, intervalMs: 5, message: 'transport passes step ' + last },
        );
        wire.push(...(await outgoing()));
        return [...new Set(pitches(wire, true))];
      };
      await outgoing();
      await tap('PLAY');
      try {
        expect(await throughStep(1), 'C at step 1').toEqual([60, 64, 67]);
        expect(await throughStep(5), 'Am at step 5').toEqual([69, 72, 76]);
        expect(await throughStep(9), 'F at step 9').toEqual([65, 69, 72]);
        expect(await throughStep(13), 'Fm at step 13').toEqual([65, 68, 72]);
      } finally {
        await tap('STOP');
      }
      await chord(60, [60, 64, 67], 'stopping returns to the selected step');

      // A pattern LFO is track-local. An offset of +3 on T2 reaches PULSE
      // from OFF, giving a complete C chord on the first beat instead of one
      // arp note. The saved pattern stays OFF and returns at zero depth.
      await tap('MOD');
      await setDepth(CENTER);
      await setDestination(midiDestination, ARP_PATTERN, 'MIDI ARP PATTERN');
      await output(ARP_PATTERN, (value) => value === 0);
      for (let page = 0; page < 3; ++page) await tap('PAGE TRIG');
      await turn(1, 12); // ARP on from the main page.
      await tap('PUSH B'); // ORDR → PATTERN.
      const plainArp = await settings();
      await chord(60, [60], 'plain ARP starts on the root');
      await offset(ARP_PATTERN, 3, 9);
      await chord(60, [60, 64, 67], 'PULSE plays a whole chord');
      expect(await settings(), 'modulation leaves the stored rhythm untouched').toEqual(plainArp);
      await setDepth(CENTER);
      await output(ARP_PATTERN, (value) => value === 0);
      await chord(60, [60], 'zero depth returns to plain ARP');
      await snapshot('performance-order');
      await turn(2, 8); // POCKET.
      await snapshot('performance-pattern');
      await tap('PUSH B');
      await chord(60, [60], 'editor B restores ordinary ARP');
      await tap('PUSH B');
      await chord(60, [60, 64, 67], 'editor B recalls the POCKET chord');
      await tap('NO');
      await tap('PAGE TRIG'); // KEYS.
      await openLinks();
      await turn(8, 24);
      expect(zoneCell(await snapshot('split-links-prog')), 'PROG has no BUILD zone').toBe(0);
      await tap('NO');
      await regularKeyboard(false);
      await tap('PUSH D'); // Strum.
      await turn(1, 12); // SLOP.
      await snapshot('performance-style');
      await tap('NO');
      // Enter over KEYS too. A tapped PTN leaves the stock selector waiting
      // for its number even after release. That number must not edit CHORDS.
      await open();
      await tap('PTN');
      await tap('TRIG 2');
      await pollEmulated(
        session,
        () => cf(0x4316501c),
        (p) => p === selectedPattern + 0x1db8c,
        {
          emulatedMs: 3000,
          message: 'PTN then TRIG 2 still selects A02 from CHORDS',
        },
      );
      await pollEmulated(session, stack, (views) => !views.some((v) => v.opaque), {
        emulatedMs: 2000,
        message: 'changing patterns closes the old pattern editor',
      });
      // A02 can contain factory trigs. Start with three clear lanes on
      // the emulator card and leave the third in focus for the whole take.
      await tap('SRC');
      await hold('TRK', 'TRIG 1');
      // Wait for the previous track selector to detach. Otherwise splitShortcut
      // can mistake that closing view for the next TRK press.
      await backOnSrc();
      await open('TRK');
      await splitLights();
      await tap('NO');
      await tap('RECORD');
      for (const track of [1, 2, 3]) {
        await hold('TRK', 'TRIG ' + track);
        await hold('FUNC', 'PLAY');
      }
      await tap('RECORD');
      const blank = await cf(0x4316501c);
      const recorded = async (track: number, step: number) => {
        const table = blank + 0x6a50;
        const index = await half(table + 0xc000 + 2 * (128 * track + step));
        expect(index, 'native note table has an entry').toBeLessThan(8192);
        return Buffer.from(await viewMemory(table + 6 * index, 6));
      };
      const steps = (track: number) => firstPageSteps(blank, track);
      const lanes = () => Promise.all([0, 1, 2].map(steps));
      expect(await lanes(), 'start on clear tracks').toEqual([[], [], []]);
      await hold('RECORD', 'STOP');
      await edge('KEYBOARD', true);
      try {
        await edge('TRIG 10', true);
        await tap('TRIG 2');
        await edge('TRIG 10', false);
        await tap('TRIG 3');
      } finally {
        await edge('KEYBOARD', false);
      }
      await tap('RECORD');
      expect(await lanes(), 'share one cursor then advance once, skipping the focused track').toEqual([[0], [0, 1], []]);
      expect((await recorded(0, 0))[2]).toBe(62);
      expect((await recorded(1, 0))[2]).toBe(77);
      const at = (step: number) =>
        pollEmulated(
          session,
          () => words(sym('pp_position') + 20, 3),
          (state) => (state[0]! & 3) === 3 && state[2] === step,
          { emulatedMs: 2800, intervalMs: 5, message: 'live recorder reaches step ' + (step + 1) },
        );
      await hold('RECORD', 'PLAY');
      try {
        await at(4);
        await root(50, true);
        await at(6);
        await root(77, true);
        await at(8);
        await root(77, false);
        await at(11);
        await root(50, false);
        await at(12);
      } finally {
        await tap('STOP');
      }
      const lower = await steps(0);
      const upper = await steps(1);
      expect(lower).toHaveLength(2);
      expect(upper).toHaveLength(3);
      expect(await steps(2), 'live recording skips the focused track').toEqual([]);
      const bass = await recorded(0, lower[1]!);
      const melody = await recorded(1, upper[2]!);
      expect([bass[2], melody[2]]).toEqual([50, 77]);
      expect(bass[4], 'held chord gets its own finite LEN').toBeLessThan(127);
      expect(bass[4], 'the chord lasts longer than the lead').toBeGreaterThan(melody[4]!);
      await session.expectNoFault('track keyboard harmony modulation and two-track recording');
    },
  );
});
