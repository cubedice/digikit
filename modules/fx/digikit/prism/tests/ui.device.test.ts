import { readFileSync } from 'node:fs';
import path from 'node:path';
import { encoder } from '@digi/test-support';
import { expect, test } from 'vitest';
import { bounded, word } from '@digi/regression/runtime/guest-access.ts';
import { dspWords, rows } from '@digi/regression/runtime/dsp-state.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { inspectFxBoot, shot, withPreparedFxSession } from '@digi/regression/runtime/fx-session.ts';
import { record } from '@digi/regression/runtime/artifacts.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import {
  PH,
  PU_LED_DIM,
  PU_LED_HEARD,
  advance,
  chooseTracks,
  float,
  holdingG,
  mainPage,
  openPrismPage,
  pressTrig,
  prismPage,
  setPrism,
  syncFrames,
  tap,
  trackMask,
  trigLeds,
} from './ui-helpers.ts';

// The one page of PRISM on the real firmware view: what the host harness of core/phrase-ui proves about the model (encoder to value, the
// presses, the texts) is shown here to reach the provider's control words and the painted page through the native key and encoder events.
describeOn('dt2', 'DTII PRISM native page', () => {
  const context = withPreparedFxSession('dt2', 'PRISM UI', {
    image: {
      name: 'prism-ui',
      modules: [
        'core/runtime',
        'core/rows',
        'core/dyndsp',
        'core/dynfx',
        'core/phrase-ui',
        'core/health',
      ],
      inventory: ['digikit/prism'],
      symbols: [
        'DKRT_BOOT',
        'fx.rows',
        'phrase_ui_debug',
        'phrase_ui_values',
        'phrase_ui_binding',
        'phrase_ui_page',
        '_phrase_control_info',
        '_phrase_status',
      ],
      policy: 'settings',
    },
    initial: 'phrase',
    presets: { phrase: { selection: ['modules/m0.dkm'] } },
    requireAudible: false,
  });

  test('one page: six encoders and LEVEL set the controls, four presses switch, FUNC + RATE is fine, SYNC is a ratio of the zone, G turns INPT also without a loop, H does nothing without one, G held gives the TRIG keys and LEDs to the tracks', async () => {
    const { fixture, plan, artifacts } = context;
    const runtime = fixture.runtime;
    const state = await inspectFxBoot(runtime, plan, ['digikit/prism'], artifacts, 'boot');
    context.rememberEpoch(state.epoch);
    const session = runtime.session;
    const debug = planSymbol(plan, 'phrase_ui_debug');
    const values = planSymbol(plan, 'phrase_ui_values');
    const binding = planSymbol(plan, 'phrase_ui_binding');
    const value = (index: number) => word(session, values + 4 * index);
    const allValues = () => Promise.all(Array.from({ length: PH.PH_PARAM_COUNT! }, (_, i) => value(i)));
    const page = () => prismPage(session, planSymbol(plan, 'phrase_ui_page'));
    const control = async () => {
      const words = await dspWords(session, planSymbol(plan, '_phrase_control_info'), 64);
      return (name: string) => words[PH[name]! / 4]!;
    };
    const status = async () => {
      const words = await dspWords(session, planSymbol(plan, '_phrase_status'), 32);
      return (name: string) => words[PH[name]! / 4]!;
    };
    const active = () => word(session, debug + 24);
    const turn = async (knob: string, ticks: number, ms = 120) => {
      await bounded(() => session.client.inputTurn(encoder(knob), ticks));
      await advance(session, ms);
    };

    await openPrismPage(session, debug);
    // the engine's first status and the resting header after the native passive view has drawn
    await advance(session, 2000);
    if (!(await active())) {
      await shot(session, artifacts, 'inactive-phrase');
      const diagnostic = await Promise.all(Array.from({ length: 8 }, (_, i) => word(session, binding + 4 * i)));
      expect(await active(), `the page is on top; binding=${JSON.stringify(diagnostic)}`).not.toBe(0);
    }
    const nativePage = await word(session, debug + 28);

    // The page at its defaults: the eight cells in their places, MIX on LEVEL, the zone and the engine's time in the header.
    const first = await page();
    const firstStatus = await status();
    record(artifacts, 'page-default', first);
    await shot(session, artifacts, 'default');
    expect(firstStatus('PH_S_MAGIC'), 'the engine publishes its status').toBe(PH.PH_STATUS_MAGIC);
    expect(firstStatus('PH_S_ERROR')).toBe(PH.PH_ERROR_NONE);
    expect(first.title).toBe('Prism');
    expect(first.zone).toBe('ECHO');
    expect(first.time, 'the time the engine plays, in the header').toMatch(/^\d+ MS$/);
    expect(Math.abs(parseInt(first.time, 10) - firstStatus('PH_S_TIME_L') / 48)).toBeLessThanOrEqual(1);
    expect(first.mix).toBe(100);
    expect(first.cells.map((cell) => cell.label)).toEqual(['ZONE', 'RATE', 'RPTS', 'COLR', 'HALO', 'SKEW', 'INPT', 'XFAD']);
    expect(first.cells.map((cell) => cell.value)).toEqual(['ECHO', first.time, '48', '0', '0', '0', 'LIVE', '--']);
    // under INPT the tracks PRISM hears: nothing is stored on this card, so none
    expect(first.cells.map((cell) => cell.state)).toEqual(['', 'FREE', '', '', '', '', 'NO TRK', 'NO LOOP']);
    expect(await value(PH.PH_P_TRKS!), 'nothing stored: no track').toBe(0);

    // Observe the actual caption. Ignore the header and native FX markers, which may redraw independently.
    const zoneCaption = (tag: string) => {
      const oled = readFileSync(path.join(artifacts, `${tag}.oled`));
      // OLED columns store eight bytes, bottom page first. The ZONE caption occupies y=32..36.
      return Array.from({ length: 25 }, (_, i) => oled[8 * (20 + i) + 3]! & 0x1f);
    };
    const labels = zoneCaption('default');
    expect(labels.some((column) => column !== 0)).toBe(true);
    await bounded(() => session.client.inputButton(session.key('FUNC'), true));
    try {
      await advance(session, 80);
      await shot(session, artifacts, 'func-only');
      expect(zoneCaption('func-only'), 'FUNC alone keeps the labels').toEqual(labels);
      await bounded(() => session.client.inputButton(session.key('FX'), true));
      try {
        await advance(session, 700);
        await shot(session, artifacts, 'held-func-fx');
        expect(zoneCaption('held-func-fx'), 'the stock hold gesture reveals the value').not.toEqual(labels);
        expect(await active(), 'holding FUNC + FX stays on PRISM').toBe(1);
      } finally {
        await bounded(() => session.client.inputButton(session.key('FX'), false));
        await advance(session, 100);
      }
      await shot(session, artifacts, 'released-fx');
      expect(zoneCaption('released-fx'), 'releasing FX restores labels with FUNC still held').toEqual(labels);
      expect(await active()).toBe(1);
      expect(await word(session, debug + 28), 'releasing a held chord does not advance').toBe(nativePage);
    } finally {
      await bounded(() => session.client.inputButton(session.key('FUNC'), false));
      await advance(session, 20);
    }

    // The presses, at the default values. B: SYNC. The cell shows the ratio of the zone's 1/1 (the 1/1 by default), the provider
    // sends its frames at the tempo (the beat is the 1/1 of the zone it fits best; each zone is an octave), and the engine takes it.
    await tap(session, 'PUSH B', 120);
    expect(await value(PH.PH_P_SYNC!)).toBe(1);
    let words = await control();
    expect(words('PH_C_FLAGS') & PH.PH_F_SYNC!).toBe(PH.PH_F_SYNC);
    const tempo = words('PH_C_TEMPO_120');
    expect(tempo, 'the tempo of the position suffix').toBeGreaterThanOrEqual(3600);
    expect(await value(PH.PH_P_RATIO!), 'the 1/1 by default').toBe(PH.PH_SYNC_UNITY);
    expect(words('PH_C_SYNC_TIME'), "ECHO's 1/1").toBe(syncFrames(tempo, 4, PH.PH_SYNC_UNITY!));
    expect((await page()).cells[1]).toMatchObject({ value: '1/1', state: 'SYNC' });
    await advance(session, 1500);
    expect((await status())('PH_S_TIME_L')).toBe(words('PH_C_SYNC_TIME'));
    expect(Math.abs(parseInt((await page()).time, 10) - words('PH_C_SYNC_TIME') / 48)).toBeLessThanOrEqual(1);
    await shot(session, artifacts, 'sync');
    // With SYNC, RATE's encoder steps the ratios, four ticks each, toward X2 to the right, and the free rate is kept. (The stock input
    // path does not deliver an encoder's turns for about 0.3 s after its own press, finding 359: the wait above is past that.)
    const free = await value(PH.PH_P_RATE!);
    await turn('ENC B', 4);
    expect(await value(PH.PH_P_RATIO!)).toBe(PH.PH_SYNC_UNITY! + 1);
    expect(await value(PH.PH_P_RATE!), 'the free rate is kept').toBe(free);
    words = await control();
    expect(words('PH_C_SYNC_TIME'), "ECHO's 1/1 times 5/4").toBe(syncFrames(tempo, 4, PH.PH_SYNC_UNITY! + 1));
    expect((await page()).cells[1]).toMatchObject({ value: 'X1.25', state: 'SYNC' });
    // ZONE with SYNC: LONG is an octave above ECHO, the same ratio of twice the time; the engine takes it.
    await turn('ENC A', 4);
    expect(await value(PH.PH_P_ZONE!)).toBe(5);
    words = await control();
    const octave = words('PH_C_SYNC_TIME');
    expect(octave, "LONG's 1/1 times 5/4").toBe(syncFrames(tempo, 5, PH.PH_SYNC_UNITY! + 1));
    expect(Math.abs(octave - 2 * syncFrames(tempo, 4, PH.PH_SYNC_UNITY! + 1))).toBeLessThanOrEqual(1);
    expect((await page()).cells[0]!.value).toBe('LONG');
    await advance(session, 1500);
    expect((await status())('PH_S_TIME_L'), 'the engine plays the synced time of the zone').toBe(octave);
    await shot(session, artifacts, 'sync-zone');
    await turn('ENC A', -4);
    await turn('ENC B', -4);
    expect([await value(PH.PH_P_ZONE!), await value(PH.PH_P_RATIO!)]).toEqual([4, PH.PH_SYNC_UNITY]);
    await tap(session, 'PUSH B', 120);
    expect(await value(PH.PH_P_SYNC!)).toBe(0);
    expect((await page()).cells[1]!.state).toBe('FREE');
    // A: FLIP.
    await tap(session, 'PUSH A', 120);
    expect(await value(PH.PH_P_FLIP!)).toBe(1);
    expect((await control())('PH_C_FLAGS') & PH.PH_F_FLIP!).toBe(PH.PH_F_FLIP);
    expect((await page()).cells[0]).toMatchObject({ value: 'ECHO', state: 'FLIP', lit: true });
    // C: HOLD. The engine reports it.
    await tap(session, 'PUSH C', 120);
    expect(await value(PH.PH_P_HOLD!)).toBe(1);
    expect((await control())('PH_C_FLAGS') & PH.PH_F_HOLD!).toBe(PH.PH_F_HOLD);
    expect((await page()).cells[2]).toMatchObject({ value: 'INF', state: 'HOLD', lit: true });
    await advance(session, 1500);
    expect((await status())('PH_S_STATE')).toBe(PH.PH_HELD);
    expect((await page()).cells[1]!.state, 'RATE is free again').toBe('FREE');
    await shot(session, artifacts, 'hold-flip');
    await tap(session, 'PUSH C', 120);
    await tap(session, 'PUSH A', 120);
    expect([await value(PH.PH_P_HOLD!), await value(PH.PH_P_FLIP!)]).toEqual([0, 0]);
    expect((await page()).cells[2]).toMatchObject({ value: '48', state: '', lit: false });
    await advance(session, 1500);

    // A, ZONE: four ticks a zone.
    await turn('ENC A', 4);
    expect(await value(PH.PH_P_ZONE!)).toBe(5);
    expect((await control())('PH_C_ZONE'), 'the control word counts zones from 1').toBe(6);
    expect((await page()).cells[0]!.value).toBe('LONG');
    expect((await page()).zone).toBe('LONG');
    await turn('ENC A', -4);
    expect(await value(PH.PH_P_ZONE!)).toBe(4);

    // B, RATE: a coarse step a tick; with FUNC held one tick is the fine step.
    const rate = await value(PH.PH_P_RATE!);
    await turn('ENC B', 1);
    expect(await value(PH.PH_P_RATE!)).toBe(rate + PH.PH_RATE_COARSE!);
    expect(float((await control())('PH_C_RATE'))).toBeCloseTo((rate + PH.PH_RATE_COARSE!) / PH.PH_RATE_MAX!, 5);
    await bounded(() => session.client.inputButton(session.key('FUNC'), true));
    try {
      await advance(session, 20);
      await turn('ENC B', 1);
      await turn('ENC B', 1);
    } finally {
      await bounded(() => session.client.inputButton(session.key('FUNC'), false));
      await advance(session, 80);
    }
    expect(await value(PH.PH_P_RATE!), 'FUNC + RATE: two fine steps').toBe(rate + PH.PH_RATE_COARSE! + 2);
    expect(await active(), 'FUNC with an encoder does not leave the page').not.toBe(0);
    // the engine glides to the longer time, and the RATE cell follows it
    await advance(session, 2500);
    const longer = await page();
    expect(parseInt(longer.cells[1]!.value, 10)).toBeGreaterThan(parseInt(first.time, 10));
    expect(longer.cells[1]!.value).toBe(longer.time);

    // C to F and LEVEL: one tick is one step.
    await turn('ENC C', 2);
    expect(await value(PH.PH_P_RPTS!)).toBe(50);
    expect(float((await control())('PH_C_RPTS'))).toBeCloseTo((50 * 0.75) / PH.PH_RPTS_UNITY!, 5);
    await turn('ENC D', -4);
    expect(await value(PH.PH_P_COLR!)).toBe(PH.PH_COLR_CLEAN! - 4);
    expect(float((await control())('PH_C_COLR'))).toBeCloseTo(0.5 - (4 * 1.5) / PH.PH_COLR_CLEAN!, 5);
    await turn('ENC E', 5);
    expect(await value(PH.PH_P_HALO!)).toBe(5);
    expect(float((await control())('PH_C_HALO'))).toBeCloseTo(5 / 127, 5);
    await turn('ENC F', 3);
    expect(await value(PH.PH_P_SKEW!)).toBe(67);
    expect(float((await control())('PH_C_SKEW'))).toBeCloseTo(3 / 63, 5);
    await turn('LEVEL', -8);
    await turn('LEVEL', -2);
    expect(await value(PH.PH_P_MIX!)).toBe(90);
    expect(float((await control())('PH_C_MIX'))).toBeCloseTo(90 / 127, 5);
    const turned = await page();
    record(artifacts, 'page-turned', turned);
    expect(turned.cells.slice(2, 6).map((cell) => [cell.value, cell.state])).toEqual([
      ['50', ''],
      ['4', 'TAPE'],
      ['5', ''],
      ['R 3', ''],
    ]);
    expect(turned.mix).toBe(90);

    // F walks through the three routes from any SKEW position.
    const routeFlags = PH.PH_F_PING_PONG! | PH.PH_F_SWAP!;
    await tap(session, 'PUSH F', 500);
    expect(await value(PH.PH_P_ROUTE!)).toBe(PH.PH_ROUTE_PONG);
    expect((await control())('PH_C_FLAGS') & routeFlags).toBe(PH.PH_F_PING_PONG);
    expect(float((await control())('PH_C_SKEW'))).toBe(0);
    expect((await page()).cells[5]).toMatchObject({ value: '0', state: 'PONG', lit: true });
    // F's caption names the route, also while a turn's focus runs: the drawn caption (x 47 to 71, rows 59 to 63, bits 3 to 7 of
    // each column's bottom byte) is the same before and right after a small turn.
    const skewCaption = async (tag: string) => {
      await shot(session, artifacts, tag);
      const oled = readFileSync(path.join(artifacts, `${tag}.oled`));
      return Array.from({ length: 25 }, (_, i) => oled[8 * (47 + i)]! >> 3);
    };
    const pong = await skewCaption('skew-pong');
    expect(pong.some((column) => column !== 0)).toBe(true);
    // the turns the page took (phrase_ui_debug word 4): PONG's turn moves nothing, so count that it arrived
    const taken = () => word(session, debug + 16);
    let turns = await taken();
    await turn('ENC F', -3);
    expect(await taken(), 'the page took the turn of F').toBeGreaterThan(turns);
    expect(await value(PH.PH_P_SKEW!)).toBe(67);
    expect(await skewCaption('skew-pong-turned'), 'a turn of F keeps PONG named').toEqual(pong);
    await tap(session, 'PUSH F', 120);
    expect(await value(PH.PH_P_ROUTE!)).toBe(PH.PH_ROUTE_SWAP);
    expect((await control())('PH_C_FLAGS') & routeFlags).toBe(routeFlags);
    expect((await page()).cells[5]).toMatchObject({ value: 'R 3', state: 'SWAP', lit: true });
    const swap = await skewCaption('skew-swap');
    expect(swap).not.toEqual(pong);
    // the stock input path holds an encoder's turns back for about 0.3 s after its press (finding 359)
    await advance(session, 400);
    turns = await taken();
    await turn('ENC F', 1);
    expect(await taken(), 'the page took the turn of F').toBeGreaterThan(turns);
    expect(await value(PH.PH_P_SKEW!)).toBe(68);
    expect(await skewCaption('skew-swap-turned'), 'a turn of F keeps SWAP named').toEqual(swap);
    await turn('ENC F', -1);
    expect(await value(PH.PH_P_SKEW!)).toBe(67);
    await tap(session, 'PUSH F', 120);
    expect(await value(PH.PH_P_ROUTE!)).toBe(PH.PH_ROUTE_SKEW);
    expect((await control())('PH_C_FLAGS') & routeFlags).toBe(0);
    expect((await page()).cells[5]).toMatchObject({ value: 'R 3', state: '', lit: false });

    // G is INPT's switch also without a loop, four ticks each way: to the right LOOP, which stays (PRISM hears silence and the page
    // says so), to the left LIVE. Its press switches nothing.
    await turn('ENC G', 1);
    expect(await value(PH.PH_P_INPT!), 'one tick of G switches nothing').toBe(0);
    await turn('ENC G', 3);
    expect(await value(PH.PH_P_INPT!), 'G to the right: LOOP').toBe(1);
    expect((await control())('PH_C_INPUT')).toBe(1);
    await advance(session, 1500);
    expect(await value(PH.PH_P_INPT!), 'no loop, and INPT stays at LOOP').toBe(1);
    expect((await status())('PH_S_INPUT'), 'the engine takes the loop as its input').toBe(1);
    expect((await page()).cells[6]).toMatchObject({ label: 'INPT', value: 'LOOP', state: 'SILENT' });
    await shot(session, artifacts, 'inpt-loop-no-loop');
    await tap(session, 'PUSH G', 150);
    expect(await value(PH.PH_P_INPT!), 'a press of G switches nothing').toBe(1);
    // the stock input path holds an encoder's turns back for about 0.3 s after its press (finding 359)
    await advance(session, 400);
    await turn('ENC G', -4);
    expect(await value(PH.PH_P_INPT!), 'G to the left: LIVE').toBe(0);
    // the tick back a knob can make as it is let go of (on the device it put INPT back at LOOP)
    await turn('ENC G', 1);
    await advance(session, 300);
    expect(await value(PH.PH_P_INPT!), 'one tick back: LIVE stays').toBe(0);
    expect((await page()).cells[6]).toMatchObject({ value: 'LIVE', state: 'NO TRK' });
    await shot(session, artifacts, 'inpt-live');

    // H, the presses of D, E, G, H and FUNC + NO: nothing changes, and the page stays.
    const before = await allValues();
    const cellsBefore = (await page()).cells.slice(6);
    const wordsBefore = await control();
    await turn('ENC H', 3);
    await turn('ENC H', -5);
    for (const key of ['PUSH D', 'PUSH E', 'PUSH G', 'PUSH H']) await tap(session, key, 80);
    await tap(session, 'NO', 120, 'FUNC');
    expect(await active(), 'FUNC + NO is taken by the page').not.toBe(0);
    expect(await allValues()).toEqual(before);
    expect((await page()).cells.slice(6)).toEqual(cellsBefore);
    const wordsAfter = await control();
    for (const name of [
      'PH_C_ZONE',
      'PH_C_RATE',
      'PH_C_FLAGS',
      'PH_C_RPTS',
      'PH_C_COLR',
      'PH_C_HALO',
      'PH_C_SKEW',
      'PH_C_MIX',
      'PH_C_INPUT',
      'PH_C_XFADE',
      'PH_C_ARM_SEQ',
    ])
      expect(wordsAfter(name), name).toBe(wordsBefore(name));
    expect(wordsAfter('PH_C_INPUT'), 'the words kept for the loop are zero').toBe(0);

    // G held: the TRIG LEDs show the tracks PRISM hears (none: all dim) and INPT the selection. TRIG 3 turns track 3 on: its amount in
    // PRISM's DSP row is full and its LED is lit; TRIG 3 again turns it off. G released: the LEDs and the keys are the firmware's again.
    const sendRow = async () => (await rows(session, plan, context.slots))[0]!.slice(18, 23);
    const sendRowIs = async (want: number[], what: string) => {
      for (let i = 0; i < 40 && JSON.stringify(await sendRow()) !== JSON.stringify(want); i++) await advance(session, 50);
      expect(await sendRow(), what).toEqual(want);
    };
    await sendRowIs([1, 0, 0, 0, 0], 'the send route, no track');
    const stockLeds = await trigLeds(session);
    const ledLog: Record<string, number[]> = { before: stockLeds };
    const dispatched = await word(session, debug + 36);
    await holdingG(session, async () => {
      expect(await word(session, debug + 32), 'G holds the selection').toBe(1);
      ledLog.held = await trigLeds(session);
      expect(ledLog.held, 'no track: every TRIG LED dim').toEqual(Array(16).fill(PU_LED_DIM));
      expect((await page()).cells[6]).toMatchObject({ value: 'NO TRK', state: 'TRIGS', lit: true });
      await shot(session, artifacts, 'g-held-none');
      await pressTrig(session, 3);
      expect(await value(PH.PH_P_TRKS!)).toBe(trackMask([3]));
      await sendRowIs([1, PH.PH_SEND_FULL! << 16, 0, 0, 0], 'track 3 at full send in the DSP row');
      ledLog.track3 = await trigLeds(session);
      expect(ledLog.track3[2], 'TRIG 3 lit').toBe(PU_LED_HEARD);
      expect(ledLog.track3.filter((_, t) => t !== 2), 'the others dim').toEqual(Array(15).fill(PU_LED_DIM));
      expect((await page()).cells[6]).toMatchObject({ value: '1 TRK', state: 'TRIGS' });
      await shot(session, artifacts, 'g-held-track-3');
      await pressTrig(session, 3);
      expect(await value(PH.PH_P_TRKS!)).toBe(0);
      await sendRowIs([1, 0, 0, 0, 0], 'track 3 off again');
      ledLog.off = await trigLeds(session);
      expect(ledLog.off[2], 'TRIG 3 dim again').toBe(PU_LED_DIM);
      // tracks 1, 5, 9 and 16 for the pictures
      for (const t of [1, 5, 9, 16]) await pressTrig(session, t);
      ledLog.four = await trigLeds(session);
      expect((await page()).cells[6]).toMatchObject({ value: '4 TRK', state: 'TRIGS' });
      await shot(session, artifacts, 'g-held-four-tracks');
    });
    expect(await word(session, debug + 32), 'G released: no selection').toBe(0);
    expect((await word(session, debug + 36)) - dispatched, 'the TRIG presses and releases went to the page').toBeGreaterThanOrEqual(12);
    ledLog.released = await trigLeds(session);
    record(artifacts, 'trig-leds', ledLog);
    console.info('PRISM TRIG LEDs (TRIG 1 to 16, panel values):', JSON.stringify(ledLog));
    expect(ledLog.released, 'G released: the TRIG LEDs are the firmware\'s again').toEqual(stockLeds);
    expect(await value(PH.PH_P_TRKS!)).toBe(trackMask([1, 5, 9, 16]));
    await sendRowIs([1, PH.PH_SEND_FULL!, PH.PH_SEND_FULL!, PH.PH_SEND_FULL!, PH.PH_SEND_FULL! << 24], 'tracks 1, 5, 9 and 16');
    const released = await page();
    expect(released.cells[6]).toMatchObject({ value: 'LIVE', state: '4 TRK', lit: false });
    await shot(session, artifacts, 'g-released-four-tracks');
    // a TRIG key now is the firmware's: the page takes nothing
    const takenBefore = await word(session, debug + 36);
    await pressTrig(session, 2);
    expect(await word(session, debug + 36), 'TRIG 2 without G goes to the firmware').toBe(takenBefore);
    expect(await value(PH.PH_P_TRKS!)).toBe(trackMask([1, 5, 9, 16]));
    // a short press of G with no loop changes nothing
    await tap(session, 'PUSH G', 150);
    expect(await allValues()).toEqual(before.map((v, i) => (i === PH.PH_P_TRKS! ? trackMask([1, 5, 9, 16]) : v)));
    // back to no track for the settings on the card
    await chooseTracks(session, values, []);

    // Another view over the page: the page owns nothing, and LEVEL there does not move MIX.
    const mix = await value(PH.PH_P_MIX!);
    await tap(session, 'SETTINGS', 100);
    expect(await active(), 'a covered FX page owns no controls').toBe(0);
    await turn('LEVEL', 1, 80);
    await tap(session, 'NO', 100);
    expect(await active(), 'back in the FX view the page is on top again').not.toBe(0);
    expect(await value(PH.PH_P_MIX!), 'LEVEL in another view does not change MIX').toBe(mix);
    // A press that is down while the view is covered: its release is lost, and the next press still switches.
    await bounded(() => session.client.inputButton(session.key('PUSH A'), true));
    await advance(session, 80);
    expect(await value(PH.PH_P_FLIP!)).toBe(1);
    await tap(session, 'SETTINGS', 100);
    await bounded(() => session.client.inputButton(session.key('PUSH A'), false));
    await advance(session, 80);
    await tap(session, 'NO', 100);
    await tap(session, 'PUSH A', 80);
    expect(await value(PH.PH_P_FLIP!), 'a release lost under another view does not hold the next press back').toBe(0);

    // UP, DOWN and FUNC + FX stay the FX view's: the next effect page is not PRISM's.
    await tap(session, 'FX', 120, 'FUNC');
    expect(await word(session, debug + 28), 'FUNC + FX leaves PRISM').not.toBe(nativePage);
    expect(await active()).toBe(0);
    await mainPage(session);
    await openPrismPage(session, debug);
    expect(await value(PH.PH_P_RPTS!), 'the values are the provider\'s: they are there again').toBe(50);
    // back to a plain state for the settings on the card
    await setPrism(session, values, PH.PH_P_MIX!, 'LEVEL', 100);
    await mainPage(session);
    await bounded(() => session.expectNoFault('PRISM native page gestures'));
  });
});
