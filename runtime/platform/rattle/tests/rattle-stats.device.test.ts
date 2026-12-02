import fs from 'node:fs';
import path from 'node:path';
import { repoRoot } from '@digi/test-support';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { rpc } from '@digi/regression/runtime/guest-access.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { withSession } from '@digi/regression/session-handle.ts';
import { expect, test } from 'vitest';
import { record } from './record.ts';

// core/rattle's own counters in core/dsp-link's stats window (finding 383) and its silent path, in the emulated DTII with the
// SHARC core. All 16 tracks are engaged at PRE (BOX, the cooked DRIVE 64), and stats are switched on by writing core/dsp-link's
// control word 0 (`_dl_stctl`), as the runtime does through window 3 for the debug module's PROFILE_DSP start; the window's
// rows 12-15 are read directly (without the runtime's window 3 write, core/dsp-link does not fold the blocks or send pages).
// Row 12: the PRE calls; 13: the POST calls; 14: tracks on the silent path; 15: tracks on the full path. The emulator's
// cycle counter counts instructions. Writes out/rattle-stats-device.json.

const hex8 = (v: number) => (v >>> 0).toString(16).padStart(8, '0');
const ROWS = [12, 13, 14, 15];

describeOn('dt2', 'core/rattle stats', () => {
  const handle = withSession({ ...liveOptions('dt2', { fresh: true }), dsp: 'sharc', restart: false });
  test('the stats rows count RATTLE\'s calls, their cycles and its silent and full tracks while stats are on', { timeout: 900_000 }, async () => {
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
    const stage = planSymbol(image.plan, '_rt_stage');
    // The kernel publishes after a chunk of the link (_rt_ready); a write past the link marks one: its last signature to -1.
    const sig = planSymbol(image.plan, '_rt_sig');
    const stctl = planSymbol(image.plan, '_dl_stctl');
    const stats = planSymbol(image.plan, '_dk_stats');
    const patch = async (writes: [number, number][]) => {
      await session.client.call('run.mode', { mode: 'paused' });
      try {
        // no `was` guard: the window is .PKBSS, unknown memory until core/dsp-link first clears it (a window 3 write)
        const lines = writes.map(([address, value]) => `DM ${address.toString(16)} ${hex8(value)}`);
        await rpc(session, 'dsp.patch', { text: `BASE ${'0'.repeat(64)}\n${lines.join('\n')}\n` });
      } finally {
        await session.client.call('run.mode', { mode: 'free' });
      }
    };
    const rows = async () => {
      await session.client.call('run.mode', { mode: 'paused' });
      try {
        const words = await dspWords(session, stats + 16 + 24 * ROWS[0]!, 24);
        const calls = await dspWords(session, planSymbol(image.plan, '_rt_calls'), 1);
        const row = (r: number) => words.slice(6 * r, 6 * r + 6).map((w) => w!);
        return { pre: row(0), post: row(1), silent: row(2), full: row(3), rattleCalls: calls[0]! };
      } finally {
        await session.client.call('run.mode', { mode: 'free' });
      }
    };
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(repoRoot(), 'out', 'rattle-stats-device.json'), `${JSON.stringify(report, null, 2)}\n`);

    // every track engaged at PRE with the cooked DRIVE 64 values (BOX, SAG 20, k 0.403); the rows from 0, stats off
    const writes: [number, number][] = [];
    for (let t = 0; t < 16; t++) {
      record(t, { route: 0, cab: 1, mix: 1, drive: 9.64, sag: 1.26, pre: 0.403 }, 1).forEach((w, i) => writes.push([stage + 4 * (16 * t + i), w]));
    }
    for (let i = 0; i < 24; i++) writes.push([stats + 16 + 24 * ROWS[0]! + 4 * i, 0]);
    writes.push([sig, 0xffffffff]);
    await patch(writes);
    await waitEmulated(session, 300);
    const off = await rows();
    report.off = off;
    expect(off.pre[0], 'stats off: no calls counted').toBe(0);

    // stats on; nothing plays: every track is on the silent path
    await patch([[stctl, 1]]);
    const startCalls = (await rows()).rattleCalls;
    await waitEmulated(session, 500);
    const idle = await rows();
    report.idle = idle;
    // track 1 plays (its 220 Hz sine): one track on the full path while the note sounds
    await edge('TRIG 1', true);
    try {
      await waitEmulated(session, 300);
    } finally {
      await edge('TRIG 1', false);
    }
    const playing = await rows();
    report.playing = playing;
    // stats off: the rows stay
    await patch([[stctl, 0]]);
    const after = await rows();
    await waitEmulated(session, 200);
    const later = await rows();
    report.after = after;
    report.later = later;
    const preCalls = idle.pre[0]!;
    report.summary = {
      preCalls,
      preInstructionsPerCall: idle.pre[1]! / preCalls,
      silentTracksPerPreCall: idle.silent[0]! / preCalls,
      fullTracksWhilePlaying: playing.full[0]! - idle.full[0]!,
      blocksWhilePlaying: playing.pre[0]! - idle.pre[0]!,
    };
    save();

    const counted = (idle.rattleCalls - startCalls) / 2; // PRE and POST calls, one each a block
    expect(Math.abs(preCalls - counted), 'a PRE call counted each block (a few blocks run between the patch and the reads)').toBeLessThanOrEqual(5);
    expect(idle.post[0], 'and a POST call').toBe(preCalls);
    expect(idle.pre[1], 'with cycles').toBeGreaterThan(0);
    expect(idle.pre[3], 'and the largest call').toBeGreaterThan(0);
    expect(idle.silent[0], 'nothing plays: 16 silent tracks a PRE call').toBe(16 * preCalls);
    expect(idle.full[0], 'and none on the full path').toBe(0);
    const blocks = playing.pre[0]! - idle.pre[0]!;
    expect(playing.full[0], 'while track 1 plays, its blocks take the full path').toBeGreaterThan(0.5 * blocks);
    expect(playing.silent[0]! - idle.silent[0]! + playing.full[0]! - idle.full[0]!, 'every engaged track counted once a block').toBe(16 * blocks);
    expect(later.pre, 'off again: the rows stay').toEqual(after.pre);
    expect(later.silent).toEqual(after.silent);
  });
});
