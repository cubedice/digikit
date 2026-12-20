import { copyFileSync, mkdirSync, mkdtempSync } from 'node:fs';
import { join } from 'node:path';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { menuSelection } from '@digi/regression/runtime/menu-selection.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { selectDt2 } from '@digi/regression/runtime/project-kit.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { captureRemoteOled } from '@digi/regression/runtime/remote.ts';
import { ringWatch } from '@digi/regression/runtime/runtime-menu.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { sessionRt } from '@digi/regression/runtime/session-rt.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { litPixels, repoRoot, scheduledTurns } from '@digi/test-support';
import { emulatorRead } from '@digi/test-support/device/boot-window-emulator';
import { expect, test } from 'vitest';
import { trackKeyboardCard, trackKeyboardSymbols } from './track-card.ts';

describeOn('dt2', 'shared track keyboard MIDI ingress proof', () => {
  const handle = withSession({ ...trackKeyboardCard(liveOptions('dt2', { fresh: true })), dsp: 'sharc', restart: false });
  test(
    'keeps input ownership separate and routes built chords over MIDI',
    async () => {
      const { session } = handle;
      const image = await prepareRuntimePlanModulesOffline(
        session.options,
        session.runDir,
        session.runDir,
        ['DKRT_BOOT', 'DKRT_LOG', 'DKRT_LOG_COUNT', 'pp_position'],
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
      const { edge, tap, turn, turnsOpen } = acknowledgedPanel(session);
      const selectTrack = async (track: number) => {
        await edge('TRK', true);
        try {
          await tap(`TRIG ${track}`);
        } finally {
          await edge('TRK', false);
        }
      };
      const write = (addr: number, value: number) => {
        const bytes = Buffer.alloc(4);
        bytes.writeUInt32BE(value);
        return session.client.call('mem.cf.write', { addr, hex: bytes.toString('hex') });
      };
      const control = (port: 'usb' | 'din', bytes: number[]) =>
        session.client.call(port === 'usb' ? 'midi.usb.in' : 'midi.in', { bytes });
      const held = (track: number) => session.client.memPeek(0x44e086ec + (track - 1) * 4);
      const generated = async (track: number) => {
        const mask = await session.client.memPeek(sym('tk_native_audio_active'));
        return ((mask ?? 0) >> (track - 1)) & 1;
      };
      const expectHeld = (count: () => Promise<number | null>, n: number, message: string) =>
        pollEmulated(session, count, (actual) => actual === n, {
          emulatedMs: 3000,
          intervalMs: 20,
          message,
        });

      await selectTrack(1);
      for (let page = 0; page < 4; ++page) await tap(1);
      await turn(1, 12); // KEYS A, POLY.
      await write(0x429368ca, 3); // Native receive port mask, USB and DIN.
      await write(0x42936872, 0); // Auto Channel 1.
      await write(0x429368ee, 1); // Native Receive Notes flag.

      await control('usb', [0x90, 60, 100]);
      await expectHeld(() => generated(1), 1, 'USB Auto Channel drives the shared backend');
      expect(await held(1)).toBe(0);
      await control('din', [0x90, 60, 85]);
      await control('usb', [0x90, 60, 0]); // Zero-velocity note-on is release.
      await session.wait(120);
      expect(await generated(1)).toBe(1); // DIN still owns the shared pitch.
      await control('din', [0x80, 60, 0]);
      await expectHeld(() => generated(1), 0, 'last owner releases the shared pitch');

      await control('usb', [0x90, 60, 100]);
      await control('din', [0x90, 60, 85]);
      await control('usb', [0xb0, 64, 127]);
      await control('usb', [0x90, 60, 0]);
      await session.wait(120);
      expect(await generated(1)).toBe(1);
      await selectTrack(2);
      await control('din', [0x80, 60, 0]);
      await session.wait(120);
      expect(await generated(1)).toBe(1); // USB sustain outlasts the DIN release.
      expect(await held(2)).toBe(0);
      await control('usb', [0xb0, 64, 0]);
      await expectHeld(() => generated(1), 0, 'pedal release follows its owner after track selection');
      expect(await held(2)).toBe(0);

      // Both tracks listen to an ordinary input channel. The shared route
      // plays one generated note while the other destination stays native.
      await write(0x42936876, 1);
      await write(0x4293687a, 1);
      await control('din', [0x91, 67, 100]);
      await expectHeld(() => generated(1), 1, 'mixed channel listeners include the shared backend');
      await expectHeld(() => held(2), 1, 'mixed channel listeners retain the stock backend');
      await session.wait(120);
      expect(await generated(1)).toBe(1);
      expect(await held(1)).toBe(0);
      await control('din', [0x81, 67, 0]);
      await expectHeld(() => generated(1), 0, 'mixed release reaches the shared backend');
      await expectHeld(() => held(2), 0, 'mixed release reaches the stock backend');

      await selectTrack(1);
      await control('usb', [0x90, 64, 100]);
      await expectHeld(() => generated(1), 1, 'USB owner sounds before receive disable');
      await write(0x429368ca, 1);
      await expectHeld(() => generated(1), 0, 'disabling receive releases its owned note');
      await write(0x429368ca, 3);
      await session.wait(50);
      await control('usb', [0x90, 64, 100]);
      await expectHeld(() => generated(1), 1, 'fresh key works after receive is restored');
      await control('usb', [0x80, 64, 0]);
      await expectHeld(() => generated(1), 0, 'restored key has a matching release');

      const commits = () => session.client.memPeek(sym('tk_capture_committed'));
      const before = (await commits()) ?? 0;
      await edge('RECORD', true);
      try {
        await tap('PLAY');
      } finally {
        await edge('RECORD', false);
      }
      try {
        await session.wait(1500);
        await control('usb', [0x90, 60, 100, 0x90, 64, 95, 0x90, 67, 90]);
        await pollEmulated(session, commits, (n) => (n ?? 0) > before, {
          emulatedMs: 5000,
          intervalMs: 50,
          message: 'stock live recorder commits a USB performance recipe',
        });
        await control('usb', [0x80, 60, 0, 0x80, 64, 0, 0x80, 67, 0]);
      } finally {
        await tap('STOP');
      }

      await selectTrack(2);
      await selectDt2(sessionRt(session), 2, 5, 6);
      await tap('SRC');
      const channelEnabled = async () => ((await session.client.memPeek(0x44e3b9e8)) ?? 0) & 1;
      if (!(await channelEnabled())) {
        await edge('FUNC', true);
        try {
          await tap('PUSH A');
        } finally {
          await edge('FUNC', false);
        }
      }
      await turn(1, 4);
      expect(await channelEnabled()).toBe(1);
      await write(0x44e3b9e0, 1); // Stock MIDI output mask, DIN.

      for (let page = 0; page < 4; ++page) await tap('PAGE TRIG');
      await turn(1, 12); // POLY on.
      for (let move = 0; move < 3; ++move) await turn(8, 30); // CHRD to its last value, SCALE.
      await turn(8, -20); // SCALE → TONE → ROOT → PROG → USER → BUILD.
      await tap('PUSH H');
      await turn(1, 4); // KEY OFF → C major.
      await turn(3, 8); // EXT triad → 6 → 7.

      const outgoing = async () => {
        const { hex } = await session.client.call<{ hex: string }>('midi.out', {});
        return [...Buffer.from(hex.replaceAll(/\s/g, ''), 'hex')].filter((byte) => byte < 0xf8);
      };
      const noteEvents = (wire: number[]) => {
        const notes: { pitch: number; on: boolean }[] = [];
        for (let index = 0; index + 2 < wire.length; ++index) {
          const status = wire[index]! & 0xf0;
          const pitch = wire[index + 1]!;
          const velocity = wire[index + 2]!;
          if (pitch > 127 || velocity > 127) continue;
          if (status === 0x90 || status === 0x80)
            notes.push({ pitch, on: status === 0x90 && velocity > 0 });
        }
        return notes;
      };
      const pitches = (wire: number[], on: boolean) =>
        noteEvents(wire)
          .filter((note) => note.on === on)
          .map((note) => note.pitch)
          .toSorted((left, right) => left - right);
      const expectChord = async (send: (down: boolean) => Promise<unknown>, want: number[], label: string) => {
        await outgoing();
        const wire: number[] = [];
        const read = async (on: boolean) => {
          wire.push(...(await outgoing()));
          return pitches(wire, on);
        };
        await send(true);
        try {
          const on = await pollEmulated(session, () => read(true), (notes) => notes.length >= want.length, {
            emulatedMs: 3000,
            message: 'plays every pitch of ' + label,
          });
          expect(on).toEqual(want);
          expect(pitches(wire, false)).toEqual([]);
        } finally {
          await send(false);
        }
        const off = await pollEmulated(session, () => read(false), (notes) => notes.length >= want.length, {
          emulatedMs: 3000,
          message: 'releases every pitch of ' + label,
        });
        expect(off).toEqual(want);
      };

      const rootEdge = (pitch: number, down: boolean) =>
        control('usb', [down ? 0x90 : 0x80, pitch, down ? 100 : 0]);
      const expectUsbChord = (root: number, want: number[], label: string) =>
        expectChord((down) => rootEdge(root, down), want, label);
      const buildLeds = async (view: string, selected = -1) => {
        const expected = Buffer.from([
          // C major: C, D, E, F, G, A, B. TRIG 13–16 are the four types.
          0x41, 0x01, 0x41, 0x01, 0x41, 0x41, 0x01, 0x41, 0x01, 0x41, 0x01, 0x41,
          ...Array.from({ length: 4 }, (_, i) => i === selected ? 0x71 : 0x72),
        ]);
        await pollEmulated(
          session,
          async () => Buffer.from((await session.leds()).leds, 'hex').subarray(25, 41),
          (leds) => leds.equals(expected),
          { emulatedMs: 3000, message: view + ' shows the BUILD scale and qualifier selection' },
        );
      };

      await buildLeds('CHORD');
      await expectUsbChord(62, [62, 65, 69, 72], 'Dm7');
      await expectUsbChord(67, [67, 71, 74, 77], 'G7');
      await expectChord((down) => edge('TRIG 1', down), [60, 64, 67, 71], 'Cmaj7 from the panel root');
      await tap('UP');
      await expectChord((down) => edge('TRIG 1', down), [72, 76, 79, 83], 'Cmaj7 one octave up');
      await tap('DOWN');
      await edge('TRIG 15', true);
      try {
        await buildLeds('CHORD with MAJ held', 2);
        await expectUsbChord(62, [62, 66, 69, 72], 'D7 with a held MAJ pad');
      } finally {
        await edge('TRIG 15', false);
      }
      await buildLeds('CHORD with MAJ released', 2);
      await expectUsbChord(62, [62, 66, 69, 72], 'D7 after the MAJ pad is released');
      const expectDelta = async (gesture: () => Promise<unknown>, on: number[], off: number[], label: string) => {
        await outgoing();
        const wire: number[] = [];
        await gesture();
        await pollEmulated(
          session,
          async () => {
            wire.push(...(await outgoing()));
            return { on: pitches(wire, true), off: pitches(wire, false) };
          },
          (notes) => notes.on.length >= on.length && notes.off.length >= off.length,
          { emulatedMs: 3000, message: label },
        );
        // Let the DIN port finish any extra edges queued by the gesture.
        await session.wait(30);
        wire.push(...(await outgoing()));
        expect(pitches(wire, true), label + ' notes on').toEqual(on);
        expect(pitches(wire, false), label + ' notes off').toEqual(off);
      };

      await tap('NO'); // Leave CHORD. Keep BUILD selected on the track.
      await tap('KEYBOARD');
      try {
        await buildLeds('KEYBOARD after CHORD latched MAJ', 2);
        await tap('TRIG 15');
        await buildLeds('KEYBOARD after clearing MAJ: the D minor of the key lights MIN', 1);
        await expectDelta(() => edge('TRIG 3', true), [62, 65, 69, 72], [], 'KEYBOARD TRIG 3 plays Dm7');
        await expectDelta(() => tap('TRIG 15'), [66], [65], 'KEYBOARD MAJ latches the major third');
        await buildLeds('KEYBOARD with MAJ latched', 2);
        await expectDelta(() => tap('TRIG 14'), [65], [66], 'KEYBOARD MIN replaces the MAJ latch');
        await buildLeds('KEYBOARD with MIN latched', 1);
        await expectDelta(() => tap('TRIG 14'), [], [], 'clearing MIN preserves the scale’s minor third');
        await buildLeds('KEYBOARD after clearing MIN: the held D minor still lights MIN', 1);
        await expectDelta(() => edge('TRIG 3', false), [], [62, 65, 69, 72], 'KEYBOARD releases the whole Dm7');
        await edge('KEYBOARD', true);
        try {
          await tap('UP');
        } finally {
          await edge('KEYBOARD', false);
        }
        await expectChord((down) => edge('TRIG 3', down), [74, 77, 81, 84], 'KEYBOARD Dm7 one octave up');
      } finally {
        // Switching off drains any notes left held by a failed assertion.
        await tap('KEYBOARD');
      }
      await expectDelta(() => tap('TRIG 3'), [], [], 'with KEYBOARD off TRIG 3 no longer plays the MIDI track BUILD root');
      await selectTrack(2); // TRIG 3 selected its own track outside KEYBOARD.
      await tap('PUSH H'); // Return to the Builder for the recording and editing checks below.
      await expectChord((down) => edge('TRIG 3', down), [74, 77, 81, 84], 'CHORD inherits the KEYBOARD octave');
      await expectUsbChord(62, [62, 65, 69, 72], 'USB Dm7 retains its absolute pitch');
      await tap('DOWN'); // Restore this track's original keyboard octave.

      await expectDelta(() => rootEdge(62, true), [62, 65, 69, 72], [], 'begin held Dm7');
      await expectDelta(() => tap('TRIG 15'), [66], [65], 'MAJ replaces the third of the held chord');
      await expectDelta(() => tap('TRIG 15'), [65], [66], 'pressing MAJ again restores the minor third');
      await expectDelta(() => turn(4, 4), [74], [62], 'inversion moves the held root up an octave');
      await expectDelta(() => turn(3, -4), [71], [72], 'sixth replaces the seventh in the held inversion');
      await expectDelta(() => rootEdge(62, false), [], [65, 69, 71, 74], 'root release ends the current voicing');

      await turn(3, 4); // EXT 6 → 7.
      await turn(4, -4); // INV +1 → 0.
      await expectUsbChord(62, [62, 65, 69, 72], 'Dm7 establishes the register');
      await turn(4, 16); // INV 0 → AUTO.
      await expectUsbChord(62, [62, 65, 69, 72], 'AUTO retains the Dm7 register');
      await expectDelta(
        () => rootEdge(67, true),
        [62, 65, 67, 71],
        [],
        'AUTO finds a nearby G7 after the Dm7 root releases',
      );
      await expectDelta(
        () => rootEdge(60, true),
        [60, 64],
        [62, 65],
        'overlapping Cmaj7 preserves the shared G and B',
      );
      await expectDelta(
        () => rootEdge(60, false),
        [62, 65],
        [60, 64],
        'releasing C restores the already-held G7 voicing',
      );
      await expectDelta(() => rootEdge(67, false), [], [62, 65, 67, 71], 'G release ends the AUTO voicing');

      await turn(4, -16); // INV AUTO → 0.
      const recordedBefore = (await commits()) ?? 0;
      const position = sym('pp_position');
      const recordAt = (step: number) =>
        pollEmulated(
          session,
          async () => ({
            flags: (await session.client.memPeek(position + 20)) ?? 0,
            step: await session.client.memPeek(position + 28),
          }),
          (state) => (state.flags & 3) === 3 && state.step === step,
          { emulatedMs: 1200, intervalMs: 5, message: 'live recorder reaches step ' + (step + 1) },
        );
      await edge('RECORD', true);
      try {
        await tap('PLAY');
      } finally {
        await edge('RECORD', false);
      }
      try {
        await recordAt(2);
        await expectDelta(() => rootEdge(62, true), [62, 65, 69, 72], [], 'record the opening Dm7 voicing');
        try {
          await pollEmulated(session, commits, (n) => (n ?? 0) > recordedBefore, {
            emulatedMs: 1200,
            intervalMs: 10,
            message: 'native live recording places the held MIDI root',
          });
          await recordAt(4);
          await expectDelta(() => tap('TRIG 15'), [66], [65], 'record the mid-chord MAJ latch');
          await recordAt(6);
          await expectDelta(() => tap('TRIG 15'), [65], [66], 'record the MAJ latch clearing');
          await recordAt(8);
        } finally {
          await expectDelta(() => rootEdge(62, false), [], [62, 65, 69, 72], 'record the held root release');
        }
      } finally {
        await tap('STOP');
      }

      await tap('NO');
      const expectRecordedChange = async (pitch: number) => {
        await outgoing();
        await tap('PLAY');
        try {
          const wire: number[] = [];
          const replay = await pollEmulated(
            session,
            async () => {
              wire.push(...(await outgoing()));
              return noteEvents(wire);
            },
            (notes) => notes.length >= 12,
            { emulatedMs: 3000, intervalMs: 10, message: 'the recorded Dm7 plays both qualifier changes and releases' },
          );
          expect(replay, replay.map((event) => (event.on ? '+' : '-') + event.pitch).join(' ')).toHaveLength(12);
          const notePitch = (a: { pitch: number }, b: { pitch: number }) => a.pitch - b.pitch;
          const dm7 = [62, 65, 69, 72];
          expect(replay.slice(0, 4).toSorted(notePitch)).toEqual(dm7.map((pitch) => ({ pitch, on: true })));
          expect(replay.slice(4, 8)).toEqual([
            { pitch: 65, on: false },
            { pitch, on: true },
            { pitch, on: false },
            { pitch: 65, on: true },
          ]);
          expect(replay.slice(8).toSorted(notePitch)).toEqual(dm7.map((pitch) => ({ pitch, on: false })));
        } finally {
          await tap('STOP');
        }
      };
      await expectRecordedChange(66);

      // Latching and clearing the qualifier each land on a different grid step.
      const pattern = await session.client.memPeek(0x4316501c);
      if (!pattern) throw new Error('No active pattern');
      const firstPageT2 = await Promise.all(
        Array.from({ length: 16 }, (_, index) => session.client.memPeek(pattern + 0x6a5 + 2 * index)),
      );
      const recordedSteps = firstPageT2.flatMap((word, step) =>
        word !== null && ((word >>> 16) & 1) !== 0 ? [step] : [],
      );
      expect(recordedSteps, 'opening, qualifier latch, and qualifier clear have their own trigs').toHaveLength(3);
      const changedStep = recordedSteps[1]!;
      const holdKey = async (key: string, action: () => Promise<unknown>) => {
        await edge(key, true);
        try {
          await action();
        } finally {
          await edge(key, false);
        }
      };
      const owner = 'core/services/track-keyboard';
      const selectNotes = menuSelection(
        session,
        {
          ...image.plan,
          symbols: { [owner + '@0.1.0:notes_menu']: sym('notes_menu') },
        },
        owner,
        tap,
      );
      await tap('PUSH H'); // Builder
      await tap('RIGHT'); // NOTES
      await selectNotes('notes_menu', 0);
      await tap('RIGHT'); // INSERT, SELECTOR, EDIT STEP.
      await tap('DOWN');
      await tap('DOWN');
      await tap('YES'); // EDIT STEP
      await tap('TRIG ' + (changedStep + 1));
      const captures = join(repoRoot(), 'dist', 'track-keyboard');
      mkdirSync(captures, { recursive: true });
      const linkCaptures = mkdtempSync(join(captures, 'chord-links-'));
      const gridSelection = (frame: Uint8Array, column: number) => {
        const x = 19 + column * 30;
        // The stock invert primitive rounds both ends of the 23-pixel highlight.
        return [18, 24].every(
          (y) => litPixels(frame, x - 10, x + 11, y, y + 1) === 21 && litPixels(frame, x - 11, x + 12, y, y + 1) === 21,
        );
      };
      const nextEntry = (frame: Uint8Array) => litPixels(frame, 11, 28, 32, 33) === 17;
      const piano = (frame: Uint8Array) => litPixels(frame, 8, 119, 38, 39) > 75;
      const captureChordLinks = async (view: 'grid' | 'keys' | 'more') => {
        const linkRow = view === 'more' ? 12 : 49;
        const linkPixels = (frame: Uint8Array) => litPixels(frame, 60, 125, linkRow, linkRow + 7);
        const frame = await pollEmulated(
          session,
          () => session.frameBytes(),
          (pixels) => {
            const grid = gridSelection(pixels, 0) && nextEntry(pixels);
            return grid === (view === 'grid') && piano(pixels) === (view === 'keys') && linkPixels(pixels) > 0;
          },
          { emulatedMs: 1500, intervalMs: 20, message: `the recorded D7 shows chord links in ${view}` },
        );
        const name = `recorded-chord-links-${view}`;
        copyFileSync(await captureRemoteOled(session, name), join(linkCaptures, name + '.png'));
        return linkPixels(frame);
      };
      const gridLinkPixels = await captureChordLinks('grid'); // Four notes still open the full grid.
      await tap('PUSH C');
      expect(await captureChordLinks('keys')).toBe(gridLinkPixels);
      await tap('PUSH C');
      await pollEmulated(
        session,
        () => session.frameBytes(),
        (pixels) =>
          gridSelection(pixels, 0) && nextEntry(pixels) && litPixels(pixels, 60, 125, 49, 56) === gridLinkPixels,
        { emulatedMs: 1500, message: 'C returns to the same grid selection and step links' },
      );
      await tap('PUSH B'); // MORE within the same draft.
      expect(await captureChordLinks('more')).toBe(gridLinkPixels);
      await tap('DOWN');
      await tap('RIGHT'); // F-sharp → G.
      await tap('PUSH B'); // Return to the grid without saving.
      await pollEmulated(session, () => session.frameBytes(), (pixels) => gridSelection(pixels, 1) && nextEntry(pixels), {
        emulatedMs: 1500, message: 'the edited pitch is selected on return from MORE',
      });
      await tap('PLAY');
      await tap('STOP'); // The draft survives transport changes.
      await expectChord(
        async (down) => {
          if (down) await tap('PUSH A');
        },
        [62, 67, 69, 72],
        'the edited D7 trig on audition',
      );
      // YES saves the trig and closes the editor. The closing view takes every key until the firmware has removed it, PLAY included.
      const views = await ringWatch(sessionRt(session), image.plan);
      await tap('YES');
      await views.next('VIEW_CLOSED');
      await expectRecordedChange(67);

      await tap('PUSH H'); // Builder
      await tap('LEFT'); // Memory bank.
      await expectDelta(() => rootEdge(62, true), [62, 65, 69, 72], [], 'hold Dm7 to store memory 1');
      try {
        await expectDelta(() => holdKey('FUNC', () => tap('TRIG 13')), [], [], 'storing memory 1 is silent');
      } finally {
        await expectDelta(() => rootEdge(62, false), [], [62, 65, 69, 72], 'release the saved Dm7');
      }
      await expectDelta(() => rootEdge(60, true), [60, 64, 67, 71], [], 'hold Cmaj7 to store memory 2');
      try {
        await expectDelta(() => holdKey('FUNC', () => tap('TRIG 14')), [], [], 'storing memory 2 is silent');
        await expectDelta(() => tap('TRIG 13'), [63, 70], [64, 71], 'memory 1 transposes Dm7 to the held C root');
        await expectDelta(() => tap('TRIG 14'), [64, 71], [63, 70], 'memory 2 recalls Cmaj7 with no shared-note retrig');
      } finally {
        await expectDelta(() => rootEdge(60, false), [], [60, 64, 67, 71], 'release the recalled Cmaj7');
      }
      await expectUsbChord(62, [62, 66, 69, 73], 'memory 2 follows a new root');
      await tap('TRIG 14');
      await expectUsbChord(62, [62, 65, 69, 72], 'tapping the active slot restores scale-based BUILD');

      const turns = scheduledTurns(session, sessionRt(session).clock);
      const setFold = async (enabled: boolean) => {
        const foldWord = pattern + 0x1db7c;
        await holdKey('FUNC', () => tap('KEYBOARD'));
        // The stock filter discards the first isolated turn after rest. The decoder before it drops every turn of a knob for a
        // third of a second about every 34 s, and this test reaches its second change close to that moment.
        await turnsOpen(8);
        await turns.burst('ENC H', 4, enabled ? 12 : -12, 35);
        await pollEmulated(
          session,
          () => session.client.memPeek(foldWord),
          (word) => word !== null && ((word >>> 8) & 0xff) === Number(enabled),
          { emulatedMs: 1000, message: 'Keyboard Setup updates the native Fold setting' },
        );
        await tap('NO');
      };
      const folded = (key: number, pitch: number, label: string) =>
        expectDelta(() => tap(`TRIG ${key}`), [pitch], [pitch], label);

      await tap('NO'); // Leave CHORD for the regular keyboard.
      await tap('KEYBOARD');
      try {
        await setFold(true);
        await folded(9, 60, 'the folded C major layout starts on its tonic');
        await folded(12, 65, 'the folded scale uses the selected fourth degree');
        await folded(16, 72, 'the folded lower row repeats the next tonic');
        await folded(1, 72, 'the folded upper row begins at the next octave');
      } finally {
        await tap('KEYBOARD');
      }

      await tap('PUSH H'); // Builder.
      await tap('LEFT'); // Memory bank.
      await tap('TRIG 13');
      await expectUsbChord(60, [60, 63, 67, 70], 'MIDI plays the recalled minor seventh shape at C');
      await tap('NO');
      await tap('KEYBOARD');
      try {
        await folded(10, 63, 'the recalled chord supplies E-flat outside C major');
        await folded(12, 70, 'the recalled chord supplies B-flat');
        await folded(9, 60, 'folded notes leave the recalled chord rooted at C');
        await setFold(false);
        await expectChord((down) => edge('TRIG 3', down), [62, 65, 69, 72], 'the unfolded keyboard builds Dm7');
      } finally {
        await tap('KEYBOARD');
      }
      const nativeNote = async (step: number) => {
        const flags = await session.client.memPeek(pattern + 0x6a5 + 2 * step);
        if (flags === null || !((flags >>> 16) & 1)) return null;
        const table = pattern + 0x6a50;
        const head = await session.client.memPeek(table + 0xc000 + 2 * (128 + step));
        if (head === null || head >>> 16 >= 8192) return null;
        const note = await session.client.memPeek(table + 6 * (head >>> 16) + 2);
        if (note === null) return null;
        return { pitch: note >>> 24, length: (note >>> 8) & 0xff, note };
      };
      const openingAnchor = 10;
      const lastAnchor = 14;
      const preserved = await nativeNote(changedStep);
      expect(preserved, 'the recorded step still has its native note and LEN').not.toBeNull();
      expect(await nativeNote(openingAnchor)).toBeNull();
      expect(await nativeNote(lastAnchor)).toBeNull();

      // The KEYS shortcut opens the same opaque pattern editor as PTN + KEYBOARD.
      // Wait for the view stack before sending a pad to either side of the transition.
      const ui = sessionRt(session).ui;
      const viewMemory = emulatorRead(session);
      const chordsPage = async (open: boolean) => {
        await tap(open ? 'PUSH H' : 'NO');
        const expected = 'PatternChords';
        await pollEmulated(
          session,
          async () => {
            const [top] = await ui.stack();
            if (!top?.opaque) return '';
            const name = await session.client.memPeek(top.view + 0x28);
            return name ? Buffer.from(await viewMemory(name, expected.length)).toString('ascii') : '';
          },
          (name) => (name === expected) === open,
          { emulatedMs: 2000, message: open ? 'PUSH H opens PatternChords' : 'NO closes PatternChords' },
        );
      };
      const saveChord = async () => {
        await tap('RECORD');
        await tap('YES');
        await tap('RECORD');
      };
      await turn(8, 8); // BUILD → USER → PROG on the KEYS page.
      await chordsPage(true);
      await tap('TRIG ' + (changedStep + 1));
      await saveChord(); // A chord change can share a step with a recorded note.
      await tap('TRIG ' + (openingAnchor + 1));
      await saveChord(); // C major after the recorded phrase.
      await tap('TRIG ' + (lastAnchor + 1));
      await turn(1, 16); // A new chord walks the track's key: C, D, E, F, G.
      await saveChord(); // G major, the fifth degree of C major.
      // A chord change is independent of the native track. The former
      // F/G/H controls cannot recall, arm or generate trigs.
      for (const knob of ['F', 'G', 'H']) await tap('PUSH ' + knob);
      expect(await nativeNote(openingAnchor)).toBeNull();
      expect(await nativeNote(lastAnchor)).toBeNull();
      expect(await nativeNote(changedStep)).toEqual(preserved);

      await turn(1, 8); // A saved chord is transposed: G → A major. Leave the native trig as it was.
      await saveChord();
      await chordsPage(false);
      expect(await nativeNote(lastAnchor)).toBeNull();
      const enterTrigs = async (...steps: number[]) => {
        await tap('RECORD');
        try {
          for (const step of steps) await tap('TRIG ' + (step + 1));
        } finally {
          await tap('RECORD');
        }
        for (const step of steps) {
          const flags = await session.client.memPeek(pattern + 0x6a5 + 2 * step);
          expect(((flags ?? 0) >>> 16) & 1, 'native grid trig at step ' + (step + 1)).toBe(1);
        }
      };
      await tap('KEYBOARD');
      try {
        await expectChord((down) => edge('TRIG 9', down), [69, 73, 76], 'the selected shared A major chord');
        await setFold(true);
        await folded(9, 60, 'the folded progression keeps the tonic of the track key');
        await folded(10, 61, 'the chord adds its C-sharp to the scale of C major');
      } finally {
        await tap('KEYBOARD');
      }

      // Same A major anchor, same C major BUILD key. SCALE starts on the
      // chord root and includes the degrees between its chord tones.
      await turn(8, 12); // PROG → ROOT → TONE → SCALE.
      await tap('KEYBOARD');
      try {
        await folded(9, 69, 'SCALE starts on A');
        await folded(10, 71, 'SCALE includes B between A and C-sharp');
        await folded(11, 73, 'SCALE uses the major third of A');
        await folded(1, 81, 'the upper row starts one octave above A');
      } finally {
        await tap('KEYBOARD');
      }
      const previewAnchor = async (step: number, notes: number[]) => {
        await chordsPage(true);
        // Before KEYBOARD takes over the pads, a step tap auditions the
        // resolved chord. Closing the pattern editor must release it.
        await expectChord(
          (down) => (down ? tap('TRIG ' + (step + 1)) : chordsPage(false)),
          notes,
          'KEYS step ' + (step + 1),
        );
      };
      await previewAnchor(openingAnchor, [60, 64, 67]);
      await tap('KEYBOARD');
      try {
        await folded(9, 60, 'selecting the C major anchor moves the same pad back to C');
        await folded(10, 62, 'SCALE follows the new anchor to D on the next pad');
      } finally {
        await tap('KEYBOARD');
      }
      await previewAnchor(lastAnchor, [69, 73, 76]);
      await tap('KEYBOARD');
      try {
        await folded(9, 69, 'returning to A restores its scale');
        await setFold(false);
        // Fold off returns the stock piano layout. C is on 9 and 1 is a gap.
        await expectDelta(() => tap('TRIG 9'), [60], [60], 'unfolded SCALE plays a single C over A major');
      } finally {
        await tap('KEYBOARD');
      }
      await turn(8, -12); // Restore PROG and enter the rhythm on this track.
      await enterTrigs(openingAnchor, lastAnchor);
      await outgoing();
      await tap('PLAY');
      try {
        const wire: number[] = [];
        await pollEmulated(
          session,
          async () => {
            wire.push(...(await outgoing()));
            const events = noteEvents(wire);
            return { on: events.filter((note) => note.on).map((note) => note.pitch), events };
          },
          ({ on }) => [60, 64, 67, 69, 73, 76].every((note) => on.includes(note)),
          { emulatedMs: 3000, intervalMs: 20, message: 'ordinary track trigs sound the current C and A chords' },
        );
      } finally {
        await tap('STOP');
      }

      // The sequencer's own page lights for this pattern, before CHORDS takes them.
      const allLeds = async () => Buffer.from((await session.leds()).leds, 'hex');
      const stockPages = Buffer.from((await allLeds()).subarray(41, 49));
      expect(
        stockPages[0] === 0x0a && [...stockPages].every((led) => led === 0x0a || led === 0x02),
        'the stopped sequencer lights the pages of the pattern',
      ).toBe(true);
      await chordsPage(true);
      await tap('TRIG 1');
      // CHORDS lights them as GRID RECORDING does: the page shown, then the pattern's other pages.
      const shownPages = Buffer.from(stockPages);
      shownPages[0] = 0x21;
      const savedPads = Buffer.alloc(16, 0x01);
      for (const step of [changedStep, openingAnchor, lastAnchor]) savedPads[step] = 0x41;
      await pollEmulated(session, allLeds, (leds) => leds.subarray(41, 49).equals(shownPages), {
        emulatedMs: 3000,
        message: 'CHORDS lights the page shown and the other pages of the pattern',
      });
      copyFileSync(await captureRemoteOled(session, 'progression-steps'), join(linkCaptures, 'progression-steps.png'));
      await outgoing();
      await tap('PLAY');
      try {
        // The local cursor crosses the saved changes while the stock pattern stays stopped.
        const steps = new Set<number>();
        const page = new Set<number>();
        const wire: number[] = [];
        await pollEmulated(
          session,
          async () => {
            wire.push(...(await outgoing()));
            return allLeds();
          },
          (leds) => {
            const pads = leds.subarray(25, 41);
            const at = pads.indexOf(0x71);
            // Only the moving playhead is white. Other changes stay yellow and empty steps stay dim.
            if (at >= 0 && pads.every((color, i) => i === at || color === savedPads[i])) steps.add(at);
            page.add(leds[41]!);
            const on = pitches(wire, true);
            const heard = [60, 64, 67, 69, 73, 76].every((n) => on.includes(n));
            return steps.size >= 4 && page.has(0x21) && page.has(0x02) && heard;
          },
          { emulatedMs: 3000, intervalMs: 20, message: 'CHORDS plays C and A on MIDI and advances its own lights' },
        );
        expect(await session.client.memPeek(position + 20), 'CHORDS PLAY leaves the pattern stopped').toBe(0);
      } finally {
        await tap('STOP');
      }
      const stoppedPads = Buffer.from(savedPads);
      stoppedPads[0] = 0x71;
      await pollEmulated(
        session,
        allLeds,
        (leds) => leds.subarray(25, 41).equals(stoppedPads) && leds.subarray(41, 49).equals(shownPages),
        { emulatedMs: 3000, message: 'STOP restores the empty white cursor, yellow changes and steady pages' },
      );
      await tap('KEYBOARD'); // KEYS: TRIG 1–12 are note keys, TRIG 13–16 chord types.
      await buildLeds('CHORDS', 2); // The same lights as the chord builder; MAJ for the C major in hand.
      await expectChord((down) => edge('TRIG 3', down), [62, 65, 69], 'the KEYS draft D minor');
      await buildLeds('CHORDS after D', 1); // MIN lights for D minor.
      copyFileSync(await captureRemoteOled(session, 'progression-learn-keys'), join(linkCaptures, 'progression-learn-keys.png'));
      await tap('TRIG 14'); // MIN latches, as in the chord builder.
      await tap('TRIG 1'); // C minor.
      await buildLeds('CHORDS with MIN latched', 1);
      // Clearing MIN with no root held previews C major, then leaving
      // note entry releases the chord and keeps the draft for GRID.
      await expectChord(
        async (down) => {
          await tap(down ? 'TRIG 14' : 'KEYBOARD');
          if (down) await buildLeds('CHORDS after clearing MIN', 2);
        },
        [60, 64, 67],
        'the KEYS draft after clearing MIN',
      );
      const changeLamp = (step: number, color: number) =>
        pollEmulated(session, allLeds, (leds) => leds[25 + step] === color, {
          emulatedMs: 1200, message: 'chord indicator on step ' + (step + 1),
        });
      // Unarmed YES and moving away from an edited draft must both leave step 1 empty.
      await tap('YES');
      await turn(1, 4);
      await tap('TRIG 8');
      await changeLamp(7, 0x71);
      await changeLamp(0, 0x01);
      await changeLamp(changedStep, 0x41);
      await tap('TRIG 1');
      await changeLamp(0, 0x71);
      // GRID stamps the chord in hand onto an empty step and clears exact changes.
      // The selected pad shows the result before the cursor moves.
      const beforeStamp = await nativeNote(7);
      await tap('RECORD');
      await changeLamp(changedStep, 0x11);
      await tap('YES');
      await changeLamp(0, 0x11);
      await changeLamp(7, 0x01);
      await tap('TRIG 8');
      await changeLamp(7, 0x11);
      await tap('TRIG ' + (changedStep + 1));
      await changeLamp(changedStep, 0x01);
      await changeLamp(7, 0x11);
      expect(await nativeNote(7), 'stamping a chord preserves the native step').toEqual(beforeStamp);
      await tap('TRIG 8');
      await changeLamp(7, 0x01);
      await tap('RECORD');
      await changeLamp(7, 0x71);
      await tap('TRIG 1');
      await changeLamp(changedStep, 0x01);
      await changeLamp(7, 0x01);
      await changeLamp(openingAnchor, 0x41);
      await tap('KEYBOARD');
      await buildLeds('CHORDS before leaving note entry', 2);
      await tap('NO'); // Finish note entry and return to step selection on the same page.
      await changeLamp(0, 0x41);
      await chordsPage(false);
      expect(await nativeNote(changedStep), 'erasing a chord preserves note and LEN').toEqual(preserved);
      await enterTrigs(0);
      await expectUsbChord(60, [60, 64, 67], 'the first anchor before starting the transport');
      const midiInfo = sym('tk_sequence_midi_info');
      const sequenceCounters = () =>
        Promise.all([0, 4, 8, 12, 16].map((offset) => session.client.memPeek(midiInfo + offset)));
      const beforeStart = await sequenceCounters();
      await outgoing();
      await tap('PLAY');
      try {
        const wire: number[] = [];
        await pollEmulated(
          session,
          async () => {
            wire.push(...(await outgoing()));
            return { flags: await session.client.memPeek(position + 20), step: await session.client.memPeek(position + 28) };
          },
          ({ flags, step }) => ((flags ?? 0) & 3) === 3 && step === 1,
          { emulatedMs: 1000, intervalMs: 5, message: 'transport advances past the first native trig' },
        );
        wire.push(...(await outgoing()));
        const counters = (await sequenceCounters()).map((value, index) => (value ?? 0) - (beforeStart[index] ?? 0));
        expect(pitches(wire, true), JSON.stringify({ wire, counters })).toEqual([60, 64, 67]);
      } finally {
        await tap('STOP');
      }

      // ROOT plays the root of each pattern chord in the track's own octave, OCT, whatever
      // note the trig has. KEYS exposes OCT on tracks following the root.
      await turn(8, 4); // CHRD: PROG → ROOT.
      await turn(5, 12); // OCT: NOTE → octave 3, from C3 (36).
      await chordsPage(true);
      await tap('TRIG 5');
      await saveChord(); // Recreate a saved C on the cleared step before transposing it.
      await turn(1, 8); // C → D, up to the next chord on step 11.
      await saveChord();
      await chordsPage(false);
      const playTo = async (last: number, message: string) => {
        const wire: number[] = [];
        await outgoing();
        await tap('PLAY');
        try {
          await pollEmulated(
            session,
            async () => {
              wire.push(...(await outgoing()));
              return { flags: await session.client.memPeek(position + 20), step: await session.client.memPeek(position + 28) };
            },
            ({ flags, step }) => ((flags ?? 0) & 3) === 3 && (step ?? 0) >= last,
            { emulatedMs: 4000, intervalMs: 5, message },
          );
        } finally {
          await tap('STOP');
        }
        wire.push(...(await outgoing()));
        return pitches(wire, true);
      };
      // The grid has no following trig under the D chord: steps 5 and 7 keep notes of their own.
      const gridRoots = await playTo(9, 'the grid plays up to the tenth step');
      expect(gridRoots, 'the trig on step 1 plays the root of its chord in the octave of OCT').toContain(36);
      expect(gridRoots, 'no grid trig follows the D chord').not.toContain(38);

      // The Euclidean sequencer (FUNC + AMP) places trigs of its own. They follow too: one
      // that lands under the D chord plays D2, the root of the chord at its place in the bar.
      const euclidean = async () => {
        await edge('FUNC', true);
        try {
          await tap('AMP');
        } finally {
          await edge('FUNC', false);
        }
        await tap('PUSH D');
        for (let move = 0; move < 3; ++move) await turn(4, 30); // EUC takes a long turn to switch on.
        for (let move = 0; move < 4; ++move) {
          await tap('PUSH A');
          await sessionRt(session).clock.pause(400);
          await turn(1, 30); // PL1: pulses over the whole pattern, at steps 1, 6, 10, 14 and 19.
        }
      };
      await euclidean();
      const euclideanRoots = await playTo(9, 'the Euclidean track plays up to the tenth step');
      expect(euclideanRoots, 'the first Euclidean trig plays the root of the first chord').toContain(36);
      expect(euclideanRoots, 'a Euclidean trig under the D chord plays its root in the octave of OCT').toContain(38);

      // Stock gives Euclidean trig n what step n holds. A lock trig there, a trig without a
      // note, would keep that Euclidean trig silent. A track that follows the chords plays
      // every Euclidean trig: the second one, under the D chord, takes step 2.
      const poke = (addr: number, hex: string) => session.client.call('mem.cf.write', { addr, hex });
      const trackData = (track: number) => pattern + (track - 1) * 0x6a5;
      const lockTrig = '7811'; // The step sets its trig types itself, and none is on.
      await poke(trackData(2) + 2 * 1, lockTrig);
      const lockedRoots = await playTo(9, 'the Euclidean track with a lock trig plays up to the tenth step');
      expect(lockedRoots, 'a Euclidean trig whose step holds a lock trig still plays the root of its chord').toContain(38);

      // An audio track: its note may last into the next trigs. Stock skips a track's trigs
      // while a key holds the track, and the track keyboard's notes are keys to it. Its own
      // note does not silence the track: with ROOT, notes of 16 steps, lock trigs on steps 2
      // and 4 and Euclidean trigs at steps 1, 6, 10 and 14, each trig is one hit.
      const audioHits = sym('tk_sequence_audio_hits');
      const hitsTo = async (last: number, message: string) => {
        const before = (await session.client.memPeek(audioHits)) ?? 0;
        await playTo(last, message);
        return ((await session.client.memPeek(audioHits)) ?? 0) - before;
      };
      const otherHits = await hitsTo(15, 'the pattern plays up to the sixteenth step');
      await selectTrack(3);
      for (let page = 0; page < 4; ++page) await tap('PAGE TRIG'); // KEYS.
      for (let move = 0; move < 3; ++move) await turn(8, 30);
      await turn(8, -8); // CHRD: SCALE → TONE → ROOT.
      await turn(5, 8); // OCT: an octave of its own.
      await euclidean();
      await poke(trackData(3) + 0x481, '4e'); // The track's note length: 16 steps.
      await poke(trackData(3) + 2 * 1, lockTrig);
      await poke(trackData(3) + 2 * 3, lockTrig);
      const followingHits = await hitsTo(15, 'the Euclidean audio track plays up to the sixteenth step');
      expect(followingHits - otherHits, 'every Euclidean trig of the audio track plays, under its own long note too').toBe(4);

      // Record on the shared timeline from a Euclidean track. The selected
      // track's own trigs, including the lock trigs, stay exactly as they were.
      const stepWords = () =>
        Promise.all(Array.from({ length: 16 }, (_, i) => session.client.memPeek(trackData(3) + 4 * i)));
      const previous = await stepWords();
      for (let page = 0; page < 4; ++page) await tap('PAGE TRIG'); // KEYS.
      await chordsPage(true);
      await tap('TRIG 1');
      await outgoing();
      await holdKey('RECORD', () => tap('PLAY'));
      try {
        // KEYS owns the pads during REC. The page light goes dark on steps 3 and 4.
        await pollEmulated(session, allLeds, (leds) => leds[9] === 0x11 && leds[10] === 0x21 && leds[41] === 0x02, {
          emulatedMs: 1200,
          intervalMs: 5,
          message: 'local RECORD + PLAY reaches the second half of the first beat',
        });
        await tap('TRIG 6');
        expect(await session.client.memPeek(position + 20), 'live chord recording leaves the pattern stopped').toBe(0);
        expect(pitches(await outgoing(), true), 'recording on the audio track leaves the MIDI track silent').toEqual([]);
      } finally {
        await tap('STOP');
      }
      await tap('TRIG 1');
      await pollEmulated(session, allLeds, (leds) => leds.subarray(27, 29).includes(0x41), {
        emulatedMs: 1500,
        message: 'REC + PLAY writes a KEYS chord at the local playback step',
      });

      // STEP selects with TRIGs. Only a held KEYBOARD turns the pads into notes.
      const stepKeyboard = (on: boolean) =>
        pollEmulated(session, allLeds, (leds) => leds[1] === (on ? 0x71 : 0x01), {
          emulatedMs: 1200,
          message: on ? 'holding KEYBOARD enables note entry' : 'releasing KEYBOARD restores step selection',
        });
      // Match the visible stock help bar, excluding the variable pattern number.
      // DTII 1.17 captures have 944 lit pixels for Standard and 984 for Jump.
      const stepToast = (mode: 'Standard' | 'Jump') =>
        pollEmulated(
          session,
          () => session.frameBytes(),
          (frame) =>
            litPixels(frame, 17, 128, 0, 10) === (mode === 'Standard' ? 944 : 984) &&
            litPixels(frame, 19, 60, 0, 10) === 332,
          { emulatedMs: 1200, intervalMs: 20, message: `CHORDS shows Step Rec: ${mode}` },
        );
      await changeLamp(6, 0x01);
      await changeLamp(7, 0x01);
      await changeLamp(8, 0x01);
      await changeLamp(12, 0x01);
      await tap('TRIG 7');
      await holdKey('RECORD', () => tap('STOP')); // Standard.
      await stepToast('Standard');
      await stepKeyboard(false);
      await holdKey('KEYBOARD', async () => {
        await stepKeyboard(true);
        // The last pitch release commits the pair at 7 and advances once to 8.
        await holdKey('TRIG 1', () => tap('TRIG 5'));
      });
      await stepKeyboard(false);
      await holdKey('RECORD', () => tap('STOP')); // Standard → Jump, keeping the cursor on 8.
      await stepToast('Jump');
      await turn(6, 4); // LEN 4 → 5.
      await holdKey('KEYBOARD', async () => {
        await stepKeyboard(true);
        await tap('TRIG 8');
      });
      await stepKeyboard(false);
      // The saved chords change from red to yellow on leaving STEP.
      await changeLamp(6, 0x11);
      await changeLamp(7, 0x11);
      await tap('RECORD');
      await changeLamp(6, 0x41);
      await changeLamp(7, 0x41);
      await changeLamp(12, 0x71);

      // Re-enter the remembered Jump mode on 13, then switch back to Standard.
      await holdKey('RECORD', () => tap('STOP'));
      await holdKey('RECORD', () => tap('STOP'));
      // Without KEYBOARD, select the saved step 8, erase it and advance to 9.
      await tap('TRIG 8');
      await tap('NO');
      await tap('RECORD');
      await changeLamp(6, 0x41);
      await changeLamp(7, 0x01);
      await changeLamp(8, 0x71);
      expect(await session.client.memPeek(position + 20), 'STEP and JUMP leave the pattern stopped').toBe(0);
      await chordsPage(false);
      expect(await stepWords(), 'chord recording preserves the Euclidean grid').toEqual(previous);
      await session.expectNoFault('shared chord recording, step clearing, editing, memories and folding');
    },
  );
});
