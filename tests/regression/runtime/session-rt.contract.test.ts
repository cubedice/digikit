import { expect, test } from 'vitest';
import { panelRig } from '../host/panel-rig.ts';
import { sessionRt } from './session-rt.ts';

test('a borrowed session forwards held panel input in order and waits on its own clock', async () => {
  const rig = await panelRig();
  try {
    const { ui, clock } = sessionRt(rig.session);
    const before = await clock.now();
    await ui.tap('SRC', {
      held: 'FUNC',
      until: { state: async () => rig.presses(), done: (events) => events.at(-1) === `up:${rig.code('FUNC')}` },
    });
    expect(rig.presses()).toEqual([`down:${rig.code('FUNC')}`, `tap:${rig.code('SRC')}`, `up:${rig.code('FUNC')}`]);
    await ui.wait({ ms: 25, why: 'exercise the borrowed session clock' });
    expect((await clock.now()) - before).toBeGreaterThanOrEqual(25);
  } finally {
    await rig.close();
  }
});
