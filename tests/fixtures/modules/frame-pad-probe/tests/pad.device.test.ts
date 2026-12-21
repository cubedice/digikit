import fs from 'node:fs';
import path from 'node:path';
import { repoRoot } from '@digi/test-support';
import type { Session } from '@digi/test-support/device/session';
import { afterAll, beforeAll, expect, test, vi } from 'vitest';
import { seedModules } from '@digi/regression/runtime/card-seed.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { instrumentSymbols } from '@digi/regression/runtime/instrument-symbols.ts';
import { waitInstrumentReady } from '@digi/regression/runtime/instrument-ready.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { memory } from '@digi/regression/runtime/memory.ts';
import { moduleArtifact } from '@digi/regression/runtime/module-artifact.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { comparePcmAligned } from '@digi/regression/runtime/pcm-compare.ts';
import { readFloatWav } from '@digi/regression/runtime/pcm-files.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { liveProtocol } from '@digi/regression/runtime/protocol.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';

// Finding 388: the pad halfword before core/dsp-link's frame tail (frame entry 0x401, ring byte 0x802) is free. The probe writes a
// value there on every block (a constant, then another value every block) while the pattern plays trigs on stock tracks, and the
// PCM, the tracks' parameter mirrors and the TX frame's data are compared with runs that leave the pad as the stock does (the
// run-to-run floor first). The DSP's copy of the frame (render_frame's working copy, word 0x2560dc) shows that the value arrives.
// The second describe does the same with a CANOPY track, whose glide frame runs in the chunk area beside it. Results: out/frame-pad/.

const MIRROR = 0x80003362; // the tracks' raw parameter mirrors, 0x8e bytes each (finding 384)
const TX = 0x80005348; // the TX frame's data, 0x802 bytes
const WORK = 0x2560dc; // render_frame's working copy of the frame + 0x800: stock halfword 0x400 and the pad
const LANDING = [0x264220 + 0x800, 0x265220 + 0x800]; // the receive DMA's two buffers + 0x800 (finding 04, lane G1)
const out = path.join(repoRoot(), 'out', 'frame-pad');

function cardWith<T extends { firmware: string }>(options: T, prefix: string, fill: (dir: string) => Promise<void>) {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, prefix));
  beforeAll(async () => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await fill(seed);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith(prefix)) throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  return { ...options, cardImage: () => seededCard('dt2', options.firmware, seed) };
}

/** The panel, the probe and the comparison runs of one session. */
function rig(session: Session, sym: (name: string) => number, tag: string) {
  const { edge, tap } = acknowledgedPanel(session);
  const mem = memory(session);
  const call = <T = unknown>(method: string, params: Record<string, unknown> = {}) => session.client.call<T>(method, params);
  const poke = (name: string, value: number) => call('mem.cf.poke', { addr: sym(name), value: value >>> 0 });
  const hold = async (modifier: string, key: string) => {
    await edge(modifier, true);
    try {
      await waitEmulated(session, 100);
      await tap(key);
    } finally {
      await edge(modifier, false);
    }
    await waitEmulated(session, 500);
  };
  const dspBytes = async (addr: number, len: number) => {
    const r = await call<{ hex: string; unknown: number }>('dsp.peek', { addr, len });
    return r.hex;
  };
  const cfBytes = async (addr: number, len: number) => {
    const words = await mem.words((addr & ~3) >>> 0, Math.ceil(len / 4) + 1);
    const bytes = words.flatMap((w) => [w >>> 24, (w >>> 16) & 0xff, (w >>> 8) & 0xff, w & 0xff]);
    return Buffer.from(bytes.slice(addr & 3, (addr & 3) + len)).toString('hex');
  };
  /** the pattern: cleared (FUNC + PLAY), then trigs on tracks 1 to 3 (steps 1 5 9 13, 3 7 11 15, every step) */
  const pattern = async (tracks: [number, number[]][]) => {
    await hold('FUNC', 'PLAY');
    for (const [track, steps] of tracks) {
      await hold('TRK', `TRIG ${track}`);
      await tap('RECORD');
      for (const s of steps) await tap(`TRIG ${s}`);
      await tap('RECORD');
      await waitEmulated(session, 300);
    }
  };
  /** 2.3 s from PLAY with the PCM captured (a short PLAY and STOP first, as rattle-facts), then the state after STOP */
  const run = async (label: string, mode: number, during?: () => Promise<unknown>) => {
    await poke('fpp_mode', mode);
    const file = path.join(session.runDir, `frame-pad-${tag}-${label}.wav`);
    await tap('PLAY');
    await waitEmulated(session, 300);
    await tap('STOP');
    await waitEmulated(session, 2500);
    const blocks = (await mem.words(sym('fpp_blocks'), 1))[0]!;
    let seen: unknown;
    await call('pcm.tap', { action: 'capture', path: file });
    try {
      await waitEmulated(session, 50);
      await tap('PLAY');
      await waitEmulated(session, 1200);
      seen = during ? await during() : undefined;
      await waitEmulated(session, 1100);
      await tap('STOP');
      await waitEmulated(session, 300);
    } finally {
      await call('pcm.tap', { action: 'capture_stop' });
    }
    await waitEmulated(session, 1500);
    return {
      pcm: readFloatWav(file),
      written: (await mem.words(sym('fpp_blocks'), 1))[0]! - blocks,
      last: (await mem.words(sym('fpp_last'), 1))[0]!,
      seen,
      mirror: await cfBytes(MIRROR, 16 * 0x8e),
      tx: await cfBytes(TX, 0x802),
    };
  };
  /** the frame's word 0x200 where the DSP has it: render_frame's working copy and the two receive buffers */
  const frameWord = async () => ({ work: await dspBytes(WORK, 4), landing: await Promise.all(LANDING.map((a) => dspBytes(a, 4))) });
  return { edge, tap, hold, mem, pattern, run, frameWord, dspBytes };
}

