import fs from 'node:fs';
import path from 'node:path';
import { repoRoot } from '@digi/test-support';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { rpc } from '@digi/regression/runtime/guest-access.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { readFloatWav } from '@digi/regression/runtime/pcm-files.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { withSession } from '@digi/regression/session-handle.ts';
import { expect, test } from 'vitest';
import { record, type Settings } from './record.ts';

// core/rattle in the emulated DTII (docs/plans/rattle-track-fx.md step 2): records staged in _rt_stage the way the control link
// will write them reach track 1 at PRE and at POST, and a cleared record returns the track to its dry sound. Track 1 of the live
// card is a 220 Hz sine, so the breakup shows as harmonics; levels are RMS over separate notes (about 0.2 % apart when equal).

const RATE = 48_000;
/** The port's dsp.l1 region (ports/dt2-1.17.toml): L1 block 2 below its cache. */
const L1 = [0x300000, 0x31c000] as const;
const hex8 = (value: number) => (value >>> 0).toString(16).padStart(8, '0');
const rms = (pcm: Float32Array) => {
  let sum = 0;
  for (let i = 0; i < pcm.length; i += 2) sum += pcm[i]! * pcm[i]!;
  return Math.sqrt(sum / (pcm.length / 2));
};
/** The level of one frequency in the left channel (Hann window over the whole capture). */
const tone = (pcm: Float32Array, frequency: number) => {
  const n = pcm.length / 2;
  let re = 0;
  let im = 0;
  for (let i = 0; i < n; i++) {
    const x = pcm[2 * i]! * (1 - Math.cos((2 * Math.PI * i) / (n - 1))) * 0.5;
    re += x * Math.cos((2 * Math.PI * frequency * i) / RATE);
    im += x * Math.sin((2 * Math.PI * frequency * i) / RATE);
  }
  return Math.hypot(re, im) / n;
};

