import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { expect, test } from 'vitest';
import { TRACK_CONFIG_BYTES, TRACK_STEPS_OFFSET, trackKeyboardCard, trackKeyboardSymbols } from './track-card.ts';

describeOn('dt2', 'shared keyboard track clipboard', () => {
  const handle = withSession({
    ...trackKeyboardCard(liveOptions('dt2', { fresh: true })),
    dsp: 'sharc',
    restart: false,
  });
  test(
    'copies, clears, and restores one track through the native clipboard',
    async () => {
      const { session } = handle;
      const { syx, plan } = await prepareRuntimePlanModulesOffline(
        session.options,
        session.runDir,
        session.runDir,
        ['DKRT_BOOT', 'tk_storage_info', 'pattern_slots'],
        { modules: ['core/track-keyboard', 'core/health'] },
      );
      await session.client.firmwareLoad({
        syx,
        base_sha256: plan.base.syx_sha256,
        start: 'auto',
        force: true,
        auto_no: true,
        card: session.cardPath,
      });
      await session.client.call('run.mode', { mode: 'free' });
      await expectRuntimeUi(session, plan, session.runDir);
      const sym = await trackKeyboardSymbols(session, plan);

      const { tap, turn, edge } = acknowledgedPanel(session);
      const modified = async (modifier: string, key: string) => {
        await edge(modifier, true);
        try {
          await tap(key);
        } finally {
          await edge(modifier, false);
        }
      };
      const arp = async (track: number) => {
        const pattern = await session.client.memPeek(sym('pattern_slots'));
        if (!pattern) return 0;
        const offset = TRACK_CONFIG_BYTES * (track - 1);
        const word = await session.client.memPeek(pattern + (offset & ~3));
        if (word === null) throw new Error('Unreadable A01 keyboard data');
        return (word >>> (8 * (3 - (offset & 3)))) & 0xff; // TkTrackConfig.params.arp.
      };
      const expectArp = (track: number, enabled: boolean, message: string) =>
        pollEmulated(
          session,
          () => arp(track),
          (n) => n === Number(enabled),
          { emulatedMs: 5000, message },
        );
      const copies = () => session.client.memPeek(sym('tk_storage_info') + 8);

      await modified('TRK', 'TRIG 2');
      for (let page = 0; page < 3; ++page) await tap(1);
      await turn(1, 12);
      await expectArp(1, false, 'source edits leave track 1 alone');
      await expectArp(2, true, 'source track 2 ARP is enabled');
      // Give the source one native trig as well as the keyboard attachment.
      // In grid recording, FUNC+RECORD/STOP/PLAY apply to the track sequence.
      await tap('RECORD');
      await tap('TRIG 3');
      const initialCopies = (await copies()) ?? 0;
      await modified('FUNC', 'RECORD');
      await pollEmulated(session, copies, (n) => (n ?? 0) > initialCopies, {
        emulatedMs: 5000,
        message: 'copy captured track 2 keyboard settings',
      });

      await modified('TRK', 'TRIG 1');
      await modified('FUNC', 'STOP');
      await expectArp(1, true, 'paste sets the destination track ARP');
      await modified('FUNC', 'STOP');
      await expectArp(1, false, 'undo paste restores the destination settings');
      await modified('FUNC', 'STOP');
      await expectArp(1, true, 'the clipboard remains available after undo');

      await modified('FUNC', 'PLAY');
      await expectArp(1, false, 'clear removes the same track keyboard attachment');
      await expectArp(2, true, 'clear leaves neighboring track settings');
      await modified('FUNC', 'PLAY');
      await expectArp(1, true, 'undo clear restores the track keyboard attachment');
      // A single source chord needs one free seed slot on paste. Fill all
      // other slots with unrelated steps, then verify native and shared state.
      const pattern = (await session.client.memPeek(sym('pattern_slots')))!;
      const seedRows = Buffer.alloc(238 * 32);
      for (let row = 0; row < 32; row++) {
        const offset = row * 238;
        seedRows.writeUInt16BE(row === 0 ? 129 : 256 + row, offset);
        seedRows[offset + 2] = 1; // TkPatternSeed.seed.count.
        seedRows[offset + 14] = 60;
        seedRows[offset + 15] = 100;
      }
      const seeds = pattern + TRACK_STEPS_OFFSET + 128 * 62;
      await session.client.call('mem.cf.write', { addr: seeds, hex: seedRows.toString('hex') });
      await modified('TRK', 'TRIG 2');
      await tap('TRIG 5');
      await modified('FUNC', 'RECORD');
      await modified('TRK', 'TRIG 1');
      const step5 = async () => ((await session.client.memPeek(0x41776cb8 + 8)) ?? 0) & 0x1_0000;
      expect(await step5(), 'track 1 does not contain the source trig').toBe(0);
      const rejected = await session.client.memPeek(sym('tk_storage_info') + 12);
      await modified('FUNC', 'STOP');
      expect(await session.client.memPeek(sym('tk_storage_info') + 12), 'the native paste was refused').toBe(
        (rejected ?? 0) + 1,
      );
      expect(await step5(), 'refusal preserves the native track').toBe(0);
      expect(await arp(1), 'refusal preserves the destination attachment').toBe(1);
      await session.client.call('mem.cf.write', { addr: seeds + 31 * 238, hex: '0000' });
      await modified('FUNC', 'STOP');
      expect(await step5(), 'the paste applies with exactly one slot available').not.toBe(0);
      await modified('FUNC', 'STOP');
      expect(await step5(), 'native undo restores the old track').toBe(0);
      await session.expectNoFault('track keyboard clipboard');
    },
  );
});
