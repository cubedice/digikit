/**
 * The kernel's targets written straight into its record (src/dsp/rattle.s `_rt_rec`, in L1) as its cook writes them, and taken by the
 * next block as a step: the device tests that measure the kernel at the insert sites (finding 381, 383) with arbitrary records, without
 * the frame update of step 4e (rattle-follow.device.test.ts tests that path). The ColdFire's refresh of the track sends what it sent
 * before, which the receiver takes as a repeat, so the written record stays until the track's values change.
 */
import type { Session } from "@digi/test-support/device";
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { rpc } from '@digi/regression/runtime/guest-access.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { record, type Settings } from './record.ts';

const hex8 = (value: number) => (value >>> 0).toString(16).padStart(8, '0');

export function recordWriter(session: Session, plan: Parameters<typeof planSymbol>[0]) {
  const rec = planSymbol(plan, '_rt_rec');
  const state = planSymbol(plan, '_rt_state');
  const busy = planSymbol(plan, '_rt_busy');
  /** Several tracks' records in one patch, with the sequencer's clock paused (`motion`: step or glide). */
  return async (tracks: [number, Settings][], motion: 'step' | 'glide' = 'step') => {
    await session.client.call('run.mode', { mode: 'paused' });
    try {
      const lines: string[] = [];
      for (const [track, s] of tracks) {
        const words = record(track, s).slice(0, 10);
        words[0] = ((s.version ?? 1) << 24) >>> 0;
        const at = rec + 64 * track;
        const old = await dspWords(session, at, 10);
        words.forEach((w, i) => lines.push(`DM ${(at + 4 * i).toString(16)} ${hex8(w)} was ${hex8(old[i]!)}`));
        lines.push(`DM ${(state + 128 * track + 120).toString(16)} ${hex8(motion === 'step' ? 1 : 2)}`);
      }
      lines.push(`DM ${busy.toString(16)} 00000001`);
      await rpc(session, 'dsp.patch', { text: `BASE ${'0'.repeat(64)}\n${lines.join('\n')}\n` });
    } finally {
      await session.client.call('run.mode', { mode: 'free' });
    }
  };
}
