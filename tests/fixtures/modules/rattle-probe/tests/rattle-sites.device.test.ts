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
import { withSession } from '@digi/regression/device/session-handle.ts';
import { expect, test } from 'vitest';

// The RATTLE insert sites (docs/plans/rattle-track-fx.md, step 1a) through test/rattle-probe, which turns each sample of voice block v
// into x * gain[v] + bias[v] after the chain driver's pre-filter overdrive scan (PRE, DT2 1.17 PC 0x1c6bab) and after its post-filter
// overdrive scan (POST, 0x1c6ee8). Track 1 of the live card plays a mono sample: both of its voice blocks (0 and 1) carry it and are mixed
// into both output channels. Captures are separate notes, so levels are compared as RMS ratios (about 0.2 % apart for equal settings).
// - With the overdrive at its maximum, four times both blocks gives four times the output when every stage after the site is linear, and
//   saturates when the overdrive runs after the site: PRE must scale for one OD.RT setting only, POST for both.
// - With the filter a highpass, a bias at PRE is filtered out and a bias at POST reaches the output.

const ON = 0;
const CALLS = 4;
const LENGTH = 8;
const GAINS = 16;
const SEEN = 144;
const BIASES = 272;
const WORDS = 100;
const BLOCK_SECONDS = 32 / 48_000;
const NOISE = 0.01; // the RMS ratio of two notes with equal settings stays within 0.2 %

const floatWord = (value: number) => new Uint32Array(new Float32Array([value]).buffer)[0]!;
const hex8 = (value: number) => (value >>> 0).toString(16).padStart(8, '0');
const rms = (pcm: Float32Array, channel: 0 | 1) => {
  let sum = 0;
  for (let i = channel; i < pcm.length; i += 2) sum += pcm[i]! * pcm[i]!;
  return Math.sqrt(sum / (pcm.length / 2));
};
const mean = (pcm: Float32Array, channel: 0 | 1) => {
  let sum = 0;
  for (let i = channel; i < pcm.length; i += 2) sum += pcm[i]!;
  return sum / (pcm.length / 2);
};

type Site = 'pre' | 'post';
interface Setting {
  gains?: Record<number, number>;
  biases?: Record<number, number>;
}