type Run = Awaited<ReturnType<ReturnType<typeof rig>['run']>>;

/** The runs with the pad planted against the floor between two runs without. */
function compare(base1: Run, base2: Run, planted: Record<string, Run>) {
  const floor = comparePcmAligned(base1.pcm, base2.pcm, 1);
  const result: Record<string, unknown> = {
    floor,
    floorState: { mirror: base1.mirror === base2.mirror, tx: base1.tx === base2.tx },
  };
  for (const [name, r] of Object.entries(planted))
    result[name] = {
      pcm: comparePcmAligned(base2.pcm, r.pcm, 1),
      mirror: r.mirror === base2.mirror,
      tx: r.tx === base2.tx,
      written: r.written,
      last: r.last,
      seen: r.seen,
    };
  return result;
}

/** `pcm`: the PCM must equal the baseline sample for sample (the two baselines agree); without it only recorded (CANOPY's own
 * run-to-run floor is far above zero). */
function expectFree(base1: Run, base2: Run, planted: Record<string, Run>, value: number, pcm: boolean) {
  const floor = comparePcmAligned(base1.pcm, base2.pcm, 1).max_abs_err ?? 1;
  if (pcm) expect(floor, 'two runs without the probe give the same samples').toBe(0);
  for (const [name, r] of Object.entries(planted)) {
    expect(r.written, `${name}: the probe wrote the pad on every block of the run`).toBeGreaterThan(3000);
    if (pcm) expect(comparePcmAligned(base2.pcm, r.pcm, 1).max_abs_err ?? 1, `${name}: the PCM`).toBe(0);
    expect(base1.mirror, 'the parameter mirrors of the two baselines').toBe(base2.mirror);
    expect(r.mirror, `${name}: the parameter mirrors`).toBe(base2.mirror);
    expect(base1.tx, "the TX frame's data of the two baselines").toBe(base2.tx);
    expect(r.tx, `${name}: the TX frame's data`).toBe(base2.tx);
  }
  // the constant run's value: in the receive buffers' word 0x200 (its high half), not in render_frame's working copy, whose copy ends
  // with halfword 0x400 (the bytes there: halfword 0x400, then where 0x401 would be)
  const seen = planted.constant!.seen as { work: string; landing: string[] };
  const v = value.toString(16).padStart(4, '0');
  const le = v.slice(2) + v.slice(0, 2);
  expect(seen.landing.some((hex) => hex.slice(4) === le), 'the pad arrives in the high half of the receive buffer word 0x200').toBe(true);
  expect(seen.work.slice(4), "render_frame's working copy does not take it").not.toBe(le);
}

