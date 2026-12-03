import { expect, test, vi } from 'vitest';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { withSession } from '@digi/regression/session-handle.ts';
import { DEVICE, bootLocks, liveRecord, locksCard, results, rig } from './locks-rig.ts';

// Live recording of RATTLE's locks (docs/plans/rattle-track-fx.md step 4f, finding 389): on track 3 (trigs on the odd steps), stock
// OVER and RATTLE's RAT turned while RECORD + PLAY runs. Stock live recording (measured) records a lock on the track's current step,
// trig or not, and changes the Sound; RATTLE's RAT does both, as OVER. And a pattern whose 80 lanes are taken refuses a RATTLE lock
// and changes nothing (no lock of RATTLE's is needed before). Results: out/rattle-locks/live.json.
// No DSP (dsp: 'zero'): what this file checks is ColdFire state (lanes, records, the card), and so is what it makes; the SHARC is the
// emulator's heaviest part, and the files that need it (-held, -copies, -canopy) run beside this one.

describeOn('dt2', 'core/rattle parameter locks: live recording and 80 lanes', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions(DEVICE, { fresh: true });
  const handle = withSession({ ...locksCard(options, 'rattle-locks-live-', ['fx', 'track-keyboard']), dsp: 'zero', restart: false });
  test('live recording records RAT locks on the playing steps and changes the Sound, as stock OVER; a full pattern refuses a lock', { timeout: 3_600_000 }, async () => {
    const { session } = handle;
    const { report, save } = results('live');
    const { sym } = await bootLocks(session);
    const r = rig(session, sym, 'locks-live');
    const call = <T = unknown>(method: string, params: Record<string, unknown> = {}) => session.client.call<T>(method, params);
    try {
      await r.tap('NO');
      // ---- H. live recording on track 3 (trigs on the odd steps): stock OVER and RATTLE's RAT turned while RECORD + PLAY runs
      const live = await liveRecord(r, session);
      report.live = live;
      save();
      // stock live recording (measured): a knob turn records a lock on the track's current step, trig or not, and changes the Sound
      expect(live.overSteps.length, 'stock: live recording recorded OVER locks').toBeGreaterThan(0);
      expect(live.after.over, "stock: and changed OVER's Sound value").not.toBe(live.before.over);
      expect(live.ratSteps.length, 'RATTLE: RAT locks on the playing steps').toBeGreaterThan(0);
      expect(live.after.rattle.rat, "RATTLE: and the Sound's RAT, as stock OVER's").toBeGreaterThan(live.before.rattle.rat);
      expect(Math.max(...live.rats.map((v) => v!)), "the last lock is the Sound's last value").toBe(live.after.rattle.rat);
      await r.selectTrack(1);
      // a trig on step 1 of track 1, the trig the held turn below holds (as in rattle-locks-held)
      await r.tap('RECORD');
      await r.tap('TRIG 1');
      await r.tap('RECORD');

      // ---- M. 80 lanes: the pattern's free lanes taken by planted empty stock lanes (tracks 9 to 16, indices 25 to 34); a held turn
      // of ROUT (no lane 70 on track 1 yet) is refused and changes nothing, then the planted lanes go again
      let lanes = await r.lanesOf();
      const planted: number[] = [];
      {
        const free = Array.from({ length: 80 }, (_, l) => l).filter((l) => lanes.header(l)[0] === 0xff);
        let k = 0;
        for (const l of free) {
          const track = 8 + Math.floor(k / 10);
          const index = 25 + (k % 10);
          k++;
          const hdr = lanes.base + l * 0x102;
          await call('mem.cf.write', { addr: hdr, hex: Buffer.from([index, track]).toString('hex') });
          await call('mem.cf.write', { addr: lanes.base + 0x50a0 + 71 * track + index, hex: Buffer.from([l]).toString('hex') });
          planted.push(l, track, index);
        }
      }
      expect((await r.lanesOf()).used(), 'all 80 lanes taken').toBe(80);
      const refusedBefore = (await r.info()).refused!;
      await r.page(true);
      await r.tap('PUSH H');
      await r.tap('RECORD');
      await r.held('TRIG 1', async () => {
        for (let i = 0; i < 3; i++) await r.turn(6, 10);
      });
      await r.shot('lock-mem-full');
      await r.tap('RECORD');
      await r.tap('NO');
      lanes = await r.lanesOf();
      const full = { refused: (await r.info()).refused! - refusedBefore, lane70: lanes.lane(0, 70), s1: lanes.locks(0, 0), used: lanes.used() };
      for (let i = 0; i < planted.length; i += 3) {
        const [l, track, index] = planted.slice(i, i + 3) as [number, number, number];
        await call('mem.cf.write', { addr: lanes.base + l * 0x102, hex: 'ffff' });
        await call('mem.cf.write', { addr: lanes.base + 0x50a0 + 71 * track + index, hex: 'ff' });
      }
      report.full = full;
      save();
      expect(full.refused, 'the turn was refused').toBeGreaterThan(0);
      expect([full.lane70, full.s1, full.used], 'and nothing changed').toEqual([-1, {}, 80]);
      await session.expectNoFault('RATTLE locks: live recording and 80 lanes');
    } finally {
      report.final = { info: await r.info().catch((e) => String(e)) };
      save();
    }
  });
});
