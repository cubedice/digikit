import fs from 'node:fs';
import path from 'node:path';
import { afterAll, beforeAll, expect, test, vi } from 'vitest';
import { repoRoot } from '@digi/test-support';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { waitInstrumentReady } from '@digi/regression/runtime/instrument-ready.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { captureRemoteOled } from '@digi/regression/runtime/remote.ts';
import { moduleArtifact } from '@digi/regression/runtime/module-artifact.ts';
import { seedModules, seedServices } from '@digi/regression/runtime/card-seed.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { envelope } from './audio.ts';
import { canopyPanel } from './canopy-panel.ts';
import { trackKeyboardSymbols } from '../../../../../runtime/platform/track-keyboard/tests/track-card.ts';

describeOn('dt2', 'CANOPY shared track keyboard', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions('dt2', { fresh: true });
  const fixtureRoot = fs.realpathSync(path.join(repoRoot(), 'out'));
  const card = fs.mkdtempSync(path.join(fixtureRoot, 'track-keyboard-canopy-'));
  beforeAll(async () => {
    for (const name of ['1-sine220.wav', '2-sine880.wav', '3-noise.wav'])
      fs.copyFileSync(path.join(liveSampleFolder('dt2')!, name), path.join(card, name));
    await seedModules(card, 'dt2', [{ file: moduleArtifact('dt2', 'digikit/canopy'), needs: ['machines', 'instrument'] }]);
    await seedServices(card, 'dt2', ['track-keyboard']);
  });
  afterAll(() => {
    const owned = fs.realpathSync(card);
    if (path.dirname(owned) !== fixtureRoot || !path.basename(owned).startsWith('track-keyboard-canopy-'))
      throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  const handle = withSession({
    ...options,
    cardImage: () => seededCard('dt2', options.firmware, card, { selection: ['modules/canopy.dkm'] }),
    dsp: 'sharc',
    restart: false,
  });

  test('owns an unedited CANOPY track with its Sound performance settings, and a TRIG edit makes them the track own', { timeout: 420_000 }, async () => {
    const { session } = handle;
    const output = fs.mkdtempSync(path.join(fixtureRoot, 'tk-canopy-ui-'));
    const { syx, plan } = await prepareRuntimePlanModulesOffline(
      session.options,
      session.runDir,
      output,
      [
        'DKRT_BOOT',
        '_iv_lock_slots',
        '_iv_shared_controls',
        '_ir_rows',
      ],
      { modules: ['core/track-keyboard', 'core/instrument-play', 'core/health'] },
    );
    const epoch = Number((await session.status()).epoch);
    await session.client.firmwareLoad({
      syx,
      base_sha256: plan.base.syx_sha256,
      start: 'auto',
      force: true,
      auto_no: true,
      card: session.cardPath,
    });
    await session.client.call('run.mode', { mode: 'free' });
    await expectRuntimeUi(session, plan, output, { afterEpoch: epoch, emulatedMs: 180_000 });
    const sym = await trackKeyboardSymbols(session, plan, ['instrument']);
    const cf = async (name: string, index = 0) => {
      const value = await session.client.memPeek(sym(name) + 4 * index);
      if (value === null) throw new Error(`Missing ${name}[${index}]`);
      return value >>> 0;
    };
    const byteAt = async (addr: number) => {
      const value = await session.client.memPeek((addr & ~3) >>> 0);
      if (value === null) throw new Error(`Missing byte at 0x${addr.toString(16)}`);
      return (value >>> (24 - 8 * (addr & 3))) & 255;
    };
    const halfAt = async (addr: number) => ((await byteAt(addr)) << 8) | (await byteAt(addr + 1));
    const byte = (name: string, offset = 0) => byteAt(sym(name) + offset);
    await waitInstrumentReady(session, cf);
    const { edge, tap, turn } = acknowledgedPanel(session);
    await edge('FUNC', true);
    try {
      await tap('SRC');
    } finally {
      await edge('FUNC', false);
    }
    for (let i = 0; i < 20; ++i) await tap('DOWN');
    await tap('YES');
    await tap('YES');
    // The track keyboard is CANOPY's note engine from the start: before any TRIG edit it plays the track with the performance settings
    // its Sound carries. This Sound is a pure pad, so the direct lane alone.
    await pollEmulated(session, () => byte('track_keyboard_lanes'), (n) => n === 1, {
      emulatedMs: 20000,
      message: 'the shared keyboard owns the unedited CANOPY track with its Sound pad lane',
    });
    const srcPage = () => cf('ip_src_debug', 1);
    const nextSrcPage = async (page: number) => {
      await tap('SRC');
      await pollEmulated(session, srcPage, (current) => current === page, {
        emulatedMs: 4000,
        message: `the native SRC cycle reaches page ${page + 1}`,
      });
    };
    const captureSrc = async (name: string) =>
      fs.copyFileSync(await captureRemoteOled(session, `tk-canopy-${name}`), path.join(output, `${name}.png`));
    await tap('SRC');
    for (let i = 0; i < 2 && (await srcPage()) !== 0; i++) await tap('SRC');
    expect(await srcPage()).toBe(0);
    await captureSrc('velvet-voice');
    await nextSrcPage(1);
    await captureSrc('velvet-fm-env');
    await nextSrcPage(2);
    await captureSrc('velvet-detail');
    await nextSrcPage(0);
    expect(await byte('track_keyboard_lanes')).toBe(1);
    const unedited = await cf('tk_panel_claim_hits');
    await tap('KEYBOARD');
    await tap('TRIG 9');
    await pollEmulated(
      session,
      () => cf('tk_panel_claim_hits'),
      (n) => n === unedited + 1,
      {
        emulatedMs: 4000,
        message: 'the shared owner takes the panel note of the unedited CANOPY track',
      },
    );
    await tap('KEYBOARD');
    await tap(1);
    await tap(1);
    await tap(1);
    await turn(1, 12);
    await pollEmulated(
      session,
      () => byte('track_keyboard_lanes'),
      (n) => n === 2,
      {
        emulatedMs: 5000,
        message: 'enabling ARP on a pad-only Sound selects the audible arp lane',
      },
    );
    const before = await cf('tk_panel_claim_hits');
    await tap('KEYBOARD');
    await tap('TRIG 9');
    await pollEmulated(
      session,
      () => cf('tk_panel_claim_hits'),
      (n) => n === before + 1,
      {
        emulatedMs: 4000,
        message: 'the shared owner takes the CANOPY panel note',
      },
    );
    await tap('KEYBOARD');
    const dsp = async (name: string, offset: number, len: number) => {
      const result = await session.client.call<{ hex: string }>('dsp.peek', {
        addr: sym(name) + offset,
        len,
      });
      const bytes = Buffer.from(result.hex, 'hex');
      return bytes.length === len ? bytes : null;
    };
    const mix = async () => (await dsp('_iv_shared_controls', 24, 4))?.readUInt32LE(0);
    await pollEmulated(session, mix, (n) => n === 127, {
      emulatedMs: 5000,
      message: 'the first held pad reaches the arp renderer without a Sound edit',
    });
    expect(await byte('track_keyboard_lanes')).toBe(2);
    await tap(1); // TRIG 4, KEYS
    await turn(1, 12);
    await pollEmulated(session, mix, (n) => n === 0, {
      emulatedMs: 5000,
      message: 'restoring both lanes restores the saved CANOPY blend',
    });
    expect(await byte('track_keyboard_lanes')).toBe(3);
    await tap('RECORD');
    const pattern = (await session.client.memPeek(0x4316501c)) ?? 0;
    expect(pattern, 'scheduled pattern is in ColdFire RAM').toBeGreaterThanOrEqual(0x40000000);
    expect(pattern).toBeLessThan(0x48000000);
    const firstStep = 0;
    const lockedStep = 4;
    const unlockedStep = 8;
    const hasNote = (flags: number) => (flags & 0x81) === 0x81;
    const trigFlags = (step: number) => halfAt(pattern + 2 * step);
    for (const step of [firstStep, lockedStep, unlockedStep]) {
      if (!hasNote(await trigFlags(step))) await tap(`TRIG ${step + 1}`);
      await pollEmulated(session, () => trigFlags(step), hasNote, {
        emulatedMs: 1000,
        message: `step ${step + 1} is a stock note trig`,
      });
    }
    await tap('SRC');
    expect(await cf('ip_src_debug', 1)).toBe(0);
    await edge(`TRIG ${lockedStep + 1}`, true);
    try {
      await turn(2, 20); // VOICE B is COLOR on Velvet.
    } finally {
      await edge(`TRIG ${lockedStep + 1}`, false);
    }
    await tap('RECORD');
    expect(hasNote(await trigFlags(lockedStep))).toBe(true);
    expect(hasNote(await trigFlags(unlockedStep))).toBe(true);
    const locks = pattern + 0x17e50;
    const lockMap = locks + 0x50a0;
    const colorLane = await byteAt(lockMap + 26);
    expect(colorLane, 'the panel saved the packed COLOR lock').toBeLessThan(80);
    const colorValues = locks + colorLane * 0x102 + 2;
    expect(await halfAt(colorValues + 2 * lockedStep), 'step 5 stores COLOR 84').toBe(((17 + 84) << 2) | 1);
    expect(await halfAt(colorValues + 2 * unlockedStep), 'step 9 has no COLOR lock').toBe(0xffff);

    // The panel records COLOR above. Seed the companion stock FREQ lock
    // directly in the emulator pattern, using native lane layout (finding 347).
    const cutoffIndex = 36;
    const lockedCutoff = 0x4300;
    expect(await byteAt(lockMap + cutoffIndex)).toBe(0xff);
    let cutoffLane = 0;
    while (cutoffLane < 80 && (await byteAt(locks + cutoffLane * 0x102)) !== 0xff) ++cutoffLane;
    expect(cutoffLane).toBeLessThan(80);
    const write = (addr: number, bytes: number[]) =>
      session.client.call('mem.cf.write', { addr, hex: Buffer.from(bytes).toString('hex') });
    const cutoffValues = locks + cutoffLane * 0x102 + 2;
    await write(cutoffValues - 2, [cutoffIndex, 0]);
    await write(cutoffValues + 2 * lockedStep, [lockedCutoff >>> 8, lockedCutoff & 255]);
    await write(lockMap + cutoffIndex, [cutoffLane]);
    const stepLockCount = locks + 0x5510 + lockedStep;
    expect(await byteAt(stepLockCount)).toBe(1);
    await write(stepLockCount, [2]);
    expect(await halfAt(cutoffValues + 2 * lockedStep)).toBe(lockedCutoff);
    expect(await halfAt(cutoffValues + 2 * unlockedStep)).toBe(0xffff);

    const slotCount = async () => (await dsp('_iv_lock_slots', 0, 4))?.readUInt32LE(0);
    const slotPair = async () => (await dsp('_iv_lock_slots', 4, 4))?.readUInt32LE(0);
    const color = async () => (await dsp('_iv_shared_controls', 72, 4))?.readUInt16LE(0);
    const baseColor = await color();
    expect(baseColor).toBe(64);
    expect(await byte('track_keyboard_lanes')).not.toBe(0);
    const cutoff = () => halfAt(0x80003362 + 2 * cutoffIndex);
    const baseCutoff = await cutoff();
    expect(baseCutoff).toBeGreaterThan(lockedCutoff);
    const beforePlay = await cf('tk_sequence_audio_hits');
    await tap('PLAY');
    await pollEmulated(
      session,
      async () => ({
        sequenceHits: await cf('tk_sequence_audio_hits'),
        count: await slotCount(),
        color: await color(),
        cutoff: await cutoff(),
      }),
      (status) =>
        status.sequenceHits === beforePlay + 1 &&
        status.count === 0 &&
        status.color === baseColor &&
        status.cutoff === baseCutoff,
      {
        emulatedMs: 1000,
        intervalMs: 10,
        message: 'the cached first trig at START reaches CANOPY before the first locked trig',
      },
    );
    const locked = await pollEmulated(
      session,
      async () => {
        return {
          count: await slotCount(),
          pair: await slotPair(),
          color: await color(),
          cutoff: await cutoff(),
          hits: await cf('tk_sequence_audio_locked_hits'),
          sequenceHits: await cf('tk_sequence_audio_hits'),
        };
      },
      (status) =>
        status.count === 1 &&
        status.pair === ((2 << 10) | 84) &&
        status.color === 84 &&
        status.cutoff === lockedCutoff &&
        status.hits > 0,
      {
        emulatedMs: 5000,
        intervalMs: 10,
        message: 'the CANOPY phrase receives both its packed COLOR lock and its native filter lock',
      },
    );
    await pollEmulated(
      session,
      async () => ({
        count: await slotCount(),
        color: await color(),
        cutoff: await cutoff(),
        sequenceHits: await cf('tk_sequence_audio_hits'),
      }),
      (status) =>
        status.sequenceHits > locked.sequenceHits &&
        status.count === 0 && status.color === baseColor && status.cutoff === baseCutoff,
      {
        emulatedMs: 8000,
        intervalMs: 10,
        message: 'the next unlocked CANOPY phrase restores base COLOR and filter cutoff',
      },
    );
    await tap('STOP');

    // Save a contrasting CANOPY Sound through the stock pool menu, then
    // restore the active track before assigning the pool Sound to one trig.
    const family = async () => (await dsp('_iv_shared_controls', 4, 4))?.readUInt32LE(0);
    const tune = async () => (await dsp('_iv_shared_controls', 0, 4))?.readUInt16LE(2);
    const fold = async () => (await dsp('_iv_shared_controls', 28 * 4, 4))?.readUInt16LE(0);
    const foldBias = async () => (await dsp('_iv_shared_controls', 29 * 4, 4))?.readUInt16LE(0);
    const nativeTune = async () => {
      const sound = await cf('ip_admission', 1);
      expect(sound, 'CANOPY is editing an admitted native Sound').toBeGreaterThanOrEqual(0x40000000);
      return halfAt(sound + 0x46);
    };
    const panel = canopyPanel(session, plan, sym);
    const baseTune = await nativeTune();
    expect(baseTune).toBe(0x4000);
    const poolSound = 0x4291377a;
    // This fresh project's tests visit only slots 001 and 002. One UP
    // returns to slot 001 even when the browser remembers its position.
    const poolTopPresses = 1;
    const savePoolSound = async (slot: number) => {
      const activeSound = await cf('ip_admission', 1);
      const type = await byteAt(activeSound + 0xa2);
      const tuning = await nativeTune();
      const sound = poolSound + (slot - 1) * 0x450;
      await panel.poolSave(1, slot, {
        topPresses: poolTopPresses,
        complete: () =>
          pollEmulated(
            session,
            async () => ({ type: await byteAt(sound + 0xa2), tuning: await halfAt(sound + 0x46) }),
            (state) => state.type === type && state.tuning === tuning,
            { emulatedMs: 3500, message: `the native pool saves CANOPY's machine and TUNE in slot ${slot}` },
          ),
      });
    };
    // Keep the original Sound in slot 002 so it can be recalled exactly,
    // regardless of how many native TUNE turns the stock accumulator accepts.
    await savePoolSound(2);
    await panel.voicePage(1);
    await turn(1, 8); // Velvet to the first wavetable, two WAVE increments.
    await pollEmulated(session, family, (value) => value === 2, {
      emulatedMs: 5000,
      message: 'VOICE WAVE selects the wavetable family',
    });
    expect(await srcPage()).toBe(0);
    await captureSrc('wavetable-voice');
    await nextSrcPage(1);
    await captureSrc('wavetable-fm-env');
    await nextSrcPage(2);
    expect(await fold()).toBe(0);
    await turn(2, 24);
    const poolFold = await pollEmulated(session, fold, (value) => value !== undefined && value > 0 && value <= 127, {
      emulatedMs: 5000,
      message: 'DETAIL B sends FOLD to the wavetable renderer',
    });
    await turn(3, 5);
    await turn(4, -6);
    await turn(5, 7);
    const poolFoldBias = await pollEmulated(
      session,
      foldBias,
      (value) => value !== undefined && (value & 31) > 0 && (value & 31) < 16 &&
        ((value >> 5) & 31) > 16 && ((value >> 10) & 31) > 0 && ((value >> 10) & 31) < 16,
      { emulatedMs: 5000, message: 'DETAIL C–E set independent fold biases' },
    );
    await captureSrc('wavetable-detail');
    await nextSrcPage(0);
    await turn(1, 20); // First wavetable to FM, five WAVE increments.
    await pollEmulated(session, family, (value) => value === 3, {
      emulatedMs: 5000,
      message: 'the contrasting Sound uses FM',
    });
    expect(await srcPage(), 'changing WAVE keeps VOICE selected').toBe(0);
    await captureSrc('fm-voice');
    await nextSrcPage(1);
    await captureSrc('fm-env');
    const attackPixels = async () => {
      const frame = await session.client.framebufferGet();
      const oled = Buffer.from(frame.data_b64 ?? '', 'base64');
      expect(oled.length).toBe(1024);
      const pixels: number[] = [];
      // Left side of the stock envelope, above the control names.
      for (let y = 14; y < 30; y++)
        for (let x = 24; x < 60; x++) pixels.push((oled[8 * x + 7 - (y >> 3)]! >> (y & 7)) & 1);
      return Buffer.from(pixels);
    };
    const beforeAttack = await attackPixels();
    expect(beforeAttack.includes(1), 'the idle stock envelope is visible').toBe(true);
    await turn(1, 30);
    await pollEmulated(session, attackPixels, (pixels) => !pixels.equals(beforeAttack), {
      emulatedMs: 4000,
      message: 'the envelope graph pixels change when FM ENV A increases attack',
    });
    await captureSrc('fm-env-attack-longer');
    await turn(1, -30);
    await nextSrcPage(2);
    expect(await fold(), 'the FM voice retains the track FOLD amount').toBe(poolFold);
    await captureSrc('fm-detail');
    const priorTurns = await cf('ip_src_debug', 4);
    // The stock encoder accumulator can consume the first detent batch.
    // Check the edited Sound directly and continue until the value changes.
    const tuneEdit = await pollEmulated(
      session,
      async () => {
        await turn(1, 8);
        await session.wait(500);
        return {
          raw: await nativeTune(),
          turns: (await cf('ip_src_debug', 4)) - priorTurns,
          encoder: await cf('ip_src_debug', 10),
          handlerResult: (await cf('ip_src_debug', 11)) | 0,
        };
      },
      (state) => state.raw !== baseTune,
      {
        emulatedMs: 5000,
        message: 'DETAIL A changes the native Sound TUNE before saving the pool entry',
      },
    ).catch(async (error) => {
      await panel.shot('source-native-tune-unchanged');
      throw error;
    });
    const poolTune = tuneEdit.raw;
    await nextSrcPage(0);
    await turn(1, 4); // FM to hard sync, one WAVE increment.
    await pollEmulated(session, family, (value) => value === 4, {
      emulatedMs: 5000,
      message: 'VOICE WAVE selects hard sync after FM',
    });
    const syncAmount = async () => (await dsp('_iv_shared_controls', 8, 4))?.readUInt32LE(0);
    const beforeSync = await syncAmount();
    expect(beforeSync).toBeTypeOf('number');
    await turn(2, 24);
    const poolSync = await pollEmulated(
      session,
      syncAmount,
      (value) => value !== undefined && value !== beforeSync && value <= 127,
      { emulatedMs: 5000, message: 'VOICE B sends the edited SYNC amount to the renderer' },
    );
    const syncControls = async () => {
      const packed = await dsp('_iv_shared_controls', 16 * 4, 11 * 4);
      const word = (index: number) => (packed?.readUInt32LE((index - 16) * 4) ?? 0) >>> 16;
      return {
        shape: word(16),
        window: word(17),
        source: word(18),
        sourceWidth: word(19),
        carrierWidth: word(20),
        envelope: word(25),
        carrierTune: word(26),
      };
    };
    await turn(3, 24); // CARR to square.
    await turn(4, 12); // SRC to square.
    await turn(5, 20);
    await turn(6, -20);
    await turn(7, 8);
    await captureSrc('hard-sync-voice');
    await nextSrcPage(1);
    await turn(5, 27);
    await turn(6, 26); // WIND in its ENV cell.
    const poolSyncControls = await pollEmulated(
      session,
      syncControls,
      (values) => values.shape === 0x303 && values.source === 1 && values.carrierWidth > 50 &&
        values.sourceWidth < 50 && values.carrierTune > 768 && values.window > 0 && values.envelope > 100,
      { emulatedMs: 5000, message: 'Sync sends waveform choices, duty cycles, detune and envelope controls' },
    );
    await captureSrc('hard-sync-envelope');
    expect(await fold(), 'the Sync voice retains the track FOLD amount').toBe(poolFold);
    expect(await foldBias(), 'the fold biases survive changing voices').toBe(poolFoldBias);
    const activeSound = await cf('ip_admission', 1);
    await savePoolSound(1);
    expect(await byteAt(poolSound + 0xa2)).toBe(await byteAt(activeSound + 0xa2));
    expect(await halfAt(poolSound + 0x46)).toBe(poolTune);
    await panel.poolLoad(1, 2, {
      topPresses: poolTopPresses,
      complete: () =>
        pollEmulated(
          session,
          async () => ({ family: await family(), tune: await nativeTune(), fold: await fold(), bias: await foldBias() }),
          (state) => state.family === 0 && state.tune === baseTune && state.fold === 0 && state.bias === 0,
          { emulatedMs: 5000, message: 'the base Sound is Velvet again with its original TUNE' },
        ),
    });
    const soundLock = pattern + 0x400 + lockedStep;
    expect(await byteAt(soundLock)).toBe(0xff);
    await write(soundLock, [0]); // The project pool is zero based.
    await tap('PLAY');
    const lockedSound = await pollEmulated(
      session,
      async () => ({
        family: await family(),
        sync: await syncAmount(),
        fold: await fold(),
        bias: await foldBias(),
        ...await syncControls(),
        tune: await tune(),
        cutoff: await cutoff(),
        hits: await cf('tk_sequence_audio_hits'),
      }),
      (state) => state.family === 4 && state.sync === poolSync && state.fold === poolFold && state.tune === poolTune &&
        state.bias === poolFoldBias && state.cutoff === lockedCutoff && state.shape === poolSyncControls.shape &&
        state.source === poolSyncControls.source && state.sourceWidth === poolSyncControls.sourceWidth &&
        state.carrierWidth === poolSyncControls.carrierWidth && state.carrierTune === poolSyncControls.carrierTune &&
        state.window === poolSyncControls.window && state.envelope === poolSyncControls.envelope,
      {
        emulatedMs: 8000,
        intervalMs: 10,
        message: 'the phrase recalls the entire Sync waveform bank with the stock cutoff lock',
      },
    );
    expect(await byte('track_keyboard_lanes')).not.toBe(0);
    await pollEmulated(
      session,
      async () => ({ family: await family(), tune: await tune(), hits: await cf('tk_sequence_audio_hits') }),
      (state) => state.hits > lockedSound.hits && state.family === 0 && state.tune === baseTune,
      {
        emulatedMs: 8000,
        intervalMs: 10,
        message: 'the next phrase restores the track source and TUNE',
      },
    );
    await tap('STOP');
    // A step locked to a Sound that is not CANOPY's (an empty pool entry on this disposable project) plays with the track's own Sound:
    // the track keyboard keeps the track, and no sample of a full cycle shows another source or TUNE.
    await write(soundLock, [127]);
    const beforeForeign = await cf('tk_sequence_audio_hits');
    const strays: unknown[] = [];
    await tap('PLAY');
    await pollEmulated(
      session,
      async () => {
        const state = {
          lanes: await byte('track_keyboard_lanes'),
          family: await family(),
          tune: await tune(),
          hits: await cf('tk_sequence_audio_hits'),
        };
        if (state.lanes === 0 || state.family !== 0 || state.tune !== baseTune) strays.push(state);
        return state;
      },
      (state) => state.hits >= beforeForeign + 4,
      {
        emulatedMs: 12000,
        intervalMs: 10,
        message: "the pattern with a step locked to a Sound that is not CANOPY's plays on",
      },
    );
    await tap('STOP');
    expect(strays, 'the track keyboard keeps the track and plays its own Sound on every step').toEqual([]);
    await write(soundLock, [0xff]);

    // Use the real scheduler on the saved-Sound trig with the direct lane.
    // Native step flags bit 15 overrides track RTRG, bit 1 enables it.
    // The native retrig length and rate bytes are stored per step.
    await tap('SRC');
    for (let page = 0; page < 3; page++) await tap(1);
    await turn(1, -12);
    await pollEmulated(session, () => byte('track_keyboard_lanes'), (n) => n === 1, {
      emulatedMs: 5000,
      message: 'native retrigs own the direct CANOPY track when ARP is disabled',
    });
    const flags = (await trigFlags(lockedStep)) | 0x8002;
    await write(pattern + 2 * lockedStep, [flags >>> 8, flags & 255]);
    await write(pattern + 0x100 + lockedStep, [127]);
    await write(pattern + 0x180 + lockedStep, [12]);
    await write(soundLock, [0]);
    const repeats = () => cf('tk_canopy_sequence_retrigs');
    const beforeRepeats = await repeats();
    await tap('PLAY');
    await pollEmulated(
      session,
      async () => ({ count: await repeats(), wave: await family(), appliedTune: await tune() }),
      (state) => state.count > beforeRepeats && state.wave === 4 && state.appliedTune === poolTune,
      { emulatedMs: 6500, intervalMs: 10, message: 'native RTRG restarts the saved CANOPY Sound' },
    );
    await tap('STOP');

    // Set the stock manual pad mode in this disposable emulated project.
    const project = (await session.client.memPeek(0x44f370a0))!;
    const settings = (await session.client.memPeek(project + 0x40))!;
    const mode = settings + 0x118;
    const priorMode = (await session.client.memPeek(mode))!;
    const manualRepeats = () => cf('tk_canopy_manual_retrigs');
    const beforeManual = await manualRepeats();
    await write(mode, [0, 0, 0, 2]);
    await edge('TRIG 9', true);
    try {
      await pollEmulated(session, manualRepeats, (count) => count >= beforeManual + 2, {
        emulatedMs: 2500,
        intervalMs: 10,
        message: 'CANOPY sounds multiple manual RETRIGS pulses with transport stopped',
      });
    } finally {
      await edge('TRIG 9', false);
      const previous = Buffer.alloc(4);
      previous.writeUInt32BE(priorMode);
      await write(mode, [...previous]);
    }
    // In normal track mode, the keyboard and ordinary track audition
    // inherit the track's enabled RTRG rate while transport is stopped.
    const trackFlags = pattern + 0x482;
    const trackRate = pattern + 0x48a;
    const inherited = await halfAt(trackFlags);
    const inheritedRate = await byteAt(trackRate);
    const liveRepeats = () => cf('tk_canopy_live_retrigs');
    const checkLiveRepeats = async (gesture: (down: boolean) => Promise<unknown>, message: string) => {
      const before = await liveRepeats();
      await gesture(true);
      try {
        await pollEmulated(session, liveRepeats, (n) => n >= before + 2, {
          emulatedMs: 2500,
          intervalMs: 10,
          message,
        });
      } finally {
        await gesture(false);
      }
      const released = await liveRepeats();
      await session.wait(450);
      expect(await liveRepeats(), 'released audition leaves no RTRG pulse running').toBe(released);
    };
    const originalMode = Buffer.alloc(4);
    originalMode.writeUInt32BE(priorMode);
    await write(mode, [0, 0, 0, 0]);
    await write(trackRate, [12]); // Stock 1/32.
    try {
      await tap('SRC');
      await tap(1);
      await tap(1); // TRIG 2, RTRG on A.
      await turn(1, -12);
      await pollEmulated(session, () => halfAt(trackFlags), (n) => (n & 2) === 0, {
        emulatedMs: 1000,
        message: 'TRIG 2 A can turn CANOPY track RTRG off without a held step',
      });
      await turn(1, 12);
      await pollEmulated(session, () => halfAt(trackFlags), (n) => (n & 2) !== 0, {
        emulatedMs: 1000,
        message: 'TRIG 2 A can turn CANOPY track RTRG on without a held step',
      });
      await checkLiveRepeats(
        (down) => edge('TRIG 1', down), 'normal track audition follows the track RTRG setting',
      );
      await tap('KEYBOARD');
      try {
        await checkLiveRepeats(
          (down) => edge('TRIG 9', down), 'keyboard mode follows the track RTRG setting',
        );
      } finally {
        await tap('KEYBOARD');
      }
      // Native USB receive, Auto Channel 1, and Receive Notes.
      const midiSettings = [[0x429368ca, 3], [0x42936872, 0], [0x429368ee, 1]] as const;
      const previousMidi = await Promise.all(
        midiSettings.map(async ([address]) => (await session.client.memPeek(address))!),
      );
      const writeWord = (address: number, value: number) => {
        const bytes = Buffer.alloc(4);
        bytes.writeUInt32BE(value >>> 0);
        return write(address, [...bytes]);
      };
      try {
        for (const [address, value] of midiSettings) await writeWord(address, value);
        await session.wait(120);
        await checkLiveRepeats(
          (down) => session.client.call('midi.usb.in', { bytes: [down ? 0x90 : 0x80, 60, down ? 100 : 0] }),
          'USB MIDI follows the track RTRG setting',
        );
      } finally {
        for (const [i, [address]] of midiSettings.entries()) await writeWord(address, previousMidi[i]!);
      }
    } finally {
      await write(trackFlags, [inherited >>> 8, inherited & 255]);
      await write(trackRate, [inheritedRate]);
      await write(mode, [...originalMode]);
    }
    // Reproduce a held keyboard pad on the FM voice, MIN7, INV1, GATE 46,
    // OCTS +1. The pattern editor stays open for the sparse USER and POCKET.
    await panel.voicePage(1);
    await turn(1, 28);
    await pollEmulated(session, family, (v) => v === 3, {
      emulatedMs: 4000,
      message: 'the held-pad arp check uses FM',
    });
    for (let page = 0; page < 3; ++page) await tap(1);
    await turn(1, 12);
    await turn(3, -4);
    await turn(5, 4);
    await tap(1); // TRIG 4, KEYS
    await turn(1, -12);
    await turn(8, 20);
    await turn(8, 24); // CHRD from PLAY to MIN7, eleven choices.
    await turn(3, 8);
    await tap('SRC');
    for (let page = 0; page < 3; ++page) await tap(1);
    expect(await byte('track_keyboard_lanes')).toBe(2);
    const state = (await dspWords(session, sym('_ir_rows'), 5))[4]!;
    const playArp = async (name: string, voices: number) => {
      const file = path.join(output, name + '.f32le');
      const claims = await cf('tk_panel_claim_hits');
      const pitches = new Set<number>();
      await tap('KEYBOARD');
      try {
        await session.client.call('pcm.tap', { action: 'capture', path: file });
        try {
          await edge('TRIG 9', true);
          try {
            await pollEmulated(session, async () => {
              if (voices) {
                const pad = await dspWords(session, state, 32);
                return [0, 8, 16, 24].filter((i) =>
                  pad[i] && (pad[i + 1]! & 3) === 1 && pad[i + 7],
                ).length;
              }
              const arp = await dspWords(session, state + 544, 16);
              if (arp[0] && arp[7]) pitches.add(arp[15]!);
              return pitches.size;
            }, (n) => n === (voices || 4), {
              emulatedMs: 2500,
              intervalMs: 8,
              message: name + ' reaches the expected CANOPY voices on one held keyboard pad',
            });
            await session.wait(150);
          } finally {
            await edge('TRIG 9', false);
          }
        } finally {
          await session.client.call('pcm.tap', { action: 'capture_stop' });
        }
      } finally {
        await tap('KEYBOARD');
      }
      expect(await cf('tk_panel_claim_hits'), name).toBe(claims + 1);
      expect(Math.max(...envelope(fs.readFileSync(file))), name + ' sounds').toBeGreaterThan(-50);
    };
    await playArp('ordinary', 0);
    await tap('PUSH B');
    await turn(2, 24);
    await turn(2, 12); // USER
    await turn(5, 12); // 3RD on step 1, then fifteen rests
    await playArp('user-editor', 1);
    await turn(2, -28); // POCKET starts with ALL
    await playArp('pocket-editor', 4);
    await tap('NO');
    await turn(2, -12); // PATT to DOWN
    await playArp('ordinary-again', 0);
    await turn(2, 12); // PATT recalls POCKET
    await playArp('pocket-again', 4);
    await session.expectNoFault('CANOPY track keyboard handoff');
  });
});
