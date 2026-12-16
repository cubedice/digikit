import { afterEach, expect, test } from 'vitest';
import { MS } from '@digi/test-support';
import { panelRig } from '../host/panel-rig.ts';
import { openDigikitMenu, tap, waitEmulatedFrames } from './port-compat.ts';

let rig: Awaited<ReturnType<typeof panelRig>> | undefined;
afterEach(async () => {
  await rig?.close();
  rig = undefined;
});

test('a panel tap releases after the hold and completes after the requested settling time', async () => {
  rig = await panelRig();
  const { daemon, session } = rig;
  const start = daemon.elapsed;
  const edges: [boolean, number][] = [];
  await tap(session, async (down) => edges.push([down, (daemon.elapsed - start) / MS]), 40, 60);
  expect(edges).toEqual([
    [true, 0],
    [false, 40],
  ]);
  expect(daemon.elapsed - start).toBe(100 * MS);
  await waitEmulatedFrames(session, 45);
  expect(daemon.elapsed - start).toBe(130 * MS);
});

test('even a failed press sends its release and stops before the next step', async () => {
  rig = await panelRig();
  const edges: boolean[] = [];
  await expect(
    tap(
      rig.session,
      async (down) => {
        edges.push(down);
        if (down) throw new Error('input rejected');
      },
      50,
    ),
  ).rejects.toThrow('input rejected');
  expect(edges).toEqual([true, false]);
});

test('menu checkpoints bracket confirmation of the ninth settings item', async () => {
  const trace: string[] = [];
  await openDigikitMenu(
    async (key) => {
      trace.push(key);
    },
    async (label) => {
      trace.push(label);
    },
  );
  expect(trace).toEqual(['NO', 'SETTINGS', ...Array(8).fill('DOWN'), 'settings-ninth-row', 'YES', 'digikit-main']);
});