describeOn('dt2', 'core/rattle', () => {
  const handle = withSession({ ...liveOptions('dt2', { fresh: true }), dsp: 'sharc', restart: false });
  test('a staged record breaks up track 1 at PRE and at POST, and a cleared one returns it to dry', { timeout: 900_000 }, async () => {
    const { session } = handle;
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['core/rattle', 'core/health'], // core/health brings the runtime (DKRT_BOOT)
    });
    await session.client.firmwareLoad({
      syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto',
      force: true, auto_no: true, card: session.cardPath,
    });
    await session.client.call('run.mode', { mode: 'free' });
    await expectRuntimeUi(session, image.plan, session.runDir);
    const { edge, tap } = acknowledgedPanel(session);
    await tap('NO');
    await edge('TRK', true);
    try {
      await tap('TRIG 1');
    } finally {
      await edge('TRK', false);
    }
    // The kernel's data object is in the port's dsp.l1 region (L1 block 2 below its cache, finding 383): the boot stream loaded
    // it (no byte unknown, all zero), and left the rest of the region unwritten. A pattern every 256 bytes over the rest must
    // survive the whole test.
    const rec = planSymbol(image.plan, '_rt_rec');
    const l1End = planSymbol(image.plan, '_rt_sv_rs') + 128;
    expect([rec, l1End - rec], "the kernel's data opens dsp.l1").toEqual([L1[0], 4 * 1140]);
    const unknown = async (a: number, b: number) => {
      let n = 0;
      for (; a < b; a += 0x8000) n += ((await rpc(session, 'dsp.peek', { addr: a, len: Math.min(0x8000, b - a) })) as { unknown: number }).unknown;
      return n;
    };
    const l1Boot = {
      unknown: await unknown(rec, l1End),
      nonzero: (await dspWords(session, rec, 1140)).filter((w) => w !== 0).length,
      restUnknown: await unknown(l1End, L1[1]),
      restBytes: L1[1] - l1End,
    };
    const pattern = Array.from({ length: Math.floor((L1[1] - l1End - 256) / 256) }, (_, i) => l1End + 256 * (i + 1));
    const mark = (a: number) => (0x5a000000 | (a & 0xffffff)) >>> 0;
    await rpc(session, 'dsp.patch', { text: `BASE ${'0'.repeat(64)}\n${pattern.map((a) => `DM ${a.toString(16)} ${hex8(mark(a))}`).join('\n')}\n` });
    const stage = planSymbol(image.plan, '_rt_stage');
    // The kernel publishes after a chunk of the link (_rt_ready); a write past the link marks one: its last signature to -1.
    const sig = planSymbol(image.plan, '_rt_sig');
    let sequence = 1;
    const send = async (s: Settings) => {
      const words = record(0, s, sequence++);
      await session.client.call('run.mode', { mode: 'paused' });
      try {
        const old = await dspWords(session, stage, 16);
        const lines = words.map((w, i) => `DM ${(stage + 4 * i).toString(16)} ${hex8(w)} was ${hex8(old[i]!)}`);
        lines.push(`DM ${sig.toString(16)} ffffffff`);
        await rpc(session, 'dsp.patch', { text: `BASE ${'0'.repeat(64)}\n${lines.join('\n')}\n` });
      } finally {
        await session.client.call('run.mode', { mode: 'free' });
      }
      await waitEmulated(session, 30); // published at the next block, the mix ramps in 10 ms
    };
    const render = async (label: string) => {
      await waitEmulated(session, 1300);
      const file = path.join(session.runDir, `rattle-${label}.wav`);
      await edge('TRIG 1', true);
      try {
        await waitEmulated(session, 50);
        await session.client.call('pcm.tap', { action: 'capture', path: file });
        try {
          await waitEmulated(session, 200);
        } finally {
          await session.client.call('pcm.tap', { action: 'capture_stop' });
        }
      } finally {
        await edge('TRIG 1', false);
      }
      const pcm = readFloatWav(file);
      return { level: rms(pcm), third: tone(pcm, 660) / tone(pcm, 220), finite: pcm.every(Number.isFinite) };
    };
    const calls = async () => (await dspWords(session, planSymbol(image.plan, '_rt_calls'), 1))[0]!;
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(repoRoot(), 'out', 'rattle-device.json'), `${JSON.stringify(report, null, 2)}\n`);

    const before = await calls();
    const dry = await render('dry');
    report.dry = dry;
    expect(dry.level, 'track 1 is audible').toBeGreaterThan(0.005);
    expect((await calls()) - before, 'both sites run every block').toBeGreaterThan(1000);
    await send({ route: 0, drive: 12, sag: 1 });
    const pre = await render('pre');
    await send({ route: 1, drive: 12, sag: 1 });
    await waitEmulated(session, 50); // through dry to the new route
    const post = await render('post');
    await send({ route: 1, drive: 12, version: 0 });
    const back = await render('back');
    const l1After = {
      changed: (await Promise.all(pattern.map(async (a) => ((await dspWords(session, a, 1))[0] === mark(a) ? null : a.toString(16))))).filter(Boolean),
      record: await dspWords(session, rec, 9),
      unknownBetween: (await unknown(l1End, L1[1])) - (L1[1] - l1End - 4 * pattern.length),
    };
    Object.assign(report, { pre, post, back, l1Boot, l1After });
    save();
    expect(l1Boot, 'the boot stream loaded the object with zeros and nothing else of the region').toEqual({
      unknown: 0,
      nonzero: 0,
      restUnknown: l1Boot.restBytes,
      restBytes: l1Boot.restBytes,
    });
    expect(l1After.changed, 'the pattern over the rest of the region').toEqual([]);
    expect(l1After.unknownBetween, 'and nothing else of it was written').toBe(0);
    expect(l1After.record.slice(1, 9), 'the last record, published in L1').toEqual(record(0, { route: 1, drive: 12, version: 0 }, sequence - 1).slice(1, 9));
    for (const driven of [pre, post]) {
      expect(driven.finite).toBe(true);
      expect(driven.third, 'the breakup adds a third harmonic').toBeGreaterThan(10 * dry.third);
    }
    expect(Math.abs(back.level / dry.level - 1), 'a cleared record returns the dry level').toBeLessThan(0.01);
    expect(back.third, 'and the dry spectrum').toBeLessThan(2 * dry.third + 1e-4);
  });
});
