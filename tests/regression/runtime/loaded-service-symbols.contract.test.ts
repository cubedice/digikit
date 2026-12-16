import { afterEach, expect, test, vi } from 'vitest';
import { MS } from '@digi/test-support';
import { panelRig } from '../host/panel-rig.ts';
import { loadedServiceSymbols } from './loaded-service-symbols.ts';
import type { RuntimePlan } from './runtime-plan.ts';
import { serviceMapEntries, serviceSymbols } from './service-symbols.ts';

vi.mock('./service-symbols.ts', () => ({ serviceSymbols: vi.fn(), serviceMapEntries: vi.fn() }));

const plan: RuntimePlan = {
  base: { device: 'dn2', version: 'fake', syx_sha256: '' },
  modules: [],
  output: null,
  symbols: { 'image:shared': 0, 'image:onlyInPlan': 9 },
};
let rig: Awaited<ReturnType<typeof panelRig>> | undefined;
afterEach(async () => {
  await rig?.close();
  rig = undefined;
  vi.resetAllMocks();
});

test('a missing service waits for its load, then the first matching service wins over the image', async () => {
  rig = await panelRig();
  const { daemon, session } = rig;
  const at = daemon.elapsed;
  vi.mocked(serviceMapEntries).mockImplementation(
    (_device, name) =>
      new Map([
        [name, 0],
        ['shared', 4],
      ]),
  );
  vi.mocked(serviceSymbols)
    .mockRejectedValueOnce(new Error('service first is not in the load table'))
    .mockResolvedValueOnce((name) => (name === 'shared' ? 104 : 100))
    .mockResolvedValueOnce((name) => (name === 'shared' ? 204 : 200));
  const symbol = await loadedServiceSymbols(session, plan, ['first', 'second'], 1);
  expect([symbol('first'), symbol('second'), symbol('shared'), symbol('onlyInPlan')]).toEqual([100, 200, 104, 9]);
  expect(vi.mocked(serviceSymbols).mock.calls.map((call) => call[2])).toEqual(['first', 'first', 'second']);
  expect(daemon.elapsed - at).toBeGreaterThanOrEqual(500 * MS);
});

test('missing address maps fail immediately and an absent service stops after the allowed retries', async () => {
  rig = await panelRig();
  const { session } = rig;
  vi.mocked(serviceSymbols).mockRejectedValueOnce(new Error('no address map for image'));
  await expect(loadedServiceSymbols(session, plan, ['first'])).rejects.toThrow('no address map');
  expect(serviceSymbols).toHaveBeenCalledTimes(1);
  vi.mocked(serviceSymbols).mockClear().mockRejectedValue(new Error('first is not in the load table'));
  await expect(loadedServiceSymbols(session, plan, ['first'], 1)).rejects.toThrow('first is not in the load table');
  expect(serviceSymbols).toHaveBeenCalledTimes(2);
});
