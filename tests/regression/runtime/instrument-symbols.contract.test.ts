import fs from 'node:fs';
import path from 'node:path';
import { expect, test, vi } from 'vitest';
import { panelRig } from '../host/panel-rig.ts';
import { readLoadTable } from './addrmap.ts';
import { instrumentSymbols } from './instrument-symbols.ts';
import { rememberShipMap, type RuntimePlan } from './runtime-plan.ts';
import { serviceMapPath } from './service-files.ts';

vi.mock('./addrmap.ts', () => ({ readLoadTable: vi.fn() }));
vi.mock('./service-files.ts', () => ({ serviceMapPath: vi.fn() }));

test('a new boot relocates instrument state but leaves image and DSP symbols in the plan', async () => {
  const rig = await panelRig();
  try {
    const plan: RuntimePlan = {
      base: { device: 'dn2', version: 'fake', syx_sha256: '' },
      modules: [],
      output: null,
      symbols: { 'image:ip_control': 10, 'image:ip_sa_info': 20, 'dsp:_iv_input': 30 },
    };
    rememberShipMap(plan, 'fixture.plan.json');
    const file = path.join(rig.daemon.runDir, 'instrument.addrmap.json');
    fs.writeFileSync(
      file,
      JSON.stringify({
        entries: [
          { cpu: 'cf', addr: 40, name: 'ip_control' },
          { cpu: 'sharc', addr: 80, name: '_iv_input' },
        ],
      }),
    );
    vi.mocked(serviceMapPath).mockReturnValue(file);
    const loaded = (base: number) => [{ id: 'core/services/instrument', base, size: 128, fini: 0 }];
    vi.mocked(readLoadTable).mockResolvedValueOnce(loaded(1000)).mockResolvedValueOnce(loaded(3000));
    const first = await instrumentSymbols(rig.session, plan, 0);
    const second = await instrumentSymbols(rig.session, plan, 0);
    expect(first('ip_control')).toBe(1040);
    expect(second('ip_control')).toBe(3040);
    expect(second('ip_sa_info')).toBe(20);
    expect(second('_iv_input')).toBe(30);
    expect(() => second('missing')).toThrow('0 addresses in the plan');
  } finally {
    await rig.close();
  }
});
