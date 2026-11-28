import { linkedSha256 } from '../../../../../../packages/sharc-rig-kit/src/place.ts';
import type { RigCase, Toml, Trace } from '../../../../../../packages/sharc-rig-kit/src/soundcheck.ts';
import type { Device } from '../../../../../../packages/sharc-rig-kit/src/spec.ts';
import { BLOCK, DEFAULTS, PrismRig, type Controls, type Signal } from '../engine-rig.ts';

function impulse(input: Toml | undefined): Signal {
  const { kind, frame, amp } = input ?? {};
  if (kind !== 'impulse' || typeof frame !== 'number' || !Number.isSafeInteger(frame) || frame < 0)
    throw new Error('PRISM quality cases need an impulse with a nonnegative integer frame');
  if (typeof amp !== 'number' || !Number.isFinite(amp) || amp <= 0 || amp > 1)
    throw new Error('PRISM quality cases need an impulse amplitude in (0, 1]');
  return (sample) => (sample === frame ? amp : 0);
}

function settings(value: unknown): Partial<Controls> {
  if (value === undefined) return {};
  if (typeof value !== 'object' || value === null || Array.isArray(value))
    throw new Error('PRISM step controls must be a table');
  const entries = Object.entries(value);
  for (const [name, setting] of entries) {
    if (!Object.hasOwn(DEFAULTS, name) || typeof setting !== typeof DEFAULTS[name as keyof Controls] ||
      (typeof setting === 'number' && !Number.isFinite(setting)))
      throw new Error(`Invalid PRISM control ${name}`);
  }
  return Object.fromEntries(entries);
}

function stereoBlock(left: Float32Array, right: Float32Array, block: number): number[] {
  const start = block * BLOCK;
  return [...left.subarray(start, start + BLOCK), ...right.subarray(start, start + BLOCK)];
}

/** Use PRISM's storage and control providers with the same FX adapter as its dedicated engine tests. */
export async function runQualityCase(_device: Device, c: RigCase): Promise<Trace> {
  const input = impulse(c.input);
  const rig = await PrismRig.open({ stores: true });
  try {
    const trace: Trace = {
      kind: 'fx',
      out: [],
      input: [],
      master: [],
      instructions: [],
      active: [],
      stepOf: [],
      failure: null,
      linkedSha256: linkedSha256(rig.fx.built),
    };
    for (const [index, step] of (c.step ?? []).entries()) {
      const blocks = step.blocks;
      if (typeof blocks !== 'number' || !Number.isSafeInteger(blocks) || blocks < 1)
        throw new Error('PRISM quality steps need a positive block count');
      rig.set(settings(step.controls));
      const take = await rig.run(blocks, input);
      for (const [block, instructions] of take.instructions.entries()) {
        trace.out.push(stereoBlock(take.left, take.right, block));
        trace.input.push(stereoBlock(take.dryLeft, take.dryRight, block));
        trace.instructions.push(instructions);
        trace.stepOf.push(index);
      }
    }
    if (!trace.out.length) throw new Error('PRISM quality cases need at least one step');
    trace.failure = rig.foreign[0] ?? null;
    return trace;
  } finally {
    await rig.close();
  }
}
