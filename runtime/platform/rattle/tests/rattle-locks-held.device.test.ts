import { expect, test, vi } from 'vitest';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { lockCode } from './lock-codes.ts';
import { DEVICE, bootLocks, clear13, type Hit, lockStep5, locksCard, OVER, PATTERNS, results, rig, tone9and13, triglessStep3, TX_WORD, update } from './locks-rig.ts';

// RATTLE's parameter locks made by held turns (docs/plans/rattle-track-fx.md step 4f, finding 389), and where they play. Track 1 (the
// card's 220 Hz sine) has trigs on steps 1, 5, 9 and 13 of A01:
// - a held turn on step 5 records RAT 100 (lane 0) beside a stock OVER lock on that trig; at playback a PC probe at core/dsp-link's
//   dl_forward_frame finds RATTLE's step to RAT 100 in the frame whose OVER is the lock's, and the next trig's restore in the frame
//   whose OVER is the Sound's again;
// - a trigless lock trig on step 3 with DRIVE 100 holds until the note on step 5;
// - steps 9 and 13 held together take TONE 10 (lane 69); an encoder press with step 13 held clears its TONE.
// The SHARC core runs: the playback reads the TX frame of every DSP block, as the DSP takes it. Results: out/rattle-locks/held.json.

describeOn('dt2', 'core/rattle parameter locks: held turns and playback', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions(DEVICE, { fresh: true });
  const handle = withSession({ ...locksCard(options, 'rattle-locks-held-', ['fx', 'track-keyboard']), dsp: 'sharc', restart: false });
  test('held turns on step 5, a trigless lock, two steps held, a clear, and the frame of an OVER lock', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    const { report, save } = results('held');
    const { sym } = await bootLocks(session);
    const r = rig(session, sym, 'locks-held');
    const call = <T = unknown>(method: string, params: Record<string, unknown> = {}) => session.client.call<T>(method, params);
    try {
      await r.tap('NO');
      await r.selectTrack(1);
      const a01 = await r.pattern();
      expect(a01, 'A01').toBe(PATTERNS);

      // ---- A. trigs on steps 1, 5, 9 and 13 of track 1 (grid recording stays on for the held edits); step 5: a stock OVER lock (the
      // control) and RAT 100 by a held turn of H
      await lockStep5(r);
      await r.shot('held-rat-100');
      let lanes = await r.lanesOf();
      const step5 = { locks: lanes.locks(0, 4), lane0: lanes.lane(0, 0), overLane: lanes.lane(0, OVER), count: lanes.count(0, 4), sound: await r.kitSlot(1), info: await r.info() };
      report.held = step5;
      save();
      expect(step5.locks, 'step 5 locks RAT 100').toEqual({ rat: 100 });
      expect(step5.overLane, 'and OVER, the stock lock').toBeGreaterThanOrEqual(0);
      expect(lanes.value(step5.lane0, 4), 'lane 0 holds the code').toBe(lockCode(0, { rat: 100 }));
      expect(step5.count, "the step's lock count: OVER and RATTLE's lane").toBe(2);
      expect(step5.sound.set, "the Sound keeps its values (none)").toBe(0);
      expect(lanes.header(step5.lane0), 'the lane of index 0 on track 1').toEqual([0, 0]);

      // ---- B. a trigless lock trig on step 3 (FUNC + TRIG) with DRIVE 100 (the detail view: a click of H opens it)
      const opened = await triglessStep3(r, session);
      expect(opened, 'the detail view opened').toBeGreaterThan(0);

      // ---- C. steps 9 and 13 held together take TONE 10
      await tone9and13(r);
      lanes = await r.lanesOf();
      const both = { s9: lanes.locks(0, 8), s13: lanes.locks(0, 12) };
      // ---- D. an encoder press with step 13 held clears its TONE; step 9 keeps it
      await clear13(r);
      lanes = await r.lanesOf();
      const cleared = { s3: lanes.locks(0, 2), s9: lanes.locks(0, 8), s13: lanes.locks(0, 12), lane69: lanes.lane(0, 69) };
      await r.shot('detail-cleared');
      await r.tap('NO');
      await r.tap('RECORD');
      report.edits = { both, cleared, info: await r.info() };
      save();
      expect(both, 'both held steps').toEqual({ s9: { tone: 10 }, s13: { tone: 10 } });
      expect(cleared, 'the press cleared step 13 only').toEqual({ s3: { drive: 100 }, s9: { tone: 10 }, s13: {}, lane69: cleared.lane69 });
      expect(cleared.lane69, 'lane 69 stays for step 9').toBeGreaterThanOrEqual(0);

      // ---- playback, frame by frame: RATTLE's updates of track 1 against OVER of track 1 in the same TX frame
      const forward = sym('dl_forward_frame');
      const last = sym('rattle_frame_last');
      await call('pc.probe.set', {
        keep: 6000,
        probes: [{ pc: `0x${forward.toString(16)}`, label: 'send', words: [TX_WORD(0), last, last + 4, last + 8].map((a) => `0x${(a >>> 0).toString(16)}`) }],
      });
      await r.tap('PLAY');
      await waitEmulated(session, 2600);
      const probe = await call<{ probes: { label: string; hits: Hit[] }[] }>('pc.probe.report');
      await call('pc.probe.set', { probes: [] });
      await r.tap('STOP');
      const hits = (probe.probes.find((p) => p.label === 'send')?.hits ?? []).map((h) => {
        const [o, w, p, n] = (h.words ?? []).map((x) => Number(x ?? 0) >>> 0);
        return { over: o! & 0xffff, ...update(w!, p!), sent: n! };
      });
      const steps1 = hits.map((h, i) => ({ ...h, i })).filter((h) => h.track === 0 && h.step);
      const overFrom = hits[0]?.over;
      const iOverOn = hits.findIndex((h) => h.over !== overFrom);
      const iOverOff = iOverOn < 0 ? -1 : hits.findIndex((h, i) => i > iOverOn && h.over === overFrom);
      const frameAt = (i: number) => (i >= 0 ? hits[i] : null);
      const play = {
        frames: hits.length,
        overFrom,
        iOverOn,
        iOverOff,
        onFrame: frameAt(iOverOn),
        offFrame: frameAt(iOverOff),
        trackSteps: steps1.map((h) => ({ i: h.i, rat: h.rat, drive: h.drive, tone: h.tone, over: h.over })),
        consecutive: hits.every((h, i) => !i || h.sent === hits[i - 1]!.sent + 1),
        info: await r.info(),
      };
      report.play = play;
      save();
      expect(hits.length, 'a frame each block').toBeGreaterThan(3000);
      expect(iOverOn, "stock: step 5's OVER lock in a frame").toBeGreaterThan(0);
      expect(play.onFrame, "RATTLE: step 5's RAT 100 in that same frame, as a step").toMatchObject({ track: 0, step: 1, rat: 100, drive: 40 });
      // the next trig of track 1 after step 5 (the card's project has one on step 6) ends the OVER lock and RATTLE's in one frame
      expect(iOverOff, 'stock: the next trig restores OVER').toBeGreaterThan(iOverOn);
      expect(play.offFrame, 'RATTLE: and RAT in that same frame').toMatchObject({ track: 0, step: 1, rat: 0, drive: 40, tone: 64 });
      const trigless = steps1.filter((h) => h.i < iOverOn);
      expect(trigless.at(-1), 'the trigless lock of step 3: DRIVE 100 before step 5').toMatchObject({ drive: 100, rat: 0 });
      expect(steps1.filter((h) => h.i > trigless.at(-1)!.i && h.i < iOverOn), 'and it holds until the note of step 5').toEqual([]);
      const step9 = steps1.findIndex((h) => h.i > iOverOff && h.tone === 10);
      expect(steps1[step9], "step 9 plays its TONE lock").toMatchObject({ tone: 10, rat: 0, drive: 40 });
      expect(steps1[step9 + 1], "step 13: its TONE lock is cleared, TONE back to the Sound's").toMatchObject({ tone: 64, rat: 0, drive: 40 });
      await session.expectNoFault('RATTLE locks: held turns and playback');
    } finally {
      report.final = { info: await r.info().catch((e) => String(e)) };
      save();
    }
  });
});
