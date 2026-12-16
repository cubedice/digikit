import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { afterEach, beforeEach, expect, test, vi } from 'vitest';
import { loadRuntimeModules, supportsDevice } from '../../conformance/manifests.ts';

let root: string;
beforeEach(() => {
  root = fs.mkdtempSync(path.join(os.tmpdir(), 'conformance-manifests-'));
});
afterEach(() => {
  vi.restoreAllMocks();
  fs.rmSync(root, { recursive: true, force: true });
});

function manifest(name: string, body = 'type = "machine"\ndynamic = true', directory = name): string {
  const file = path.join(root, 'modules', 'machine', 'test', directory, 'module.toml');
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, `[module]\nid = "test/${name}"\n${body}\n`);
  return file;
}

test('scoped selection reads only its manifest and does not enumerate the module tree', () => {
  const selected = manifest('own');
  const other = manifest('other');
  fs.writeFileSync(other, 'invalid TOML [');
  const read = vi.spyOn(fs, 'readFileSync');
  const scan = vi.spyOn(fs, 'readdirSync');
  const modules = loadRuntimeModules(root, { manifest: path.relative(root, selected), ids: 'test/own' });
  expect(modules).toEqual([{ id: 'test/own', type: 'machine', contract: 1, dsp: true, ports: [] }]);
  expect(read.mock.calls.map(([file]) => file)).toEqual([selected]);
  expect(scan).not.toHaveBeenCalled();
});

test('full selection and legacy ID filtering retain all runtime types and DSP modes', () => {
  manifest('machine');
  manifest('effect', 'type = "fx"\ndynamic = true');
  manifest('tool', 'type = "tool"');
  manifest('host', 'type = "machine"\nhost = true');
  manifest('static', 'type = "machine"');
  const modules = loadRuntimeModules(root);
  expect(modules.map(({ id, contract, dsp }) => [id, contract, dsp])).toEqual([
    ['test/effect', 2, true],
    ['test/host', 1, false],
    ['test/machine', 1, true],
    ['test/tool', 3, false],
  ]);
  expect(loadRuntimeModules(root, { ids: 'test/tool' })).toEqual([modules[3]]);
  expect(() => loadRuntimeModules(root, { ids: 'test/unknown' })).toThrow('unknown run-time module');
});

test('a module names the patch set its load cell boots', () => {
  manifest('own-set', 'type = "fx"\ndynamic = true\n[conformance]\npatch_set = "overloop"');
  manifest('no-set');
  const bad = manifest('bad-set', 'type = "fx"\ndynamic = true\n[conformance]\npatch_set = 1');
  expect(() => loadRuntimeModules(root)).toThrow('[conformance] patch_set must be a string');
  // the directory `manifest` wrote (upstream's layout, modules/<kind>/<author>/<name>)
  fs.rmSync(path.dirname(bad), { recursive: true });
  const modules = loadRuntimeModules(root);
  expect(modules.find((module) => module.id === 'test/own-set')?.patchSet).toBe('overloop');
  expect(modules.find((module) => module.id === 'test/no-set')).not.toHaveProperty('patchSet');
});

test('machine row counts retain explicit zeroes and distinguish the target devices', () => {
  const selected = manifest(
    'rows',
    'type = "machine"\ndynamic = true\n[uses.dt2]\n"machines.param_rows" = 0\n[uses.dn2]\n"machines.param_rows" = 4',
  );
  const [machine] = loadRuntimeModules(root, { manifest: selected });
  expect(machine?.machineParamRows).toEqual({ dt2: 0, dn2: 4 });
});

test('a V2 instrument is marked for the load cell', () => {
  manifest(
    'instrument',
    'type = "machine"\ndynamic = true\n[[machine]]\nid = "a"\n[[machine]]\nid = "b"\ninstrument = true',
  );
  manifest('legacy', 'type = "machine"\ndynamic = true\n[[machine]]\nid = "a"\ninstrument = false');
  const modules = loadRuntimeModules(root);
  expect(modules.find((module) => module.id === 'test/instrument')?.instrument).toBe(true);
  expect(modules.find((module) => module.id === 'test/legacy')).not.toHaveProperty('instrument');
});

test('full selection filters one-device modules while retaining modules with absent or empty ports', () => {
  manifest('dn2', 'type = "tool"\nports = ["dn2-1.12"]');
  manifest('dt2', 'type = "machine"\ndynamic = true\nports = ["dt2-1.17"]');
  manifest('both');
  manifest('empty', 'type = "tool"\nports = []');
  const modules = loadRuntimeModules(root);
  expect(modules.filter((module) => supportsDevice(module, 'dt2')).map((module) => module.id)).toEqual([
    'test/both',
    'test/dt2',
    'test/empty',
  ]);
  expect(modules.filter((module) => supportsDevice(module, 'dn2')).map((module) => module.id)).toEqual([
    'test/both',
    'test/dn2',
    'test/empty',
  ]);
});

test('scoped selection derives its ID and follows declared pack devices', () => {
  const selected = manifest('own', 'type = "tool"\nports = ["dn2-1.12"]');
  const [module] = loadRuntimeModules(root, { manifest: selected });
  expect(module).toMatchObject({ id: 'test/own', contract: 3, dsp: false });
  expect(supportsDevice(module!, 'dn2')).toBe(true);
  expect(supportsDevice(module!, 'dt2')).toBe(false);
  expect(supportsDevice({ ...module!, ports: [] }, 'dt2')).toBe(true);
  expect(() => loadRuntimeModules(root, { manifest: selected, ids: 'test/other' })).toThrow(
    'selected manifest declares',
  );
  expect(() => loadRuntimeModules(root, { manifest: selected, ids: 'test/own,test/other' })).toThrow(
    'selected manifest declares',
  );
});

test('scoped selection rejects missing, outside and symlink-escaped paths', () => {
  expect(() => loadRuntimeModules(root, { manifest: 'modules/missing/module.toml' })).toThrow();
  const outside = path.join(root, 'outside.toml');
  fs.writeFileSync(outside, '[module]\nid = "test/outside"\ntype = "tool"');
  expect(() => loadRuntimeModules(root, { manifest: outside })).toThrow('repository-contained');
  const selected = manifest('own');
  fs.unlinkSync(selected);
  fs.symlinkSync(outside, selected);
  expect(() => loadRuntimeModules(root, { manifest: selected })).toThrow('repository-contained');
});

test.each([
  ['type = "machine"', 'not a run-time module'],
  [
    'type = "machine"\ndynamic = true\n[uses.dt2]\n"machines.param_rows" = -1',
    'machines.param_rows must be a nonnegative integer',
  ],
  ['type = "other"\nhost = true', 'not a run-time module'],
  ['type = "tool"\nports = "dn2-1.12"', 'ports must be an array'],
  ['type = "tool"\nports = [1]', 'ports must be an array'],
])('scoped selection rejects an invalid runtime contract: %s', (body, error) => {
  const selected = manifest('own', body);
  expect(() => loadRuntimeModules(root, { manifest: selected })).toThrow(error);
});

test('scoped selection rejects malformed TOML and invalid IDs', () => {
  const selected = manifest('own');
  fs.writeFileSync(selected, '[module]\nid = "invalid"\ntype = "tool"');
  expect(() => loadRuntimeModules(root, { manifest: selected })).toThrow('invalid module id');
  fs.writeFileSync(selected, 'invalid TOML [');
  expect(() => loadRuntimeModules(root, { manifest: selected })).toThrow();
});
