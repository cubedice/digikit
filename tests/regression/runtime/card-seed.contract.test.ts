import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { afterEach, beforeEach, expect, test, vi } from 'vitest';
import { putServices, seedModules, seedServices } from './card-seed.ts';
import { moduleArtifact } from './module-artifact.ts';
import { cardPortFile } from './service-files.ts';

vi.mock('./module-artifact.ts', () => ({ moduleArtifact: vi.fn() }));
vi.mock('./service-files.ts', async (original) => ({
  ...(await original<typeof import('./service-files.ts')>()),
  cardPortFile: vi.fn(),
}));

let folder: string;
function source(name: string, content: string) {
  const file = path.join(folder, name);
  fs.writeFileSync(file, content);
  return file;
}
const onCard = (name: string) => fs.readFileSync(path.join(folder, 'digikit', name), 'utf8');

beforeEach(() => {
  folder = fs.mkdtempSync(path.join(os.tmpdir(), 'seed-services-'));
  vi.mocked(moduleArtifact).mockImplementation((_device, id) => source(`${path.basename(id)}.dks`, id));
  vi.mocked(cardPortFile).mockReturnValue({ name: 'ports/test.dkport', file: source('test.dkport', 'port') });
});
afterEach(() => {
  fs.rmSync(folder, { recursive: true, force: true });
  vi.resetAllMocks();
});

test('a packed service list overrides explicit fallback needs and copies each shared service once', async () => {
  const file = source('one.dkm', 'one');
  source('one.services.json', JSON.stringify({ service: 'machines', module_id: 'core/services/machines' }));
  const names = await seedModules(folder, 'dt2', [
    { file, name: 'preset.dkm', needs: ['ignored'] },
    { file: source('two.dkm', 'two'), needs: ['machines', 'instrument'] },
  ]);
  expect(names).toEqual(['instrument', 'machines']);
  expect(moduleArtifact).toHaveBeenCalledTimes(2);
  expect(onCard('modules/preset.dkm')).toBe('one');
  expect(onCard('services/instrument.dks')).toBe('core/services/instrument');
  expect(onCard('services/machines.dks')).toBe('core/services/machines');
  expect(onCard('ports/test.dkport')).toBe('port');
});

test('a module with no services declaration is refused, while an image-only service can be seeded separately', async () => {
  await expect(seedModules(folder, 'dt2', [{ file: source('loose.dkm', 'data') }])).rejects.toThrow(
    'name its services',
  );
  await seedServices(folder, 'dt2', ['track-keyboard']);
  expect(onCard('services/track-keyboard.dks')).toBe('core/services/track-keyboard');
  expect(onCard('ports/test.dkport')).toBe('port');
});

test('a failed service readback stops the upload before the next service', async () => {
  const operations: string[] = [];
  const dk = {
    put: async (name: string) => {
      operations.push('put ' + name);
    },
    verifyFile: async (name: string, bytes: Uint8Array) => {
      operations.push('verify ' + name + ' ' + Buffer.from(bytes).toString());
      return name.endsWith('.dkport');
    },
  };
  await expect(putServices(dk, 'dt2', ['instrument', 'relay'])).rejects.toThrow('services/instrument.dks differs');
  expect(operations).toEqual([
    'put ports/test.dkport',
    'verify ports/test.dkport port',
    'put services/instrument.dks',
    'verify services/instrument.dks core/services/instrument',
  ]);
});