describeOn('dt2', 'test/frame-pad-probe: the pad before the frame tail, stock tracks', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions('dt2', { fresh: true });
  const handle = withSession({ ...cardWith(options, 'frame-pad-card-', async () => undefined), dsp: 'sharc', restart: false });
  test('a value in the pad on every block changes no sample, mirror or frame byte', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'stock.json'), `${JSON.stringify(report, null, 2)}\n`);
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['test/frame-pad-probe', 'core/pattern-position', 'core/health'],
    });
    await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath });
    await session.client.call('run.mode', { mode: 'free' });
    await expectRuntimeUi(session, image.plan, session.runDir);
    const r = rig(session, (n) => planSymbol(image.plan, n), 'stock');
    try {
      await r.tap('NO'); // the stock FILE SYSTEM OK acknowledgement
      // track 1 alone (the card's sine), as rattle-facts.device.test.ts: other tracks' samples and effect tails make runs differ
      await r.pattern([[1, [1, 5, 9, 13]]]);
      const base1 = await r.run('base1', 0);
      const base2 = await r.run('base2', 0);
      const constant = await r.run('constant', 1, r.frameWord);
      const lfsr = await r.run('lfsr', 2, r.frameWord);
      report.result = compare(base1, base2, { constant, lfsr });
      save();
      expectFree(base1, base2, { constant, lfsr }, 0xa5c3, true);
      await session.expectNoFault('the frame pad, stock tracks');
    } finally {
      save();
    }
  });
});

describeOn('dt2', 'test/frame-pad-probe: the pad before the frame tail, a CANOPY track and its glide frame', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions('dt2', { fresh: true });
  const moduleFile = moduleArtifact('dt2', 'digikit/canopy');
  const handle = withSession({
    ...cardWith(options, 'frame-pad-canopy-', async (dir) => {
      await seedModules(dir, 'dt2', [{ file: moduleFile, name: 'canopy.dkm', needs: ['machines', 'instrument', 'track-keyboard'] }]);
    }),
    dsp: 'sharc',
    restart: false,
  });
  test('the same with CANOPY on track 2: the glide frame still arrives', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'canopy.json'), `${JSON.stringify(report, null, 2)}\n`);
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['test/frame-pad-probe', 'core/instrument-play', 'core/track-keyboard', 'core/health'],
    });
    await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath });
    await session.client.call('run.mode', { mode: 'free' });
    const dk = liveProtocol(session);
    await dk.select(['modules/canopy.dkm']);
    const epoch = Number((await session.status()).epoch);
    await dk.restart();
    await dk.waitForBoot();
    const sym = await instrumentSymbols(session, image.plan);
    const cf = async (name: string, index = 0) => ((await session.client.memPeek(sym(name) + 4 * index)) ?? 0) >>> 0;
    await waitInstrumentReady(session, cf);
    await expectRuntimeUi(session, image.plan, session.runDir, { afterEpoch: epoch, emulatedMs: 180_000 });
    const r = rig(session, sym, 'canopy');
    const glide = async () => {
      const hex = await r.dspBytes(planSymbol(image.plan, '_iv_portamento_values'), 4);
      return { portamentoValues: hex, frame: await r.frameWord() };
    };
    try {
      await r.tap('NO');
      // CANOPY on track 2 (canopy-panel.ts chooseCanopy): MACHINE SEL, the last entry of the list, YES twice; track 1 keeps the sine
      await r.hold('TRK', 'TRIG 2');
      await r.hold('FUNC', 'SRC');
      for (let i = 0; i < 20; i++) await r.tap('DOWN');
      await r.tap('YES');
      await r.tap('YES');
      await pollEmulated(session, () => Promise.all(Array.from({ length: 4 }, (_, i) => cf('ip_tracks', i))), (t) => t.includes(1), {
        emulatedMs: 60_000,
        message: 'CANOPY admitted on track 2',
      });
      await r.pattern([[1, [1, 5, 9, 13]], [2, [1, 3, 5, 7, 9, 11, 13, 15]]]);
      const base1 = await r.run('base1', 0, glide);
      const base2 = await r.run('base2', 0, glide);
      const constant = await r.run('constant', 1, glide);
      const lfsr = await r.run('lfsr', 2, glide);
      report.result = compare(base1, base2, { constant, lfsr });
      save();
      for (const [name, run] of Object.entries({ base2, constant, lfsr }))
        expect((run.seen as { portamentoValues: string }).portamentoValues, `${name}: the DSP took the glide frame`).not.toBe('00000000');
      expectFree(base1, base2, { constant: { ...constant, seen: (constant.seen as { frame: unknown }).frame }, lfsr }, 0xa5c3, false);
      await session.expectNoFault('the frame pad, CANOPY');
    } finally {
      save();
    }
  });
});
