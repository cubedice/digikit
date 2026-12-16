import fs from 'node:fs';
import path from 'node:path';
import { createHash } from 'node:crypto';
import { repoRoot } from "@digi/test-support";
import { Session } from "@digi/test-support/device";
import { afterAll, beforeAll, expect, onTestFinished, test, vi } from 'vitest';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveProtocol } from '@digi/regression/runtime/protocol.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { prepareRuntimePlanListedOffline } from '@digi/regression/runtime/runtime-plan.ts';
import { instrumentSymbols } from '@digi/regression/runtime/instrument-symbols.ts';
import { waitInstrumentReady } from '@digi/regression/runtime/instrument-ready.ts';
import { moduleArtifact } from '@digi/regression/runtime/module-artifact.ts';
import { cardAfter, overlayRecords } from '@digi/regression/runtime/write-safety.ts';
import { canopyPanel } from './canopy-panel.ts';
import { seedModules } from '@digi/regression/runtime/card-seed.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';

describeOn('dt2', 'CANOPY Sound transfer on the DT2', () => {
  // CANOPY Sound persistence through the stock preset transfers (finding 351):
  // a track Sound saved into the project's preset pool and loaded from it onto
  // another track and back, and a track Sound saved to the +Drive preset library
  // and loaded onto another track, in the same session and after a power cycle.
  // Every step is a native panel action on a disposable DTII card; OLED frames of
  // each menu step are kept as evidence.
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions('dt2', { fresh: true });
  const fixtureRoot = fs.realpathSync(path.join(repoRoot(), 'out'));
  const cardSeed = fs.mkdtempSync(path.join(fixtureRoot, 'canopy-transfer-card-'));
  const moduleFile = moduleArtifact('dt2', 'digikit/canopy');
  beforeAll(async () => {
    for (const name of ['1-sine220.wav', '2-sine880.wav', '3-noise.wav'])
      fs.copyFileSync(path.join(liveSampleFolder('dt2')!, name), path.join(cardSeed, name));
    await seedModules(cardSeed, 'dt2', [{ file: moduleFile, name: 'canopy.dkm', needs: ['machines', 'instrument', 'track-keyboard'] }]);
  });
  afterAll(() => {
    const owned = fs.realpathSync(cardSeed);
    if (path.dirname(owned) !== fixtureRoot || !path.basename(owned).startsWith('canopy-transfer-card-'))
      throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  const h = withSession({
    ...options,
    cardImage: () => seededCard('dt2', options.firmware, cardSeed, { selection: ['modules/canopy.dkm'] }),
    dsp: 'sharc',
    restart: false,
  });

  test('CANOPY settings travel with the Sound through the preset pool and the +Drive library', { timeout: 1_200_000 }, async () => {
    let session = h.session;
    let coldSession: Session | undefined;
    onTestFinished(async () => {
      await coldSession?.close();
    });
    const artifacts = path.join(repoRoot(), 'out/canopy-transfer', path.basename(session.runDir));
    fs.mkdirSync(artifacts, { recursive: true });
    console.info('CANOPY Sound transfer evidence:', artifacts);
    const log: Record<string, unknown> = {};
    onTestFinished(() => fs.writeFileSync(path.join(artifacts, 'probe.json'), JSON.stringify(log, null, 2)));
    const { syx, plan } = await prepareRuntimePlanListedOffline(
      session.options,
      session.runDir,
      artifacts,
      ['DKRT_BOOT', 'ip_sa_info', 'ip_sa_stats'],
      { modules: ['core/instrument-play', 'core/track-keyboard', 'core/health'] },
    );
    expect(createHash('sha256').update(fs.readFileSync(syx)).digest('hex')).toBe(plan.output?.syx_sha256);
    const boot = async (card: string) => {
      await session.client.firmwareLoad({
        syx,
        base_sha256: plan.base.syx_sha256,
        start: 'auto',
        force: true,
        auto_no: true,
        card,
      });
      await session.client.call('run.mode', { mode: 'free' });
    };
    const firstEpoch = Number((await session.status()).epoch);
    await boot(session.cardPath!);
    await expectRuntimeUi(session, plan, artifacts, { afterEpoch: firstEpoch, emulatedMs: 180_000 });
    let p = canopyPanel(session, plan, await instrumentSymbols(session, plan));
    await waitInstrumentReady(session, p.cf);
    expect(await liveProtocol(session).verifyFile('modules/canopy.dkm', fs.readFileSync(moduleFile))).toBe(true);

    // Two CANOPY tracks with different settings.
    await p.chooseCanopy(1);
    const a = await p.edit(1, 20, 12);
    await p.chooseCanopy(2);
    const b = await p.edit(2, -12, 8);
    expect(b).not.toEqual(a);
    expect(await p.sound(1), 'track 2 edits do not replace track 1').toEqual(a);
    log.edited = { a, b };

    // Preset pool: save track 1, change it, load the pool Sound onto track 2 and back onto track 1.
    await p.poolSave(1);
    log.afterPoolSave = await p.persistence();
    const a2 = await p.edit(1, 0, 10);
    expect(a2).not.toEqual(a);
    await p.poolLoad(2);
    await expect.poll(() => p.sound(2), { timeout: 30_000, message: 'pool Sound loaded onto track 2' }).toEqual(a);
    expect(await p.sound(1), 'loading onto track 2 leaves track 1').toEqual(a2);
    await p.poolLoad(1);
    await expect.poll(() => p.sound(1), { timeout: 30_000, message: 'pool Sound loaded back onto track 1' }).toEqual(a);
    log.afterPoolLoads = await p.persistence();
    await session.expectNoFault('CANOPY preset pool save and loads');

    // +Drive library: save track 2 (changed first), change it again, load the saved Sound onto track 1.
    const c = await p.edit(2, 0, 20);
    expect(c).not.toEqual(a);
    const bias = async (track: number) => {
      const own = await Promise.all(Array.from({ length: 4 }, (_, i) => p.cf('ip_tracks', i)));
      const slot = own.indexOf(track - 1);
      expect(slot, 'CANOPY owns the track').toBeGreaterThanOrEqual(0);
      // The low half of state word 13 is the packed fold biases.
      return (await p.cf('src_state', slot * 48 + 13)) & 0xffff;
    };
    const nativeDest = async (track: number, lfo: number) => {
      const own = await Promise.all(Array.from({ length: 4 }, (_, i) => p.cf('ip_tracks', i)));
      const slot = own.indexOf(track - 1);
      expect(slot, 'CANOPY owns the route on this track').toBeGreaterThanOrEqual(0);
      const sound = await p.cf('ip_admission', slot * 8 + 1);
      expect(sound).toBeGreaterThan(0);
      const word = await session.client.memPeek(sound + 0x1c + 0x10 * lfo);
      if (word === null) throw new Error('Missing native LFO destination');
      return (word >>> 16) & 0xffff;
    };
    await p.voicePage(2);
    const { tap, turn } = acknowledgedPanel(session);
    const browseDest = async (lfo: number, raw: number) => {
      await turn(4, 1);
      for (let i = 0; i < 70 && (await nativeDest(2, lfo)) !== raw; i++) await tap('DOWN');
      expect(await nativeDest(2, lfo), 'the native destination picker previews the target').toBe(raw);
    };
    await turn(1, 8); // Velvet to the first wavetable.
    await p.key('SRC');
    await p.key('SRC');
    await expect.poll(() => p.cf('ip_src_debug', 1), { timeout: 30_000 }).toBe(2);
    await turn(3, -13);
    await turn(4, 14);
    await turn(5, 10);
    await expect.poll(() => bias(2), { timeout: 30_000 }).toBeGreaterThan(0);
    const savedBias = await bias(2);
    // Both groups of targets are available in the same native picker.
    // Cancel a preview, then confirm a voice target and an independent bias.
    await tap('MOD');
    const original = await nativeDest(2, 0);
    const position = 0x1a0b;
    await browseDest(0, position);
    await tap('NO');
    await pollEmulated(session, () => nativeDest(2, 0), (raw) => raw === original, {
      emulatedMs: 3000,
      message: 'NO restores the exact original native destination',
    });
    await browseDest(0, position);
    await tap('YES');
    await tap('MOD');
    const bias2 = 0x1b09;
    await browseDest(1, bias2);
    await tap('YES');
    expect(await nativeDest(2, 0)).toBe(position);
    expect(await nativeDest(2, 1)).toBe(bias2);
    await p.voicePage(2);
    await turn(1, -8); // Return to Velvet while keeping the saved fold controls.
    await p.driveSave(2);
    log.afterDriveSave = await p.persistence();
    const d = await p.edit(2, 4, 0);
    expect(d).not.toEqual(c);
    await p.driveLoad(1);
    await expect.poll(() => p.sound(1), { timeout: 30_000, message: '+Drive Sound loaded onto track 1' }).toEqual(c);
    expect(await p.sound(2), 'loading onto track 1 leaves track 2').toEqual(d);
    await expect.poll(() => bias(1), { timeout: 30_000, message: '+Drive restores all fold controls' }).toBe(savedBias);
    log.afterDriveLoad = await p.persistence();
    log.values = { a2, c, d };
    await session.expectNoFault('CANOPY +Drive save and load');

    // Power cycle: a fresh emulator on the card the guest wrote, then load the
    // +Drive Sound onto a new CANOPY track. Only the saved record can supply it.
    const overlay = path.join(artifacts, 'saved-card.overlay.bin');
    await session.client.call('card.overlay', { path: overlay });
    log.writtenSectors = Array.from(overlayRecords(fs.readFileSync(overlay)), (record) => record.sector).length;
    if (!session.cardPath) throw new Error('No source card for the simulated power cycle');
    const savedCard = cardAfter(session.cardPath, overlay, path.join(session.runDir, 'transfer-saved-card'));
    coldSession = await Session.start({ ...options, card: undefined, cardImage: undefined, dsp: 'sharc', env: { DIGI_COLD_RELAX_FS: '1' } });
    session = coldSession;
    const coldEpoch = Number((await session.status()).epoch);
    await boot(savedCard);
    p = canopyPanel(session, plan, await instrumentSymbols(session, plan));
    await waitInstrumentReady(session, p.cf);
    await expectRuntimeUi(session, plan, artifacts, { afterEpoch: coldEpoch, emulatedMs: 180_000 });
    expect((await liveProtocol(session).modules()).map((m) => m.name)).toContain('digikit/canopy');
    await p.chooseCanopy(3);
    const fresh = await p.sound(3);
    log.coldFresh = fresh;
    expect(fresh, 'a new CANOPY Sound starts from other settings').not.toEqual(c);
    await p.driveLoad(3, 'cold-drive-load-t3');
    await expect
      .poll(() => p.sound(3), { timeout: 30_000, message: '+Drive Sound after a power cycle' })
      .toEqual(c);
    await expect.poll(() => bias(3), { timeout: 30_000, message: 'fold offsets survive a cold +Drive recall' }).toBe(savedBias);
    await pollEmulated(session, () => nativeDest(3, 0), (raw) => raw === position, {
      emulatedMs: 4000,
      message: 'the cold Sound restores the wavetable destination ID',
    });
    expect(await nativeDest(3, 1), 'the cold Sound also restores its independent fold route').toBe(bias2);
    log.afterColdDriveLoad = await p.persistence();
    await session.expectNoFault('CANOPY +Drive load after power cycle');
  });
});
