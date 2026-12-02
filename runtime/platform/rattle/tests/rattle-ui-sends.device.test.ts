import fs from 'node:fs';
import path from 'node:path';
import { encoder, oledPng, repoRoot, word } from '@digi/test-support';
import { describe, expect, test } from 'vitest';
import { FX, SINE } from '@digi/regression/runtime/fixtures.ts';
import { inspectFxBoot } from '@digi/regression/runtime/fx-boot-inspection.ts';
import { withPreparedFxSession } from '@digi/regression/runtime/fx-session.ts';
import { amountShown, setAmount } from '@digi/regression/runtime/fx-track-ui.ts';
import { bounded } from '@digi/regression/runtime/guest-access.ts';
import { rootsOf } from '@digi/regression/runtime/image-roots.ts';
import { REDRAW, SETTLE } from '@digi/regression/runtime/panel-waits.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { symbolsOf } from '@digi/regression/runtime/service-symbols.ts';
import type { TestRuntime } from '@digi/regression/test-runtime.ts';

// RAT on cell H of the Track FX extension page beside the send cells of the fx service (docs/plans/rattle-track-fx.md, step 3): with
// an effect on the master route (no send cell), with one send effect (cell A) and with two (A and B), and the FX view (FUNC + FX, the
// global send pages) still there. The cards are the ones of the fx service's track route test (services/fx/tests/device), with
// core/rattle in the image. Screenshots: out/rattle-ui/sends-*.png; results: out/rattle-ui/sends.json.

const routeKey = (name: string) => `fx/route/${name}`;
const masterCard = { selection: ['modules/m0.dkm', 'modules/m1.dkm'] };
const sendCard = { ...masterCard, settings: [[routeKey(FX), '01']] as [string, string][] };
const send2Card = {
  selection: ['modules/m0.dkm', 'modules/m1.dkm', 'modules/m2.dkm'],
  settings: [routeKey(FX), routeKey(`${FX}-2`)].map((key): [string, string] => [key, '01']),
};
const EXTENSION_PAGE = 36;

