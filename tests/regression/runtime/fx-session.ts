import { type Device, renderShots, resolveInputs } from '@digi/test-support';
import { aggregate } from '../aggregate-error.ts';
import { record } from './artifacts.ts';
import { evidence, evidenceCollector, type RequireAudible } from './fx-evidence.ts';
import { fxProfile, type FxProfile } from './device-data.ts';
import { expectSafetyReport } from './lifetime-safety.ts';
import { runtimeRig } from './rig/runtime-rig.ts';
import type { FxCardPreset as RigFxCardPreset } from '@digi/test-support/rig/fx-card-preset';
import { FIRMWARE } from './devices.ts';
import { sampleWav } from './fixtures.ts';
import type { SafetyPolicy } from './write-safety.ts';

export type { FxProfile };
export interface FxCardPreset extends Omit<RigFxCardPreset, 'project'> {
  /** Include a stock project bound to a reference sample on this card. */
  seedProject?: boolean;
}
// The helpers moved to files of their own; importers still reach them here.
export { dropsService } from './fx-service-drop.ts';
export { drainInputs } from './input-drain.ts';
export { shot } from './fx-shot.ts';
export { readTextRows } from './text-rows.ts';
export { withPausedFxProtocol } from './paused-fx-protocol.ts';
export { inspectFxBoot } from './fx-boot-inspection.ts';
export { selectSine } from './sine-selection.ts';

export interface PreparedFxSessionOptions {
  image: {
    name: string;
    modules: string[];
    inventory: string[];
    symbols: string[];
    policy: SafetyPolicy;
  };
  initial: string;
  /** Accept an absent fresh-card verification report, while rejecting explicit failure. */
  usedCard?: boolean;
  presets: Record<string, FxCardPreset>;
  requireAudible?: RequireAudible;
  /** Emulated time the daemon may wait for a busy UI task at boot. */
  stallMs?: number;
  /**
   * `'link'` for a test whose assertions read only what the ColdFire wrote into DSP memory (rows, images) and never audio, frames or a word the DSP
   * writes; the default `'sharc'` runs the effects.
   */
  dsp?: 'sharc' | 'link';
}

/** One exact image/plan/write-watch policy per owned fixture. Independent cards reload in the same daemon. */
export function withPreparedFxSession(device: Device, scope: string, config: PreparedFxSessionOptions) {
  if (!Object.hasOwn(config.presets, config.initial)) throw new Error(`unknown initial route preset ${config.initial}`);
  const { inventory, modules, symbols, policy } = config.image;
  if (policy !== 'default' && policy !== 'settings' && policy !== 'fx-kit' && policy !== 'fx-routes')
    throw new Error('prepared FX image requires an explicit safety policy');
  const presets = Object.fromEntries(
    Object.entries(config.presets).map(([tag, { seedProject, ...preset }]) => [
      tag,
      {
        ...preset,
        ...(seedProject ? { project: { syx: resolveInputs(device, FIRMWARE[device]).syx, sample: sampleWav(1) } } : {}),
      },
    ]),
  );
  let profile: FxProfile;
  const parts = () => reusable.parts();
  const rig = runtimeRig(device, scope, {
    image: { kind: 'listed', roots: modules, symbols: [...symbols, 'DKRT_MEM'] },
    dsp: config.dsp ?? 'sharc', // effects run on the DSP unless the test reads only the ColdFire's writes
    relaxFs: config.usedCard,
    stallMs: config.stallMs,
    cards: {
      presets,
      inventory: { modules: inventory, kind: 'fx-route-preset', pinImage: true },
      initialPreset: config.initial,
    },
    safety: { policy },
    evidence: {
      caseEnd: (runtime, tag) => collectEvidence(runtime, tag),
      afterClose: async () => {
        const { artifacts, watch } = parts();
        const results = await Promise.allSettled([
          (async () => expectSafetyReport(watch!.afterClose()))(),
          (async () => record(artifacts, 'rendered-shots', renderShots(artifacts)))(),
        ]);
        const errors = results.filter((result) => result.status === 'rejected').map((result) => result.reason);
        if (errors.length === 1) throw errors[0];
        if (errors.length > 1) throw aggregate(errors, 'route lifetime safety and screenshot rendering failed');
      },
    },
  });
  const collectEvidence = evidenceCollector(config, () => parts().artifacts, rig.overlays, rig.rememberEpoch, evidence);
  const reusable = rig.reusable({
    afterPrepare: ({ artifacts }) => {
      profile = fxProfile(device);
      record(artifacts, 'profile', profile);
    },
  });
  return {
    fixture: reusable.fixture,
    get plan() {
      return parts().prepared!.plan;
    },
    get artifacts() {
      return parts().artifacts;
    },
    get profile() {
      return profile;
    },
    get slots() {
      return profile.fx_slots;
    },
    get sendSlots() {
      return profile.send_slots;
    },
    baseline: reusable.baseline,
    rememberEpoch: rig.rememberEpoch,
    evidence: collectEvidence,
  };
}
