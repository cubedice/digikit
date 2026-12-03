import fs from 'node:fs';
import path from 'node:path';
import { repoRoot } from '@digi/test-support';
import { afterAll, beforeAll, expect, test, vi } from 'vitest';
import { seedModules, seedServices } from '@digi/regression/runtime/card-seed.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { instrumentSymbols } from '@digi/regression/runtime/instrument-symbols.ts';
import { waitInstrumentReady } from '@digi/regression/runtime/instrument-ready.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { moduleArtifact } from '@digi/regression/runtime/module-artifact.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { liveProtocol } from '@digi/regression/runtime/protocol.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/session-handle.ts';
import { DEVICE, ENC, type Hit, out, rig, update } from './locks-rig.ts';

// RATTLE's parameter locks (docs/plans/rattle-track-fx.md step 4f, finding 389) on a CANOPY track. Results and screenshots:
// out/rattle-locks/canopy.json and canopy-*.png.
// The SHARC core runs: CANOPY's instrument is a DSP part, and its capture reads the due event of a playing pattern.

// CANOPY's packed locks (finding 347) beside RATTLE's on one CANOPY track: a held turn of CANOPY's COLOR and of RAT on step 5 take their
// own lanes; at playback CANOPY's capture takes its packed value from the due event and RATTLE its RAT from the same event; a project
// save and the pattern reload from Temp (FUNC + NO: the stock pattern loader over the saved record) bring both back.
describeOn('dt2', 'core/rattle parameter locks beside CANOPY', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions(DEVICE, { fresh: true });
  const moduleFile = moduleArtifact(DEVICE, 'digikit/canopy');
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, 'rattle-locks-canopy-'));
  beforeAll(async () => {
    const samples = liveSampleFolder(DEVICE);
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await seedModules(seed, DEVICE, [{ file: moduleFile, name: 'canopy.dkm', needs: ['machines', 'instrument', 'track-keyboard'] }]);
    await seedServices(seed, DEVICE, ['fx']);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith('rattle-locks-canopy-')) throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  const handle = withSession({ ...options, cardImage: () => seededCard(DEVICE, options.firmware, seed), dsp: 'sharc', restart: false });
  test("CANOPY's packed lock and RATTLE's on one trig: lanes, playback, save and reload", { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'canopy.json'), `${JSON.stringify(report, null, 2)}\n`);
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['core/rattle', 'core/instrument-play', 'core/track-keyboard', 'core/pattern-position', 'core/health'],
    });
    await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath });
    await session.client.call('run.mode', { mode: 'free' });
    const dk = liveProtocol(session);
    await dk.select(['modules/canopy.dkm']);
    const epoch = Number((await session.status()).epoch);
    await dk.restart();
    await dk.waitForBoot();
    const sym = await instrumentSymbols(session, image.plan);
    const cf = async (name: string, index = 0) => (((await session.client.memPeek(sym(name) + 4 * index)) ?? 0) >>> 0);
    await waitInstrumentReady(cf);
    await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
    const r = rig(session, sym, 'canopy');
    const call = <T = unknown>(method: string, params: Record<string, unknown> = {}) => session.client.call<T>(method, params);
    try {
      await r.tap('NO');
      // CANOPY on track 1 (as rattle-card's CANOPY half): MACHINE SEL, the last entry, YES twice; trigs on steps 1 and 5
      await r.selectTrack(1);
      await r.hold('FUNC', 'SRC');
      for (let i = 0; i < 20; i++) await r.tap('DOWN');
      await r.tap('YES');
      await r.tap('YES');
      const admitted = async () => Promise.all(Array.from({ length: 4 }, (_, i) => cf('ip_tracks', i)));
      await pollEmulated(session, admitted, (t) => t.includes(0), { emulatedMs: 60_000, message: 'CANOPY admitted on track 1' });
      // the trigs, then CANOPY's SRC page 0 (COLOR on encoder B, as pattern-copy.device.test.ts drives it) and the held turn in grid
      // recording
      await r.tap('RECORD');
      await r.tap('TRIG 1');
      await r.tap('TRIG 5');
      await r.tap('RECORD');
      await r.tap('SRC');
      await pollEmulated(session, () => cf('ip_src_debug', 0), (t) => t === 0, { emulatedMs: 30_000, message: "CANOPY's SRC page on track 1" });
      for (let i = 0; i < 4 && (await cf('ip_src_debug', 1)) !== 0; i++) await r.tap('SRC');
      expect(await cf('ip_src_debug', 1), "CANOPY's SRC page 0").toBe(0);
      // the indices of track 1's lanes before: CANOPY's packed lock takes a lane of an index of its own
      const indicesOf = async () => {
        const l = await r.lanesOf();
        return Array.from({ length: 71 }, (_, i) => i).filter((i) => l.lane(0, i) >= 0);
      };
      const indicesBefore = await indicesOf();
      await r.tap('RECORD');
      await r.edge('TRIG 5', true);
      try {
        await r.turn(2, 20); // COLOR
        await r.turn(2, 20);
        await waitEmulated(session, 500);
        await r.shot('color-held');
      } finally {
        await r.edge('TRIG 5', false);
      }
      await r.tap('RECORD');
      const canopyIndex = async () => (await indicesOf()).find((i) => !indicesBefore.includes(i) && ![0, 69, 70].includes(i)) ?? -1;
      await pollEmulated(session, canopyIndex, (i) => i >= 0, { emulatedMs: 10_000, message: "CANOPY's COLOR lock" });
      const colorIndex = await canopyIndex();
      await r.page(true);
      await r.tap('RECORD');
      await r.lockTo(1, [5], ENC.RAT, 'rat', 100);
      await r.tap('RECORD');
      const canopyLane = async () => {
        const l = await r.lanesOf();
        const lane = l.lane(0, colorIndex);
        return { index: colorIndex, lane, value: lane >= 0 ? l.value(lane, 4) : -1, rattle: l.locks(0, 4) };
      };
      const recorded = await canopyLane();
      report.recorded = recorded;
      save();
      expect(recorded.lane, "CANOPY's COLOR lane").toBeGreaterThanOrEqual(0);
      expect(recorded.value & 3, 'a tagged packed value').toBe(1);
      expect(recorded.rattle, "RATTLE's RAT on the same step").toEqual({ rat: 100 });

      // playback: CANOPY's capture takes a packed snapshot, RATTLE's update of track 1 carries RAT 100 as a step
      const forward = sym('dl_forward_frame');
      const last = sym('rattle_frame_last');
      const captures = await cf('ip_lock_capture_debug', 9);
      await call('pc.probe.set', { keep: 6000, probes: [{ pc: `0x${forward.toString(16)}`, label: 'send', words: [last, last + 4].map((a) => `0x${(a >>> 0).toString(16)}`) }] });
      await r.tap('PLAY');
      await waitEmulated(session, 2000);
      const probe = await call<{ probes: { label: string; hits: Hit[] }[] }>('pc.probe.report');
      await call('pc.probe.set', { probes: [] });
      await r.tap('STOP');
      const steps = (probe.probes.find((p) => p.label === 'send')?.hits ?? [])
        .map((h) => {
          const [w, p] = (h.words ?? []).map((x) => Number(x ?? 0) >>> 0);
          return update(w!, p!);
        })
        .filter((u) => u.track === 0 && u.step);
      const played = { canopyCaptures: (await cf('ip_lock_capture_debug', 9)) - captures, captureError: await cf('ip_lock_capture_error'), steps, info: await r.info() };
      report.played = played;
      save();
      expect(played.canopyCaptures, "CANOPY's capture took its packed lock").toBeGreaterThan(0);
      expect(played.captureError, 'without an error').toBe(0);
      expect(steps.some((u) => u.rat === 100), "RATTLE's RAT 100 at step 5").toBe(true);

      // a project save, both locks cleared (the page key and PLAY with step 5 held: CLEAR LOCKS), then the pattern reload from Temp
      await r.hold('FUNC', 'SETTINGS');
      await waitEmulated(session, 300);
      await r.tap('YES');
      await waitEmulated(session, 4000);
      await r.tap('RECORD');
      await r.held('TRIG 5', () => r.hold('FX', 'PLAY'));
      await r.tap('RECORD');
      const cleared = await canopyLane();
      await r.hold('FUNC', 'NO');
      await waitEmulated(session, 1500);
      const reloaded = await canopyLane();
      report.reload = { cleared, reloaded, info: await r.info() };
      save();
      expect(cleared, 'CLEAR LOCKS took both').toMatchObject({ lane: -1, rattle: {} });
      expect(reloaded.value, "the reload brought CANOPY's packed value back").toBe(recorded.value);
      expect(reloaded.rattle, "and RATTLE's RAT 100 (RTLK)").toEqual({ rat: 100 });
      await session.expectNoFault('RATTLE and CANOPY locks');
    } finally {
      save();
    }
  });
});