describe('DT2 core/rattle beside the send cells', () => {
  const context = withPreparedFxSession('dt2', 'rattle cell beside the send cells', {
    image: {
      name: 'rattle-sends',
      modules: rootsOf('rt-dynfx-rattle'),
      inventory: [SINE, FX, `${FX}-2`],
      symbols: ['DKRT_BOOT', 'fx.rows', '_dl_area', 'rows_info', 'rattle_fx', 'rattle_settings', 'rattle_ui_debug'],
      policy: 'fx-routes',
    },
    initial: 'master',
    presets: { master: masterCard, send: sendCard, send2: send2Card },
    requireAudible: false,
  });

  test('H beside no, one and two send cells, and the FX view', { timeout: 3_600_000 }, async () => {
    const out = path.join(repoRoot(), 'out', 'rattle-ui');
    fs.mkdirSync(out, { recursive: true });
    const report: Record<string, unknown> = {};
    const save = () => fs.writeFileSync(path.join(out, 'sends.json'), `${JSON.stringify(report, null, 2)}\n`);
    let first = true;
    const boot = async (preset: 'master' | 'send' | 'send2', names: string[]) => {
      const runtime = first ? context.fixture.runtime : await context.fixture.reload(context.baseline(preset));
      first = false;
      const state = await inspectFxBoot(runtime, context.plan, names, context.artifacts, `${preset}-boot`);
      context.rememberEpoch(state.epoch);
      expect(state.results).toEqual(names.map(() => 0));
      return runtime;
    };
    const shot = async (runtime: TestRuntime, name: string) => {
      await runtime.ui.wait({ ms: 150, why: REDRAW });
      const frame = await bounded(() => runtime.session.client.framebufferGet({ hash: true, data: true }));
      fs.writeFileSync(path.join(out, `${name}.png`), oledPng(new Uint8Array(Buffer.from(frame.data_b64!, 'base64')), 4));
    };
    const rat = async (runtime: TestRuntime) => ((await word(runtime.session, planSymbol(context.plan, 'rattle_settings') + 4)) >>> 8) & 0xff;
    const page = async (runtime: TestRuntime) => word(runtime.session, planSymbol(context.plan, 'rattle_ui_debug') + 24);
    /** The Track FX key's second page, its header settled to the pattern's name. */
    const pageTwo = async (runtime: TestRuntime) => {
      await runtime.ui.tap('FX', { until: { ms: 400, why: REDRAW } });
      await runtime.ui.tap('FX', { until: { ms: 400, why: REDRAW } });
      await runtime.ui.wait({ ms: 3500, why: SETTLE });
      expect(await page(runtime), 'the extension page').toBe(EXTENSION_PAGE);
    };
    /** Turn H until RAT moved past `want` (the stock encoder filter's lead-in swallows the first ticks). */
    const ratUp = async (runtime: TestRuntime, want: number) => {
      for (let i = 0; i < 40 && (await rat(runtime)) < want; i++) {
        await bounded(() => runtime.session.client.inputTurn(encoder('ENC H'), 30));
        await runtime.ui.wait({ ms: 60, why: SETTLE });
      }
      return rat(runtime);
    };
    const globalPages = async (runtime: TestRuntime, tag: string) => {
      await runtime.ui.tap('FX', { until: { ms: 600, why: REDRAW }, held: 'FUNC' });
      await shot(runtime, `sends-${tag}-fx-view`);
      await runtime.ui.tap('NO', { until: { ms: 300, why: REDRAW } });
    };
    try {
      // ---- an effect on the master route: no send cell, the page is RATTLE's alone; the fx service is the one the effect loaded
      {
        const runtime = await boot('master', [SINE, FX]);
        const sym = symbolsOf(runtime, context.plan);
        report.master = {
          sendCount: await word(runtime.session, sym('DKRT_FXP_SEND_COUNT')),
          page: await word(runtime.session, planSymbol(context.plan, 'rattle_fx') + 12),
        };
        save();
        expect(report.master).toMatchObject({ sendCount: 2, page: EXTENSION_PAGE });
        await pageTwo(runtime);
        await shot(runtime, 'sends-0-cells');
        report.masterRat = await ratUp(runtime, 30);
        await shot(runtime, 'sends-0-cells-rat-turned');
        await globalPages(runtime, 'master');
      }
      // ---- one send effect: its knob on A, RAT on H; each turns its own value
      {
        const runtime = await boot('send', [SINE, FX]);
        const { profile } = context;
        await pageTwo(runtime);
        await shot(runtime, 'sends-1-cell');
        await setAmount(runtime, profile, 'ENC A', 0, 40);
        const ratBefore = await rat(runtime);
        const ratAfter = await ratUp(runtime, 30);
        await shot(runtime, 'sends-1-cell-rat-turned');
        const send = await amountShown(runtime.session, profile, 0);
        report.send = { send, ratBefore, ratAfter };
        save();
        expect(send, 'the send amount stays 40').toBe(40);
        expect(ratAfter).toBeGreaterThanOrEqual(30);
        await globalPages(runtime, 'send');
      }
      // ---- two send effects: A and B, RAT on H
      {
        const runtime = await boot('send2', [SINE, FX, `${FX}-2`]);
        const { profile } = context;
        await pageTwo(runtime);
        await shot(runtime, 'sends-2-cells');
        await setAmount(runtime, profile, 'ENC A', 0, 40);
        await setAmount(runtime, profile, 'ENC B', 0, 30, 1);
        const ratAfter = await ratUp(runtime, 30);
        await runtime.ui.wait({ ms: 3500, why: SETTLE });
        await shot(runtime, 'sends-2-cells-rat-turned');
        const sends = [await amountShown(runtime.session, profile, 0), await amountShown(runtime.session, profile, 0, 1)];
        report.send2 = { sends, ratAfter };
        save();
        expect(sends, 'the send amounts stay').toEqual([40, 30]);
        expect(ratAfter).toBeGreaterThanOrEqual(30);
        await globalPages(runtime, 'send2');
      }
    } finally {
      save();
    }
  });
});
