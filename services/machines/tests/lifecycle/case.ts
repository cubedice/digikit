import { expect } from 'vitest';
import { expectModuleLoad } from '../../../../tests/conformance/assert-load.ts';
import { epochOf, expectHealthyAfterNote, expectLiveJob, poolsBeforeLoad, untilPools } from '../../../../tests/conformance/lifecycle.ts';
import type { RuntimeModule } from '../../../../tests/conformance/manifests.ts';
import { fxProfile } from '@digi/regression/runtime/device-data.ts';
import { moduleArtifact } from '@digi/regression/runtime/module-artifact.ts';
import { halfword, pokeHalfword, soundWordAddress } from '@digi/regression/runtime/fx-track-ui.ts';
import type { TestRuntime } from '@digi/test-support/device/test-runtime';

/** The machines surface of a module's life on the firmware (load, init, parameter write, process, unload, reload), one function for each phase. The phases share what they must carry
 * (the pools before the load, the boot epoch, the machine's type), so `machineCase` returns them together. Per module (`expectMachineCase`): load, parameter, unload. */

/** The Sound word of the first knob of a machine page. A descriptor field lands on the same mirror index on every machine (finding 02, "mirror_index is positional": 25 for knob A). */
const KNOB_A_MIRROR = 25;
/** The raw value written: not the default of any fixture machine (127 of 127 for Sine, 32 for the Digitone II fixture). */
const WRITTEN = 0x1900;
const BASELINE = 0xffffffff;

export function machineCase(runtime: TestRuntime, module: RuntimeModule) {
  const { dk, session } = runtime;
  const device = session.options.device;
  const state: { baseline?: Record<string, number>; loaded?: Record<string, number>; types?: number[]; epoch?: number } = {};
  const knobAddress = () => soundWordAddress(session, fxProfile(device), 0, KNOB_A_MIRROR);
  const entry = async () => (await dk.modules()).find((m) => m.name === module.id);
  const publishedTypes = async () => {
    const published = await entry();
    if (module.instrument) expect(published?.rows, 'a V2 instrument has no legacy DSP voice row').toBe(0);
    else expect(published?.rows, 'the machine has a voice row').toBeGreaterThan(0);
    expect(published?.types, 'the machine has one firmware type').toHaveLength(1);
    return published!.types;
  };

  // V2 instruments register their voice with the instrument service. A machine can own its
  // controls outside the parameter table, in which case it explicitly declares zero rows.
  const claims: Record<string, number | undefined> = {
    'machines.types': 1,
    'machines.voice_rows': module.instrument ? 0 : 1,
    'machines.param_rows': module.machineParamRows?.[device],
    ...(module.instrument ? { 'instrument.rows': 1 } : {}),
  };
  const pools = Object.keys(claims);
  const claimed = (used: Record<string, number>) =>
    pools.every((id) => {
      const delta = used[id]! - state.baseline![id]!;
      // The lifecycle fixtures supply no manifest counts and must still take parameter rows.
      return claims[id] === undefined ? delta > 0 : delta === claims[id];
    });

  return {
    /** The module's file goes on the card with the debug module and the firmware restarts onto it (`expectModuleLoad`: bytes, DSP completion, no failure event). */
    async load(): Promise<void> {
      state.baseline = await poolsBeforeLoad(runtime, pools);
      await expectModuleLoad(runtime, module, moduleArtifact(device, module.id));
      state.epoch = await epochOf(runtime);
    },

    /** The firmware publishes the type in MODULES and accounts for each declared row in its owning pool. */
    async init(): Promise<void> {
      state.loaded = await untilPools(runtime, pools, claimed, `${module.id} claims machine rows ${JSON.stringify(claims)}`);
      state.types = await publishedTypes();
    },

    /** The first knob's Sound word is written in the firmware's array and the debug module's PARAM_CHANGE reports it (its baseline event first: a write before the snapshot is not logged). */
    async param(): Promise<void> {
      const events = await runtime.listen({ fromBoot: true });
      await events.until('PARAM_CHANGE', (e) => Number(e.fields.index) >>> 0 === BASELINE, { withinMs: 60_000 });
      const address = await knobAddress();
      const before = await halfword(session, address);
      expect(before, 'the written value differs from the stored one').not.toBe(WRITTEN);
      await pokeHalfword(session, address, WRITTEN);
      const change = await events.until(
        'PARAM_CHANGE',
        (e) => Number(e.fields.index) === KNOB_A_MIRROR && Number(e.fields.new) === WRITTEN,
        { withinMs: 5000 },
      );
      expect(Number(change.fields.old), 'PARAM_CHANGE carries the value before').toBe(before);
    },

    /** Under `dsp: 'link'` the DSP runs no module code: this phase asserts only that a note leaves the firmware healthy (see `expectHealthyAfterNote`). */
    async process(): Promise<void> {
      await expectHealthyAfterNote(runtime, module);
    },

    /** The module leaves MODULES and its machine rows go back to the pools (the Sound word stays: it is the user's array, not the module's). */
    async unload(): Promise<void> {
      await expectLiveJob(runtime, 'unload', module, state.epoch!);
      expect(await entry(), 'the module is not in MODULES').toBeUndefined();
      await untilPools(runtime, pools, (used) => pools.every((id) => used[id] === state.baseline![id]), `${module.id} gives its machine rows back`);
    },

    /** The module is back with its row and type and the same pools as in init. */
    async reload(): Promise<void> {
      await expectLiveJob(runtime, 'load', module, state.epoch!);
      await untilPools(runtime, pools, (used) => pools.every((id) => used[id] === state.loaded![id]), `${module.id} takes its machine rows again`);
      expect(await publishedTypes(), 'the machine keeps its type').toEqual(state.types);
    },
  };
}

/** The per-module case: load, write a parameter, unload (reload stays in the fixture suite). Run it on a runtime that has booted and holds no module. */
export async function expectMachineCase(runtime: TestRuntime, module: RuntimeModule): Promise<void> {
  const machine = machineCase(runtime, module);
  await machine.load();
  await machine.init();
  await machine.param();
  await machine.unload();
}
