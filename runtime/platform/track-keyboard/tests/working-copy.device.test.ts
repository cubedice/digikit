import { emulatorRead } from '@digi/test-support/device/boot-window-emulator';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { liveProtocol } from '@digi/regression/runtime/protocol.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { expect, test } from 'vitest';
import { trackKeyboardCard, trackKeyboardSymbols } from './track-card.ts';

// The settings of track 1, the first TkTrackConfig of the record: POLY at +1, the chord at +8, the
// override at +55.
// The firmware's boot record writer alone (DKRT_SAVE_MODE bit 1, finding 40): what its power-off path stores. No serialization of
// the project runs, so only what is already in the working copy comes back.
const BOOT_RECORD_ONLY = 2;
const WORK_A01 = 0x4099d588 + 0x310;
const RECORD_BYTES = 0x15c00;
const TAIL = 0x15acc;

describeOn('dt2', 'track keyboard settings in the working copy', () => {
  const handle = withSession({ ...trackKeyboardCard(liveOptions('dt2', { fresh: true })), dsp: 'sharc', restart: false });

  test('a KEYS edit comes back after the boot record alone is written, also when the pattern is left at once', { timeout: 600_000 }, async () => {
    const { session } = handle;
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT', 'DKRT_SAVE_MODE', 'tk_work_info', 'pattern_slots'], {
      modules: ['core/track-keyboard', 'core/health'],
    });
    let sym = (name: string) => planSymbol(image.plan, name);
    const word = async (addr: number) => ((await session.client.memPeek(addr)) ?? 0) >>> 0;
    const track1 = async () => {
      const editing = await word(sym('editing'));
      if (!editing) return { poly: -1, chord: -1, override: -1 };
      const at = async (offset: number) => (await word(editing + (offset & ~3))) >>> (8 * (3 - (offset & 3))) & 0xff;
      return { poly: await at(1), chord: await at(8), override: await at(55) };
    };
    const editingPattern = () => word(sym('editing_pattern'));
    const writes = () => word(sym('tk_work_info'));
    const refusals = () => word(sym('tk_work_info') + 4);
    const setWord = (addr: number, value: number) => session.client.call('mem.cf.poke', { addr, value });
    const boot = async () => {
      await expectRuntimeUi(session, image.plan, session.runDir, { emulatedMs: 180_000 });
      sym = await trackKeyboardSymbols(session, image.plan);
    };
    const restart = async () => {
      await session.client.call('mem.cf.poke', { addr: sym('DKRT_SAVE_MODE'), value: BOOT_RECORD_ONLY });
      const epoch = Number((await session.status()).epoch);
      const dk = liveProtocol(session);
      await dk.restart();
      await dk.waitForBoot();
      await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
      sym = await trackKeyboardSymbols(session, image.plan);
    };
    await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath });
    await session.client.call('run.mode', { mode: 'free' });
    await boot();
    const { edge, tap, turn } = acknowledgedPanel(session);
    await tap('NO'); // the stock FILE SYSTEM OK acknowledgement
    await edge('TRK', true);
    try {
      await tap('TRIG 1');
    } finally {
      await edge('TRK', false);
    }
    const keys = async () => {
      await tap('SRC');
      for (let page = 0; page < 4; page++) await tap('PAGE TRIG');
    };
    expect(await word(sym('pattern_slots')), 'visiting a pristine pattern allocates no attachment').toBe(0);
    expect(await track1(), 'a fresh pattern keeps the defaults').toMatchObject({ poly: 0, override: 0 });

    // 1. POLY and MAJ on A01's track 1, without a project save.
    const a01 = await editingPattern();
    const before = await writes();
    await keys();
    await turn(1, 12);
    await turn(8, 4);
    expect(await track1()).toEqual({ poly: 1, chord: 1, override: 1 });
    await pollEmulated(session, writes, (n) => n > before, {
      emulatedMs: 3000,
      message: 'the edit reaches the working copy',
    });
    await restart();
    expect(await track1(), 'the boot brings the KEYS settings back without a save').toEqual({ poly: 1, chord: 1, override: 1 });

    // 2. Leave a dirty pattern while its native working record is unavailable.
    // The adapter must keep its queued write until the record becomes available again.
    const previousWrites = await writes();
    const previousRefusals = await refusals();
    expect(await word(WORK_A01)).toBe(4);
    await setWord(WORK_A01, 0);
    await keys();
    await turn(8, 4); // MAJ to adjacent MIN, still stored as 5.
    expect(await track1()).toMatchObject({ chord: 5 });
    await tap('PTN');
    await tap('TRIG 2');
    await pollEmulated(session, editingPattern, (address) => address !== 0 && address !== a01, {
      emulatedMs: 500,
      message: 'the keyboard service switches from A01 to A02',
    });
    await pollEmulated(session, refusals, (n) => n > previousRefusals, {
      emulatedMs: 500,
      message: 'leaving the dirty pattern attempts its write',
    });
    expect(await writes(), 'the unavailable record was untouched').toBe(previousWrites);
    expect(await word(sym('pattern_slots') + 4), 'visiting A02 leaves its attachment unallocated').toBe(0);
    await setWord(WORK_A01, 4);
    await pollEmulated(session, writes, (n) => n > previousWrites, {
      emulatedMs: 1800,
      message: 'the former pattern is retried after the record returns',
    });
    // Simulate opening A02 after a firmware downgrade. Reuse the real A01
    // extension, changing only the TKPT version (outside the checksum).
    const read = emulatorRead(session);
    const header = Buffer.from(await read(WORK_A01 + TAIL, 11));
    expect(header.toString('ascii', 0, 4)).toBe('TKR1');
    expect(header.toString('ascii', 6, 10)).toBe('TKPT');
    const bytes = 6 + header.readUInt16BE(4);
    expect(bytes).toBeLessThanOrEqual(RECORD_BYTES - TAIL);
    const future = Buffer.from(await read(WORK_A01 + TAIL, bytes));
    future[10] = 9;
    await session.client.call('mem.cf.write', { addr: WORK_A01 + RECORD_BYTES + TAIL, hex: future.toString('hex') });
    await restart();
    await tap('PTN');
    await tap('TRIG 1');
    await pollEmulated(session, editingPattern, (address) => address === a01, {
      emulatedMs: 500,
      message: 'the keyboard service returns to A01 after reboot',
    });
    expect(await track1(), 'the edit made just before leaving the pattern came back').toEqual({ poly: 1, chord: 5, override: 1 });
    // The unknown settings must follow a real pattern copy through the
    // firmware clipboard. A03's working copy must retain every original byte.
    const select = async (step: number) => {
      const previous = await editingPattern();
      await tap('PTN');
      await tap('TRIG ' + step);
      await pollEmulated(session, editingPattern, (address) => address !== 0 && address !== previous, {
        emulatedMs: 1500,
        message: 'select A0' + step,
      });
    };
    const modified = async (key: string) => {
      await edge('FUNC', true);
      try {
        await tap(key);
      } finally {
        await edge('FUNC', false);
      }
    };
    await select(2);
    await keys();
    await turn(1, 12);
    expect(await track1(), 'unknown keyboard settings are read only').toMatchObject({ poly: 0, override: 0 });
    await modified('RECORD');
    await select(3);
    const target = WORK_A01 + 2 * RECORD_BYTES + TAIL;
    await modified('STOP');
    await pollEmulated(session, () => word(target), (tag) => tag === 0x544b5231, {
      emulatedMs: 5000,
      message: 'the A02 extension reaches A03 after paste',
    });
    expect(Buffer.from(await read(target, future.length))).toEqual(future);
    await session.expectNoFault('track keyboard settings in the working copy');
  });
});