describeOn('dt2', 'RATTLE insert sites', () => {
  const handle = withSession({ ...liveOptions('dt2', { fresh: true }), dsp: 'sharc', restart: false });
  test('PRE and POST see every voice block once a block; PRE is between the overdrive scans and before the filter, POST after both', { timeout: 1_200_000 }, async () => {
    const { session } = handle;
    const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT'], {
      modules: ['test/rattle-probe', 'core/health'], // core/health brings the runtime (DKRT_BOOT)
    });
    await session.client.firmwareLoad({
      syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto',
      force: true, auto_no: true, card: session.cardPath,
    });
    await session.client.call('run.mode', { mode: 'free' });
    await expectRuntimeUi(session, image.plan, session.runDir);
    const { edge, tap, turn } = acknowledgedPanel(session);
    await tap('NO'); // the stock FILE SYSTEM OK acknowledgement
    await edge('TRK', true);
    try {
      await tap('TRIG 1');
    } finally {
      await edge('TRK', false);
    }

    const sites: Record<Site, number> = { pre: planSymbol(image.plan, '_rp_pre_ctl'), post: planSymbol(image.plan, '_rp_post_ctl') };
    const paused = async <T>(work: () => Promise<T>) => {
      await session.client.call('run.mode', { mode: 'paused' });
      try {
        return await work();
      } finally {
        await session.client.call('run.mode', { mode: 'free' });
      }
    };
    const control = async (site: Site) => {
      const words = await dspWords(session, sites[site], WORDS);
      return { calls: words[CALLS / 4]!, length: words[LENGTH / 4]!, seen: words.slice(SEEN / 4, SEEN / 4 + 32) };
    };
    /** Both sites at once: a site given a setting is on with it (gain 1 and bias 0 where it names none), the other is off. */
    const set = (settings: Partial<Record<Site, Setting>>) =>
      paused(async () => {
        const lines: string[] = [];
        for (const site of ['pre', 'post'] as const) {
          const base = sites[site];
          const old = await dspWords(session, base, WORDS);
          const write = (offset: number, value: number) => {
            if (old[offset / 4] !== value) lines.push(`DM ${(base + offset).toString(16)} ${hex8(value)} was ${hex8(old[offset / 4]!)}`);
          };
          const setting = settings[site];
          write(ON, setting ? 1 : 0);
          for (let voice = 0; voice < 32; voice++) {
            write(GAINS + 4 * voice, floatWord(setting?.gains?.[voice] ?? 1));
            write(BIASES + 4 * voice, floatWord(setting?.biases?.[voice] ?? 0));
          }
        }
        if (lines.length) await rpc(session, 'dsp.patch', { text: `BASE ${'0'.repeat(64)}\n${lines.join('\n')}\n` });
      });
    const render = async (label: string) => {
      await waitEmulated(session, 1300); // the sample of the last note (one second) has ended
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
      return readFloatWav(file);
    };
    const sweep = async (encoder: number, direction: 1 | -1) => {
      for (let i = 0; i < 6; i++) await turn(encoder, 28 * direction);
    };
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(repoRoot(), 'out', 'rattle-sites.json'), `${JSON.stringify(report, null, 2)}\n`);

    // Both sites run once a block, see a block length of 32 and the same 32 distinct voice blocks.
    await set({ pre: {}, post: {} });
    const before = await paused(async () => ({ pre: await control('pre'), post: await control('post') }));
    await waitEmulated(session, 500);
    const after = await paused(async () => ({ pre: await control('pre'), post: await control('post') }));
    const calls = { pre: after.pre.calls - before.pre.calls, post: after.post.calls - before.post.calls, expected: 0.5 / BLOCK_SECONDS };
    report.calls = calls;
    report.blocks = after.pre.seen.map((word) => hex8(word));
    save();
    expect(Math.abs(calls.pre - calls.post), 'PRE and POST run as often').toBeLessThanOrEqual(1);
    expect(calls.pre, 'once a block').toBeGreaterThan(0.95 * calls.expected);
    expect(calls.pre, 'once a block').toBeLessThan(1.5 * calls.expected);
    expect(after.pre.length, 'block length at PRE').toBe(32);
    expect(after.post.length, 'block length at POST').toBe(32);
    expect(new Set(after.pre.seen).size, 'PRE sees 32 distinct voice blocks').toBe(32);
    expect(after.post.seen, 'POST sees the same voice blocks as PRE').toEqual(after.pre.seen);

    // Track 1 is voice blocks 0 and 1, each half of its output; the other 30 blocks do not reach it.
    await set({ post: {} });
    const unit = await render('unit');
    const reference = rms(unit, 0);
    expect(reference, 'track 1 is audible').toBeGreaterThan(0.005);
    expect(rms(unit, 1), 'the mono sample is centred').toBeCloseTo(reference, 6);
    const lanes: Record<number, number> = {};
    for (const voice of [0, 1, 2, 31]) {
      await set({ post: { gains: { [voice]: 0.5 } } });
      lanes[voice] = rms(await render(`post-v${voice}`), 0) / reference;
    }
    report.lanes = { reference, ratios: lanes };
    save();
    expect(Math.abs(lanes[0]! - 0.75), 'block 0 is half of track 1').toBeLessThan(NOISE);
    expect(Math.abs(lanes[1]! - 0.75), 'block 1 is the other half').toBeLessThan(NOISE);
    expect(Math.abs(lanes[2]! - 1), 'block 2 is not track 1').toBeLessThan(NOISE);
    expect(Math.abs(lanes[31]! - 1), 'block 31 is not track 1').toBeLessThan(NOISE);

    // The overdrive: at its maximum, four times both blocks gives four times the output when the overdrive runs before the site and
    // saturates when it runs after it. PRE scales for one OD.RT setting only, POST for both.
    await tap('FX');
    await sweep(2, 1); // FX B OVERDRIVE to its maximum
    const LOUD = 4;
    const loud = { 0: LOUD, 1: LOUD };
    const routes: Record<string, { level: number; pre: number; post: number }> = {};
    for (const [route, direction] of [['first', -1], ['last', 1]] as const) {
      await sweep(8, direction); // FX H OD.RT to one end
      await set({ post: {} });
      const level = rms(await render(`od-${route}`), 0);
      await set({ pre: { gains: loud } });
      const pre = rms(await render(`od-${route}-pre`), 0) / level;
      await set({ post: { gains: loud } });
      const post = rms(await render(`od-${route}-post`), 0) / level;
      routes[route] = { level, pre, post };
      report.overdrive = routes;
      save();
    }
    await sweep(2, -1); // FX B OVERDRIVE back to 0
    // Where the sweep ends depends on the stock encoder's acceleration (finding 380), so the drive differs from run to run, and at the
    // loudest drives four times both blocks reaches a limit after the sites (POST 3.95). The sites are proven by ratios that hold at any
    // drive: POST scales alike for both OD.RT settings, and PRE scales as POST for one setting and saturates for the other.
    const same = (a: number, b: number) => Math.abs(a / b - 1) < NOISE;
    const pair = [routes.first!, routes.last!];
    expect(same(pair[0]!.post, pair[1]!.post), 'POST is after both overdrive scans').toBe(true);
    expect(pair[0]!.post / LOUD, 'what follows POST passes the louder blocks nearly unbent').toBeGreaterThan(0.95);
    expect(pair.filter((route) => same(route.pre, route.post)).length, 'PRE is after the overdrive for one OD.RT setting').toBe(1);
    const bent = pair.find((route) => !same(route.pre, route.post))!;
    expect(bent.pre / bent.post, 'the overdrive after PRE saturates the louder blocks').toBeLessThan(0.8);

    // The filter: as a highpass at its highest cutoff it removes a bias added at PRE; a bias added at POST reaches the output.
    await tap('FLTR');
    await sweep(5, 1); // FLTR E FREQ to its maximum
    await sweep(7, 1); // FLTR G TYPE from lowpass to highpass
    const bias = { 0: 0.25, 1: 0.25 };
    await set({ post: {} });
    const dc = { none: mean(await render('hp'), 0), pre: 0, post: 0 };
    await set({ pre: { biases: bias } });
    dc.pre = mean(await render('hp-pre'), 0);
    await set({ post: { biases: bias } });
    dc.post = mean(await render('hp-post'), 0);
    report.filter = dc;
    save();
    expect(Math.abs(dc.post - dc.none), 'a bias at POST reaches the output').toBeGreaterThan(0.01);
    expect(Math.abs(dc.pre - dc.none), 'the highpass removes a bias at PRE').toBeLessThan(0.05 * Math.abs(dc.post - dc.none));
    await set({});
  });
});
