import { mkdirSync, mkdtempSync, writeFileSync } from 'node:fs';
import path from 'node:path';
import { oledPng, readViewStack, repoRoot, viewStackFacts } from "@digi/test-support";
import { emulatorRead } from "@digi/test-support/device";
import { portAnchorAddress } from '@digi/regression/runtime/device-data.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { word } from '@digi/regression/runtime/guest-access.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { selectDt2, trackType } from '@digi/regression/runtime/project-kit.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { bootIdentityGuard } from '@digi/regression/runtime/rig/boot-guard.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { sessionRt } from '@digi/regression/runtime/session-rt.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { expect, test } from 'vitest';
import { trackKeyboardCard, trackKeyboardSymbols } from './track-card.ts';

describeOn('dt2', 'shared track keyboard panel proof', () => {
  const options = trackKeyboardCard(liveOptions('dt2', { fresh: true }));
  const handle = withSession({ ...options, dsp: 'sharc', runtime: { reuse: true }, startEmpty: true, restart: false });
  test(
    'preserves stock audio and MIDI TRIG pages and plays ARP while stopped',
    {
      timeout: 420_000,
    },
    async () => {
      const { session } = handle;
      const results = path.join(repoRoot(), 'dist/track-keyboard');
      mkdirSync(results, { recursive: true });
      const captures = mkdtempSync(path.join(results, 'panel-'));
      const pixels = async () => {
        const frame = await session.client.framebufferGet({ data: true });
        const bytes = Buffer.from(frame.data_b64 ?? '', 'base64');
        expect(bytes.length).toBe(1024);
        return bytes;
      };
      const capture = async (name: string, frame?: Buffer) =>
        writeFileSync(path.join(captures, name + '.png'), oledPng(frame ?? (await pixels())));
      const crop = (frame: Buffer, x0: number, y0: number, x1: number, y1: number) => {
        const result: number[] = [];
        for (let x = x0; x <= x1; x++) {
          for (let y = y0; y <= y1; y++) {
            const cell = frame[8 * x + 7 - Math.floor(y / 8)] ?? 0;
            result.push((cell >> (y % 8)) & 1);
          }
        }
        return Buffer.from(result);
      };
      const drawnText = async () => crop(await pixels(), 23, 12, 122, 62).reduce((a, b) => a + b, 0);
      const trackColumn = (frame: Buffer) => crop(frame, 0, 11, 22, 63);
      const switchPixels = (frame: Buffer) => crop(frame, 23, 13, 46, 29);
      const ratePixels = (frame: Buffer) => crop(frame, 101, 13, 122, 29);
      const { edge, tap, turn } = acknowledgedPanel(session);
      const hold = async (key: string, action: () => Promise<void>) => {
        await edge(key, true);
        try {
          await action();
        } finally {
          await edge(key, false);
        }
      };
      const modified = async (modifier: string, key: string) => {
        await hold(modifier, () => tap(key));
      };
      const cellCaption = (frame: Buffer, encoder: number) => {
        const x = 23 + 26 * (encoder % 4);
        const y = encoder < 4 ? 32 : 59;
        return crop(frame, x, y, Math.min(122, x + 24), y + 4);
      };
      const cellGraphic = (frame: Buffer, encoder: number) => {
        const x = 24 + 26 * (encoder % 4);
        const y = encoder < 4 ? 12 : 39;
        return crop(frame, x, y, Math.min(122, x + 22), y + 18);
      };
      const inverse = (pixels: Buffer) => Buffer.from(pixels.map((value) => 1 - value));
      const protectedPixels = (frame: Buffer) => {
        const result: number[] = [];
        for (let x = 0; x <= 122; x++) {
          // Right-side page marks and the temporary page title can change.
          // The track identifier and every pixel in the native body stay comparable.
          const firstRow = x < 17 ? 0 : 11;
          for (let y = firstRow; y < 64; y++) {
            const cell = frame[8 * x + 7 - Math.floor(y / 8)] ?? 0;
            result.push((cell >> (y % 8)) & 1);
          }
        }
        return Buffer.from(result);
      };
      const waitFrame = (message: string, matches: (frame: Buffer) => boolean) =>
        pollEmulated(session, pixels, matches, { emulatedMs: 2000, intervalMs: 20, message });
      const body = (frame: Buffer) => crop(frame, 23, 12, 122, 63);
      const waitRedraw = (message: string, previous: Buffer) => {
        const before = body(previous);
        return waitFrame(message, (frame) => !body(frame).equals(before));
      };
      const viewFacts = viewStackFacts(options.device);
      if (!viewFacts) throw new Error('Missing stock view stack facts');
      const read = emulatorRead(session);
      const trigVtable = portAnchorAddress(options.device, options.firmware, 'cf.page.site.track_trig_draw_slot') - 16;
      const trigView = async () =>
        (await readViewStack(read, viewFacts)).find((view) => view.vptr === trigVtable)?.view;
      const waitTrigPage = async (page: number) => {
        const view = await pollEmulated(session, trigView, (address) => address !== undefined, {
          emulatedMs: 2000,
          message: 'the native TRIG view is open',
        });
        if (view === undefined) throw new Error('Missing stock TRIG view');
        // DTII ParameterPageView::PAGE_INDEX and SHOW_VALUES, also read by trig-view.c.
        await pollEmulated(
          session,
          () => word(session, view + 0x90),
          (index) => index === page,
          {
            emulatedMs: 2000,
            message: `the native TRIG view selected page ${page + 1}`,
          },
        );
        return view;
      };
      const waitValues = (view: number, held: boolean) =>
        pollEmulated(
          session,
          () => read(view + 0x190, 1),
          (bytes) => Boolean(bytes[0]) === held,
          {
            emulatedMs: 2000,
            intervalMs: 20,
            message: held ? 'TRIG view entered show-values mode' : 'TRIG view released show-values mode',
          },
        );
      const selectedTrackOperand = portAnchorAddress(
        session.options.device,
        session.options.firmware,
        'cf.track_keys.site.midi_selected_lit',
      );
      const selectedTrack = async () => word(session, await word(session, selectedTrackOperand));
      const readPages = async (build: string) => {
        const views = new Map<string, Buffer>();
        for (const [kind, track] of [
          ['audio', 1],
          ['midi', 2],
        ] as const) {
          await modified('TRK', `TRIG ${track}`);
          const selected = await selectedTrack();
          if (selected !== track - 1) await capture(`${build}-${kind}-track-select-failed`);
          expect(selected, `${build}: selected track`).toBe(track - 1);
          if (kind === 'midi' && (await trackType(session, track)) !== 5) {
            try {
              await selectDt2(sessionRt(session), track, 5, 6);
            } catch (error) {
              await capture(`${build}-midi-machine-select-failed`);
              throw error;
            }
          }
          const wasTrig = await trigView();
          const beforeSrc = await pixels();
          await tap('SRC');
          let idle =
            wasTrig === undefined ? await pixels() : await waitRedraw(`${build} ${kind} SRC rendered`, beforeSrc);
          let view = 0;
          for (let page = 1; page <= 2; page++) {
            await tap('PAGE TRIG');
            const name = `${kind}-trig-${page}`;
            view = await waitTrigPage(page - 1);
            idle = await waitRedraw(`${build} ${name} rendered`, idle);
            views.set(name, idle);
            await capture(`${build}-${name}`, idle);
          }
          await hold('PAGE TRIG', async () => {
            await waitValues(view, true);
            // MIDI only has switches and text here, so its visible cells do not
            // change. Audio must render both native knob values before we capture.
            const shown =
              kind === 'midi'
                ? await pixels()
                : await waitFrame(`${build} audio shows VFAD and PTIM`, (frame) =>
                    [1, 6].every((encoder) => !cellCaption(frame, encoder).equals(cellCaption(idle, encoder))),
                  );
            views.set(`${kind}-trig-2-values`, shown);
            await capture(`${build}-${kind}-trig-2-values`, shown);
          });
          await waitValues(view, false);
          const idlePixels = protectedPixels(idle);
          const idleAgain = (frame: Buffer) => protectedPixels(frame).equals(idlePixels);
          const released = await waitFrame(`${build} ${kind} restored the idle TRIG page`, idleAgain);
          views.set(`${kind}-trig-2-released`, released);
          await capture(`${build}-${kind}-trig-2-released`, released);
          // Compare the native RATE or COND focus on an edited step before
          // the custom pages run. Remove the fixture trig after the capture.
          const encoder = kind === 'audio' ? 3 : 7;
          await tap('RECORD');
          await tap('TRIG 8');
          await hold('TRIG 8', async () => {
            const before = await pixels();
            for (let turnIndex = 0; turnIndex < 3; ++turnIndex) await turn(encoder + 1, 8);
            const focused = await waitFrame(
              `${build} edits native ${kind} step`,
              (frame) => !cellGraphic(frame, encoder).equals(cellGraphic(before, encoder)),
            );
            await capture(`${build}-${kind}-trig-2-step-focus`, focused);
            expect(cellGraphic(focused, encoder), `${build} edits native ${kind} step`).not.toEqual(
              cellGraphic(before, encoder),
            );
            views.set(`${kind}-trig-2-step-focus`, focused);
            await tap(`PUSH ${'ABCDEFGH'[encoder]}`);
          });
          await tap('TRIG 8');
          await tap('RECORD');
          await waitFrame(`${build} ${kind} cleared the fixture step and restored the idle page`, idleAgain);
        }
        return views;
      };
      // Load both comparison images from the same card. The stock ready snapshot
      // was made without that card, so its default level differs from the card's.
      const cardImage = await options.cardImage?.();
      if (!cardImage) throw new Error('Missing Track Keyboard test card');
      const loadComparison = async (modules: string[]) => {
        const image = await prepareRuntimePlanModulesOffline(
          session.options,
          session.runDir,
          session.runDir,
          ['DKRT_BOOT'],
          { modules },
        );
        if (!image.preparedImage) throw new Error('Missing prepared comparison image');
        await session.reloadRuntimeBaseline({
          cardImage,
          preparedImage: image.preparedImage,
          guard: bootIdentityGuard(image, true),
        });
        await expectRuntimeUi(session, image.plan, session.runDir);
        return image.plan;
      };
      await loadComparison(['core/health']);
      const stock = await readPages('stock');
      const plan = await loadComparison(['core/track-keyboard', 'core/health']);
      const sym = await trackKeyboardSymbols(session, plan);
      const shared = await readPages('shared');
      for (const [name, reference] of stock) {
        expect(protectedPixels(shared.get(name)!), `${name} preserves stock pixels`).toEqual(
          protectedPixels(reference),
        );
      }
      await tap('PAGE TRIG');
      await capture('track-midi-arp-entry');
      await waitTrigPage(2);
      const midiArp = await waitRedraw('the MIDI ARP page rendered', shared.get('midi-trig-2')!);
      expect(trackColumn(midiArp)).toEqual(trackColumn(shared.get('midi-trig-2')!));
      await capture('track-midi-arp', midiArp);
      await tap('PAGE TRIG');
      await capture('track-midi-keys-entry');
      await waitTrigPage(3);
      const midiKeys = await waitRedraw('the MIDI KEYS page rendered', midiArp);
      expect(trackColumn(midiKeys)).toEqual(trackColumn(shared.get('midi-trig-2')!));
      await capture('track-midi-keys', midiKeys);

      await modified('TRK', 'TRIG 1');
      await tap('SRC');
      await tap(1);
      await tap(1);
      const native = await pixels();
      const stockLeft = trackColumn(native);
      await capture('shared-audio-trig-2-before-arp');
      await tap(1);
      await capture('track-arp-entry');
      // As the stock TRIG 2: the RATE box and the switches keep their captions when turned or with TRIG held (their graphic is
      // the value); a knob's caption shows its value (VFAD, PTIM there; GATE here).
      const rateCaption = (frame: Buffer) => crop(frame, 101, 32, 122, 36);
      const gateCaption = (frame: Buffer) => cellCaption(frame, 2);
      const idleFrame = await pixels();
      const unfocusedCaption = rateCaption(idleFrame);
      const idleGate = gateCaption(idleFrame);
      await turn(4, 12); // ARP defaults to 1/16. Stock RTRG defaults to 1/32.
      const focused = await pixels();
      expect(switchPixels(focused)).toEqual(switchPixels(native));
      expect(ratePixels(focused)).toEqual(ratePixels(native));
      expect(rateCaption(focused), 'a turned RATE box keeps its caption').toEqual(unfocusedCaption);
      await capture('track-arp-rate-focus');
      await turn(3, 4);
      await pollEmulated(session, pixels, (p) => !gateCaption(p).equals(idleGate), {
        emulatedMs: 2000,
        message: 'a turned knob shows its value in its caption',
      });
      await capture('track-arp-gate-focus');
      await pollEmulated(session, pixels, (p) => gateCaption(p).equals(idleGate), {
        emulatedMs: 6000,
        message: 'the native edit-focus timer restores the GATE caption',
      });
      await turn(3, -4);
      await pollEmulated(session, pixels, (p) => gateCaption(p).equals(idleGate), {
        emulatedMs: 6000,
        message: 'the GATE caption returns after the turn back',
      });
      await capture('track-arp-rate-idle');
      await edge('PAGE TRIG', true);
      try {
        await pollEmulated(session, pixels, (p) => !gateCaption(p).equals(idleGate), {
          emulatedMs: 2000,
          message: 'holding TRIG PARAMETERS shows the ARP knob values',
        });
        const shown = await pixels();
        expect(ratePixels(shown)).toEqual(ratePixels(native));
        expect(rateCaption(shown), 'RATE keeps its caption with TRIG held').toEqual(unfocusedCaption);
        await capture('track-arp-values');
      } finally {
        await edge('PAGE TRIG', false);
      }
      await pollEmulated(session, pixels, (p) => gateCaption(p).equals(idleGate), {
        emulatedMs: 2000,
        message: 'releasing TRIG PARAMETERS restores captions on ARP',
      });
      await turn(4, -12);
      await turn(1, 12);
      await turn(3, 30); // Lengthen the generated gate to be observable by the emulator client.
      await capture('track-arp');
      expect(trackColumn(await pixels())).toEqual(stockLeft);
      expect(await drawnText(), 'ARP control labels render below the header').toBeGreaterThan(135);
      await tap('KEYBOARD');
      // The generated route skips the stock audition counter. Track bit 0
      // reports an accepted onset still awaiting its backend release.
      const held = async () => ((await session.client.memPeek(sym('tk_native_audio_active'))) ?? 0) & 1;
      const claims = () => session.client.memPeek(sym('tk_panel_claim_hits'));
      await edge('TRIG 9', true);
      try {
        await pollEmulated(session, claims, (n) => n === 1, {
          emulatedMs: 4000,
          message: 'shared keyboard owns the panel key',
        });
        await pollEmulated(session, held, (n) => n === 1, {
          emulatedMs: 4000,
          intervalMs: 10,
          message: 'native generated note-on after keyboard press',
        });
      } finally {
        await edge('TRIG 9', false);
      }
      await pollEmulated(session, held, (n) => n === 0, {
        emulatedMs: 4000,
        intervalMs: 10,
        message: 'paired native release after keyboard release',
      });
      expect(await held()).toBe(0);
      const learn = async () => {
        await tap(48); // Encoder H, CHRD on ARP.
        await tap('DOWN');
        await tap('YES'); // Release of the menu selection must leave LEARN open.
      };
      const lastNote = (frame: Buffer, index: number) => {
        const x = 24 + 25 * (index % 4);
        const y = 22 + 9 * Math.floor(index / 4);
        return crop(frame, x, y, x + 22, y + 6).reduce((a, b) => a + b, 0) > 95;
      };
      const track = await session.client.memPeek(sym('pattern_slots'));
      if (!track) throw new Error('Missing A01 track settings');
      // T1's TkParams.chord is byte 8. Its USER recipe follows the 16-byte TkParams.
      const recipe = async () => Buffer.from(await read(track + 8, 41));
      const beforeLearn = await recipe();
      await learn();
      const pads = [9, 11, 13, 11];
      for (const [index, pad] of pads.entries()) {
        await tap('TRIG ' + pad);
        const preview = await waitFrame('LEARN highlights note ' + (index + 1), (f) => lastNote(f, index));
        if (index) expect(lastNote(preview, index - 1), 'previous pitch loses focus').toBe(false);
        if (index === pads.length - 1) await capture('track-learn', preview);
      }
      expect(await recipe(), 'preview leaves the stored notes untouched').toEqual(beforeLearn);
      await tap('YES');
      const saved = await recipe();
      expect(saved[0], 'YES selects USER directly').toBe(11);
      expect(saved[8], 'all four notes were saved').toBe(4);
      expect(saved[15], 'a repeated pitch keeps its position').toBe(saved[11]);
      await learn();
      await tap('TRIG 12');
      await waitFrame('a new LEARN begins at the first note', (f) => lastNote(f, 0) && !lastNote(f, 3));
      await tap('NO');
      expect(await recipe(), 'NO preserves the saved USER phrase').toEqual(saved);
      await learn();
      await tap('TRIG 9');
      await tap('TRIG 11');
      const draft = await waitFrame('second draft is ready for detail edits', (f) => lastNote(f, 1));
      await tap(48); // CHRD still opens the detailed list before saving.
      await capture('track-notes', await waitRedraw('CHRD opens NOTES from the preview', draft));
      await tap('YES');
      expect((await recipe())[8], 'the detailed list applies the previewed draft').toBe(2);
      await tap('KEYBOARD');
      await tap(1);
      await capture('track-keys');
      expect(await drawnText(), 'KEYS control labels render below the header').toBeGreaterThan(135);

      const checkPage = async (stem: string, isArp: boolean, nativeColumn: Buffer, valueColumn: Buffer) => {
        const controls = isArp ? [0, 1, 2, 3, 4, 5, 6, 7] : [0, 1, 2, 3, 7];
        // On KEYS, MAX (B) is track-only and G is part of the piano. H locks CHRD on either page.
        const lockable = isArp ? controls : [0, 2, 3, 7];
        // the knobs (GATE and SWNG; STRM), whose captions show their values with TRIG held, as the stock VFAD and PTIM
        const knobs = isArp ? [2, 5] : [3];
        // Approach the endpoints from both directions. The step writes then
        // keep the same displayed values, isolating inversion from the value change.
        // Keep KEYS on PLAY: BUILD shows chord inversion on track VOIC instead of the step's voicing.
        const directions = isArp ? [1, 1, 1, 1, -1, 1, 1, 1] : [1, 0, -1, 1, 0, 0, 0, -1];
        const turns = isArp ? [2, 2, 2, 2, 2, 2, 2, 3] : [2, 0, 2, 6, 0, 0, 0, 3];
        // Set CHRD first because SCALE hides the whole upper row of KEYS.
        for (const encoder of isArp ? lockable : [7, 0, 2, 3]) {
          for (let i = 0; i < turns[encoder]!; ++i) {
            const edit = () => turn(encoder + 1, 30 * directions[encoder]!);
            if ((isArp && encoder === 2) || (!isArp && encoder === 3)) {
              await hold(`PUSH ${'ABCDEFGH'[encoder]}`, edit);
            } else {
              await edit();
            }
          }
        }
        const labels = isArp ? midiArp : midiKeys;
        const changed = async (reference: Buffer) => {
          const frame = await pixels();
          return controls.filter((i) => !cellCaption(frame, i).equals(cellCaption(reference, i)));
        };
        // A caption within its own cell (21 pixels): a long value next door (STRM's 500MS) reaches into cellCaption's span.
        const ownCaption = (frame: Buffer, encoder: number) => {
          const x = 23 + 26 * (encoder % 4);
          const y = encoder < 4 ? 32 : 59;
          return crop(frame, x, y, x + 20, y + 4);
        };
        const changedOwn = async (reference: Buffer) => {
          const frame = await pixels();
          return controls.filter((i) => !ownCaption(frame, i).equals(ownCaption(reference, i)));
        };
        await pollEmulated(
          session,
          () => changed(labels),
          (indices) => indices.length === 0,
          {
            emulatedMs: 9000,
            message: `${stem} focuses expire before collecting the idle frame`,
          },
        );
        const idle = await pixels();
        expect(trackColumn(idle), `${stem} idle track column`).toEqual(nativeColumn);
        await capture(`${stem}-idle`);
        if (!isArp) {
          // The white keys continue through the old G slot. Its push should leave KEYS alone.
          const keyboard = (frame: Buffer) => crop(frame, 24, 42, 94, 63);
          expect(cellCaption(idle, 6).includes(1), `${stem} G has no caption`).toBe(false);
          expect(crop(idle, 76, 52, 93, 55).filter(Boolean).length).toBeGreaterThan(56);
          await tap('PUSH G');
          expect(keyboard(await pixels()), `${stem} G leaves the keyboard visible`).toEqual(keyboard(idle));
        }
        await hold('PAGE TRIG', async () => {
          try {
            await pollEmulated(
              session,
              () => changedOwn(idle),
              (indices) => indices.join() === knobs.join(),
              { emulatedMs: 3000, message: `${stem} shows every knob's value, the other captions stay` },
            );
          } finally {
            await capture(`${stem}-values`);
          }
          const shown = await pixels();
          expect(trackColumn(shown), `${stem} held track column`).toEqual(valueColumn);
          for (const i of controls) {
            expect(cellCaption(shown, i).includes(1), `${stem} visible value ${i + 1}`).toBe(true);
            expect(cellGraphic(shown, i), `${stem} preserves graphic ${i + 1} during hold`).toEqual(
              cellGraphic(idle, i),
            );
          }
        });
        await pollEmulated(
          session,
          () => changed(idle),
          (indices) => indices.length === 0,
          { emulatedMs: 2000, message: `${stem} restores every caption on release` },
        );
        await capture(`${stem}-released`);
        if (isArp) {
          // SCALE (18) to MAJ7 (10) in the menu. A panel turn accepts at most 30 ticks.
          await turn(8, -24);
          await turn(8, -8);
          await hold('PAGE TRIG', async () => {
            await pollEmulated(
              session,
              () => changedOwn(idle),
              (indices) => indices.join() === knobs.join(),
              { emulatedMs: 3000, message: `${stem} holds the value view long enough to avoid a page turn` },
            );
            // the chord is CHRD's text graphic, on the stock text rows 46 to 50
            const reading = await pixels();
            await capture(`${stem}-right-edge`);
            const width = Array.from({ length: 22 }, (_, i) => 101 + i).filter((x) =>
              crop(reading, x, 46, x, 50).includes(1),
            ).length;
            expect(width, `${stem} renders a four-glyph chord at the right edge`).toBeGreaterThan(13);
            expect(crop(reading, 123, 46, 125, 50).includes(1), `${stem} preserves the right margin`).toBe(false);
          });
          await turn(8, 8);
          await turn(8, 24);
        }

        await hold('TRIG 1', async () => {
          const before = await pixels();
          for (const i of lockable) {
            const edit = () => turn(i + 1, 12 * directions[i]!);
            if ((isArp && i === 2) || (!isArp && i === 3)) {
              await hold(`PUSH ${'ABCDEFGH'[i]}`, edit);
            } else {
              await edit();
            }
          }
          const missingInversion = async () => {
            const frame = await pixels();
            return lockable.filter((i) => !cellGraphic(frame, i).equals(inverse(cellGraphic(before, i))));
          };
          try {
            await pollEmulated(session, missingInversion, (indices) => indices.length === 0, {
              emulatedMs: 3000,
              message: `${stem} inverts every lockable widget at matching values`,
            });
          } finally {
            await capture(`${stem}-step-all-locked`);
          }
          // Keep the all-locked frame and verify each lock's independent clear path.
          for (const i of lockable) await tap(`PUSH ${'ABCDEFGH'[i]}`);
          await pollEmulated(
            session,
            pixels,
            (frame) => lockable.every((i) => cellGraphic(frame, i).equals(cellGraphic(before, i))),
            { emulatedMs: 3000, message: `${stem} restores each widget after step lock clear` },
          );
          await capture(`${stem}-step-cleared`);
        });
      };

      for (const [kind, track] of [
        ['audio', 1],
        ['midi', 2],
      ] as const) {
        await modified('TRK', `TRIG ${track}`);
        await tap('SRC');
        for (let page = 0; page < 3; ++page) await tap('PAGE TRIG');
        await tap('RECORD');
        await tap('TRIG 1');
        await tap('TRIG 3');
        const nativeColumn = trackColumn(shared.get(`${kind}-trig-2`)!);
        const valueColumn = trackColumn(shared.get(`${kind}-trig-2-values`)!);
        await checkPage(`${kind}-arp-matrix`, true, nativeColumn, valueColumn);
        const before = await pixels();
        await hold('TRIG 1', () => hold('TRIG 3', () => turn(4, 12)));
        for (const step of [1, 3]) {
          await hold(`TRIG ${step}`, async () => {
            try {
              await pollEmulated(
                session,
                async () => cellGraphic(await pixels(), 3).equals(inverse(cellGraphic(before, 3))),
                Boolean,
                { emulatedMs: 3000, message: `${kind} multi-step RATE lock reached step ${step}` },
              );
            } finally {
              await capture(`${kind}-arp-matrix-multi-${step}`);
            }
          });
        }
        await hold('TRIG 1', () => hold('TRIG 3', () => tap('PUSH D')));
        if (kind === 'audio') await turn(1, -16); // Disable ARP for the chord preview below.
        await tap('PAGE TRIG');
        await checkPage(`${kind}-keys-matrix`, false, nativeColumn, valueColumn);
        await tap('RECORD');
        const keysCaption = cellCaption(midiKeys, 0);
        const showingIdleKeys = async () => cellCaption(await pixels(), 0).equals(keysCaption);
        await pollEmulated(session, showingIdleKeys, Boolean, {
          emulatedMs: 9000,
          message: `${kind} KEYS encoder focus expires before opening Quantize`,
        });
        await capture(`${kind}-keys-matrix-before-quantize`);
        // A covering native Quantize view must return to KEYS without cycling TRIG.
        await modified('FUNC', 'PAGE TRIG');
        expect(await showingIdleKeys()).toBe(false);
        await capture(`${kind}-keys-matrix-quantize`);
        await tap('NO');
        try {
          await pollEmulated(session, showingIdleKeys, Boolean, {
            emulatedMs: 9000,
            message: `${kind} returns to KEYS from Quantize`,
          });
        } finally {
          await capture(`${kind}-keys-matrix-return`);
        }
        if (kind === 'audio') {
          // Follow the same compact H path as a PROG track on TRIG 4.
          // Check actual native voice ownership, independently of the OLED.
          await hold('PUSH H', () => turn(8, 20));
          await tap('PUSH H');
          const voice = async (on: boolean, message: string) => {
            await pollEmulated(session, held, (n) => n === Number(on), { emulatedMs: 2500, intervalMs: 10, message });
          };
          await voice(false, 'opening KEYS is silent');
          await tap('TRIG 11');
          await voice(true, 'step 11 previews the resolved chord on the audio track');
          await tap('KEYBOARD');
          await voice(false, 'switching to note entry releases the step preview');
          await hold('TRIG 3', () => voice(true, 'the D pad sounds the KEYS draft'));
          await voice(false, 'the last key release silences the draft');
          await tap('NO');
        }
      }
      await session.expectNoFault('shared track keyboard');
    },
  );
});
