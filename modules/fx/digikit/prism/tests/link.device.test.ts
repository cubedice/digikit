import fs from 'node:fs';
import { encoder } from '@digi/test-support';
import { expect, test } from 'vitest';
import { bounded, rpc, word } from '@digi/regression/runtime/guest-access.ts';
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { SINE } from '@digi/regression/runtime/fixtures.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { inspectFxBoot, selectSine, shot, withPreparedFxSession } from '@digi/regression/runtime/fx-session.ts';
import { record } from '@digi/regression/runtime/artifacts.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { PH, advance, chooseTracks, float, mainPage, openPrismPage, prismPage, setPrism, tap } from './ui-helpers.ts';

/** The loop contract (LP_*, LS_*): the file the home, both pages and both engines share. */
const L: Record<string, number> = Object.fromEntries(
  [
    ...fs
      .readFileSync(new URL('../../../../../sdk/dsp/contract/dk_loop.inc', import.meta.url), 'utf8')
      .matchAll(/^#define (L[PSTW]_\w+) (0x[0-9a-fA-F]+|\d+)$/gm),
  ].map((match) => [match[1]!, Number(match[2])]),
);
/** The tenth reply cell of each of PRISM's packets (in the third, the snapshot's check, PH_REPLY_CHECK: word 32) and the
 * cell after it, in the reply record (`_ph_reply_offsets` of core/phrase-control's DSP side). */
const CHECK_CELL = 10;
const CHECK_OFFSET = 0xa38;
const NEXT_OFFSET = 0xa3c;
/** The crossfader as PRISM's page draws it from Overloop's applied gain (render.c `heard`). */
const heard = (bits: number) => {
  const gain = float(bits);
  return gain <= 0 ? 0 : gain >= 1 ? 127 : Math.floor(((bits & 0x7fffff) | 0x800000) * 127 / 2 ** (150 - ((bits >>> 23) & 255)));
};

// PRISM's page while PRISM's status does not reach the ColdFire (the owner's NO LINK while playing, 2026-12-03), and the
// loop icon of INPT. The emulator delivers every reply in order, so the status is cut here on purpose: the DSP side writes
// the tenth cell of each packet into the cell after it, every packet fails its own check (finding 399), no snapshot is
// whole, and the page has PRISM's last status only.
// Overloop's status still comes. What the page shows of Overloop (ARMD, the crossfader) must follow Overloop's status then.
describeOn('dt2', "DTII PRISM's page: the loop cells while PRISM's status does not come, and INPT's loop icon", () => {
  const context = withPreparedFxSession('dt2', 'PRISM link', {
    image: {
      name: 'prism-link',
      modules: [
        'core/runtime',
        'core/rows',
        'core/dyndsp',
        'core/dynfx',
        'core/loop-storage',
        'core/pattern-position',
        'core/loop-display',
        'core/phrase-ui',
        'core/health',
      ],
      inventory: [SINE, 'digikit/overloop', 'digikit/prism'],
      symbols: [
        'DKRT_BOOT',
        'fx.rows',
        'phrase_ui_debug',
        'phrase_ui_binding',
        'phrase_ui_values',
        'phrase_ui_page',
        'loop_control_raw',
        '_phrase_status',
        '_loop_ui_status',
        '_ph_reply_offsets',
      ],
      policy: 'fx-routes',
    },
    initial: 'pair',
    presets: { pair: { selection: ['modules/m0.dkm', 'modules/m1.dkm', 'modules/m2.dkm'] } },
    requireAudible: true,
  });

  test("with PRISM's status cut, an ARM and the crossfader from PRISM's page are drawn as Overloop reports them; the loop icon open and closed", async () => {
    const { fixture, plan, profile, artifacts } = context;
    const runtime = fixture.runtime;
    const session = runtime.session;
    const boot = await inspectFxBoot(runtime, plan, [SINE, 'digikit/overloop', 'digikit/prism'], artifacts, 'boot');
    context.rememberEpoch(boot.epoch);
    const sym = (name: string) => planSymbol(plan, name);
    const values = sym('phrase_ui_values');
    const page = () => prismPage(session, sym('phrase_ui_page'));
    /** The page's icon inputs after its cells (render.h): loop_input, loop_ready, armed, link_error. */
    const icons = async () => {
      const bytes = Buffer.alloc(12);
      for (let i = 0; i < 3; i++) bytes.writeUInt32BE(await word(session, sym('phrase_ui_page') + 312 + 4 * i), 4 * i);
      return { loopInput: bytes[5]!, loopReady: bytes[6]!, armed: bytes[7]!, linkError: bytes[8]! };
    };
    const fresh = () => word(session, sym('phrase_ui_binding') + 16);
    const draws = () => word(session, sym('phrase_ui_debug'));
    const inpt = () => word(session, values + 4 * PH.PH_P_INPT!);
    const xfad = () => word(session, sym('loop_control_raw') + 4 * L.LP_XFAD!);
    const loop = async () => {
      const w = await dspWords(session, sym('_loop_ui_status'), 16);
      const state = w[L.LS_STATE!]!;
      return { loop: (state & L.LS_LOOP!) !== 0, armed: (state & L.LS_ARMED!) !== 0, count: state >>> L.LS_COUNT_SHIFT!, gain: w[L.LS_GAIN!]! };
    };
    const turn = async (knob: string, target: number, current: () => Promise<number>) => {
      for (let attempt = 0; attempt < 40 && (await current()) !== target; attempt++) {
        const delta = Math.max(-8, Math.min(8, target - (await current())));
        await bounded(() => session.client.inputTurn(encoder(knob), delta));
        await advance(session, 40);
      }
      expect(await current(), `${knob} reaches ${target}`).toBe(target);
    };
    const program = async (steps: number[]) => {
      await tap(session, 'RECORD', 200);
      for (const step of steps) await tap(session, `TRIG ${step}`, 80);
      await tap(session, 'RECORD', 200);
    };
    const selectPattern = (n: number) => tap(session, `TRIG ${n}`, 400, 'PTN');
    const checkCell = (offset: number) =>
      rpc(session, 'dsp.patch', { text: `DM ${(sym('_ph_reply_offsets') + 4 * CHECK_CELL).toString(16)} ${offset.toString(16).padStart(8, '0')}\n` });
    const report: Record<string, unknown> = {};

    // The transition's setup: the test instrument on two patterns, PRISM hears track 1 and echoes it.
    await selectSine(runtime, profile);
    await mainPage(session);
    await program([1, 5, 9, 13]);
    await selectPattern(2);
    await selectSine(runtime, profile);
    await mainPage(session);
    await program([1, 2, 4, 7, 8, 11, 15, 16]);
    await selectPattern(1);
    await openPrismPage(session, sym('phrase_ui_debug'));
    await chooseTracks(session, values, [1]);
    await setPrism(session, values, PH.PH_P_ZONE!, 'ENC A', 3, { detent: true });
    await setPrism(session, values, PH.PH_P_MIX!, 'LEVEL', 127);
    expect((await dspWords(session, sym('_ph_reply_offsets'), 14))[CHECK_CELL], 'the check cell of the reply').toBe(CHECK_OFFSET);

    await tap(session, 'PLAY', 80);
    await advance(session, 3000);
    // While the transport plays the status comes: the page is fresh at every look for three seconds.
    const looks: number[] = [];
    for (let i = 0; i < 30; i++) {
      looks.push(await fresh());
      await advance(session, 100);
    }
    report.freshWhilePlaying = looks;
    expect(looks.every((f) => f === 1), 'PRISM fresh while the transport plays').toBe(true);
    expect((await icons()).linkError).toBe(0);
    await shot(session, artifacts, 'a-inpt-live');

    // INPT at LOOP without a loop: the loop icon open, SILENT under it.
    await turn('ENC G', 1, inpt);
    await advance(session, 400);
    expect(await icons()).toMatchObject({ loopInput: 1, loopReady: 0 });
    await shot(session, artifacts, 'b-inpt-loop-open');
    await turn('ENC G', 0, inpt);
    await advance(session, 300);

    // ARM and a change: a loop, INPT goes to LOOP by itself, the loop icon closed.
    await tap(session, 'PUSH H', 150);
    await advance(session, 300);
    expect((await loop()).armed).toBe(true);
    await selectPattern(2);
    for (let waited = 0; waited < 3000 && (await loop()).count !== 1; waited += 50) await advance(session, 50);
    expect((await loop()).count, 'the armed change takes a loop').toBe(1);
    await advance(session, 400);
    expect(await inpt()).toBe(1);
    expect(await icons()).toMatchObject({ loopInput: 1, loopReady: 1 });
    await shot(session, artifacts, 'c-inpt-loop-closed');

    // PRISM's status cut: after half a second RATE's graphic says NO LINK.
    const timeline = async (ms: number) => {
      // the draws of the page, every 50 ms: when the page was painted
      const at: number[] = [];
      let last = await draws();
      for (let t = 50; t <= ms; t += 50) {
        await advance(session, 50);
        const now = await draws();
        if (now !== last) at.push(t);
        last = now;
      }
      return at;
    };
    report.drawsFresh = await timeline(1000);
    await checkCell(NEXT_OFFSET);
    expect((await dspWords(session, sym('_ph_reply_offsets'), 14))[CHECK_CELL]).toBe(NEXT_OFFSET);
    await advance(session, 1200);
    expect(await fresh(), 'no snapshot passes its check').toBe(0);
    expect((await icons()).linkError, 'NO LINK').toBe(1);
    expect((await page()).time).toBe('NO LINK');
    // the page while nothing is touched: only the stock view's own redraws
    report.drawsStale = await timeline(2000);
    await shot(session, artifacts, 'd-no-link');

    // H toward LIVE and ARM from PRISM's page: Overloop takes both, and the page draws them. The page's redraw after the input
    // can come before Overloop's status shows it; it then waited for a stock redraw (2026-12-03, before the fix: ARMD missing
    // 550 ms after the press in one run of two, the owner's "not arming").
    await turn('ENC H', 64, xfad);
    await advance(session, 300);
    let p = await page();
    expect(p.cells[7]!.value).toBe('64');
    report.faderLag = p.cells[7]!.fader - 1 - heard((await loop()).gain);
    await tap(session, 'PUSH H', 150);
    await advance(session, 400);
    expect((await loop()).armed, 'Overloop armed').toBe(true);
    report.armedDrawn = (await icons()).armed;
    await shot(session, artifacts, 'e-armed-no-link');
    expect.soft(report.faderLag, 'the crossfader drawn where Overloop applies it').toBe(0);
    expect.soft(report.armedDrawn, 'ARMD drawn').toBe(1);

    // What Overloop does by itself: the armed change at the end of the cycle takes loop 2, the home puts the crossfader at
    // LOOP, ARM ends. INPT is at LOOP already, so the page's own state does not move. The page must show it all the same.
    await selectPattern(1);
    let waited = 0;
    for (; waited < 3000 && (await loop()).count !== 2; waited += 20) await advance(session, 20);
    expect((await loop()).count, 'the armed change takes loop 2').toBe(2);
    // The DSP count advances before the ColdFire UI task consumes it. The LOOP label reads the home's updated XFAD.
    let shown = -1;
    for (let t = 0; t <= 1500; t += 50) {
      const now = await page();
      if (now.cells[7]!.value === 'LOOP' && (await icons()).armed === 0) {
        shown = t;
        break;
      }
      await advance(session, 50);
    }
    expect(await xfad(), 'the home puts the crossfader at LOOP').toBe(127);
    report.loop2Shown = shown;
    p = await page();
    report.loop2Page = { value: p.cells[7]!.value, state: p.cells[7]!.state, fader: p.cells[7]!.fader };
    await shot(session, artifacts, 'f-loop2-no-link');
    record(artifacts, 'link-report', report);
    console.info('PRISM link:', JSON.stringify(report));
    expect(shown, 'XFAD at LOOP and ARMD gone on the page within 150 ms').toBeGreaterThanOrEqual(0);
    expect(shown).toBeLessThanOrEqual(150);
    expect((await page()).cells[7]!.fader, 'the crossfader drawn at LOOP').toBe(128);

    // The status back: fresh again, no NO LINK.
    await checkCell(CHECK_OFFSET);
    expect((await dspWords(session, sym('_ph_reply_offsets'), 14))[CHECK_CELL]).toBe(CHECK_OFFSET);
    await advance(session, 600);
    expect(await fresh()).toBe(1);
    expect((await icons()).linkError).toBe(0);
    await bounded(() => session.expectNoFault("PRISM's page without its status"));
  }, 900_000);
});
