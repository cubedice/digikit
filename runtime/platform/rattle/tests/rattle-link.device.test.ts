import fs from 'node:fs';
import path from 'node:path';
import { repoRoot } from '@digi/test-support';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { memory } from '@digi/regression/runtime/memory.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { readFloatWav } from '@digi/regression/runtime/pcm-files.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { withSession } from '@digi/regression/session-handle.ts';
import { expect, test } from 'vitest';
import { driveCurve, w2f } from './record.ts';

// core/rattle's control link in the emulated DTII (docs/plans/rattle-track-fx.md step 2, finding 382): settings written into the
// ColdFire's rattle_settings, with the track's change count moved, are cooked by the image tick, sent through core/dsp-link's window 5
// into `_rt_stage` and published by the DSP. Track 1 of the live card is a 220 Hz sine; levels are RMS over separate notes.

const RATE = 48_000;
const rms = (pcm: Float32Array) => {
  let sum = 0;
  for (let i = 0; i < pcm.length; i += 2) sum += pcm[i]! * pcm[i]!;
  return Math.sqrt(sum / (pcm.length / 2));
};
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
const hex = (bytes: number[]) => Buffer.from(bytes.map((b) => b & 255)).toString('hex');

interface View {
  drive: number;
  tone: number;
  sag: number;
  cab: number;
  out: number;
  rout: number;
  rat: number;
  on: boolean;
}

describeOn('dt2', 'core/rattle control link', () => {
  const handle = withSession({ ...liveOptions('dt2', { fresh: true }), dsp: 'sharc', restart: false });
  test('settings reach the DSP through window 5, break up track 1 near its dry level, and RAT 0 is dry', { timeout: 900_000 }, async () => {
    const { session } = handle;
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['core/rattle', 'core/health'], // core/health brings the runtime (DKRT_BOOT); core/rattle requires core/dsp-link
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
    const mem = memory(session);
    const settings = planSymbol(image.plan, 'rattle_settings');
    const gen = planSymbol(image.plan, 'rattle_gen');
    const stats = planSymbol(image.plan, 'rattle_stats');
    const rec = planSymbol(image.plan, '_rt_rec');
    const stage = planSymbol(image.plan, '_rt_stage');
    const set = async (v: View) => {
      // RattleSettings (src/cf/rattle.h): drive, tone, sag, cab, out, rout, rat, flags, pattern, 3 pad bytes; then the change count
      const bytes = [v.drive, v.tone, v.sag, v.cab, v.out, v.rout, v.rat, v.on ? 1 : 0, 0, 0, 0, 0];
      await session.client.call('mem.cf.write', { addr: settings, hex: hex(bytes) });
      const count = ((await mem.cf(gen)) + 1) >>> 0;
      await session.client.call('mem.cf.write', { addr: gen, hex: count.toString(16).padStart(8, '0') });
      await waitEmulated(session, 100); // a UI pass, a transfer of a few blocks, the publish, the 10 ms ramp
    };
    const render = async (label: string) => {
      await waitEmulated(session, 1300);
      const file = path.join(session.runDir, `rattle-link-${label}.wav`);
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
    const counters = async () => {
      const [cooked, sent, confirmed, again, refused, busy] = await mem.words(stats, 6);
      return { cooked, sent, confirmed, again, refused, busy };
    };
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(repoRoot(), 'out', 'rattle-link.json'), `${JSON.stringify(report, null, 2)}\n`);

    const dry = await render('dry');
    report.dry = dry;
    expect(dry.level, 'track 1 is audible').toBeGreaterThan(0.005);

    // the initial values of the view with RAT at full: the record the DSP published is the cooked one
    const initial: View = { drive: 40, tone: 64, sag: 20, cab: 1, out: 0, rout: 0, rat: 127, on: true };
    await set(initial);
    const staged = await dspWords(session, stage, 16);
    const published = await dspWords(session, rec, 10); // the publish copies words 0 to 9 (src/dsp/rattle.s)
    report.staged = staged.map((w) => w!.toString(16));
    report.afterFirst = await counters();
    expect(staged[15], 'the tail of the staged record').toBe(staged[0]);
    expect(published, 'the published record is the staged one').toEqual(staged.slice(0, 10));
    expect(published[0], 'version 1, sequence 1').toBe((1 << 24) | 1);
    expect(published[1], 'PRE, BOX').toBe(2);
    expect(w2f(published[2]!), 'RAT 127 is full mix').toBeCloseTo(1, 6);
    expect(Math.abs(w2f(published[3]!) / driveCurve(40).drive - 1), 'DRIVE 40').toBeLessThan(3e-4);
    expect(Math.abs(w2f(published[9]!) / driveCurve(40).pre - 1), 'its pre-emphasis').toBeLessThan(3e-4);
    expect(published[8], 'pattern 0, track 0').toBe(0);
    const wet = await render('wet');
    report.wet = wet;
    report.wetDb = 20 * Math.log10(wet.level / dry.level);

    // RAT 0: the blend is dry again (the kernel's mix ramps to 0 and the track skips its sample loop)
    await set({ ...initial, rat: 0 });
    const bypass = await render('bypass');
    report.bypass = bypass;

    // cleared: version 0
    await set({ ...initial, on: false });
    const cleared = await dspWords(session, rec, 10);
    report.cleared = cleared.map((w) => w!.toString(16));
    report.counters = await counters();
    save();

    expect(wet.finite).toBe(true);
    expect(wet.third, 'the breakup adds a third harmonic').toBeGreaterThan(10 * dry.third);
    // the makeup is set for a block level of 0.25; this quiet sine comes out louder than dry, but within 10 dB (without it: +22 dB)
    expect(Math.abs(report.wetDb as number), 'the makeup keeps the wet level near the dry level').toBeLessThan(10);
    expect(Math.abs(bypass.level / dry.level - 1), 'RAT 0 is the dry level').toBeLessThan(0.01);
    expect(bypass.third, 'and the dry spectrum').toBeLessThan(2 * dry.third + 1e-4);
    expect(cleared[0], 'a cleared record is version 0, sequence 3').toBe(3);
    const c = report.counters as Awaited<ReturnType<typeof counters>>;
    expect(c.cooked).toBe(3);
    expect(c.confirmed, 'every transfer was confirmed').toBe(c.sent);
    expect(c.refused).toBe(0);
  });
});
