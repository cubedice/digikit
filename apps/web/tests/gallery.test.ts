// The gallery's cheap checks (the module summaries) and the patch worker's file
// names. The publication test models the CLI's flat pack output without running
// it. The tests that use the actual CLI or wasm are in gallery.wasm.test.ts.
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import assert from 'node:assert/strict';
import { parse } from 'smol-toml';
import { test, vi } from 'vitest';
import { patchedFileName } from '@digi/workbench-core/patch/patchkit-core.ts';
import { SITE_DEVICES } from '../src/data/site-devices.mjs';
import type { ShippedModule } from '../src/transfer/web-library.ts';
import { manifestFiles, root, workDir } from './support/patchkit-env.ts';

test('public module summaries are one short sentence', () => {
  for (const file of manifestFiles()) {
    const { module: m } = parse(readFileSync(file, 'utf8')) as {
      module: { id: string; category: string; summary: string };
    };
    if (m.category === 'core' || m.category === 'test') continue;
    assert.ok(m.summary.length <= 120, `${m.id}: summary is longer than 120 characters`);
    assert.ok(m.summary.endsWith('.'), `${m.id}: summary does not end with a full stop`);
  }
});

test('patched file names', () => {
  assert.equal(patchedFileName('Digitakt II', '1.17', ['core/fx']), 'Digitakt_II_OS1.17+core-fx.syx');
});

test.each(['aaa', 'zzz'])('publishing %s/shot keeps both packs and the historical shot download', async (author) => {
  const [device] = SITE_DEVICES;
  assert.ok(device);
  const name = 'shot';
  const publishedId = `digikit/${name}`;
  const repo = workDir('gallery-shared-name-');
  const out = join(repo, 'public', 'modules');
  const packs = new Map([
    [publishedId, Buffer.from('historical SHOT package')],
    [`${author}/${name}`, Buffer.from('independent SHOT package')],
  ]);

  vi.resetModules();
  vi.doMock('node:child_process', async (original) => ({
    ...(await original<typeof import('node:child_process')>()),
    execFileSync: (_program: string, args: string[]) => {
      const command = args[args.indexOf('--root') + 2];
      if (command === 'port') {
        assert.ok(args.includes('build'));
        return '';
      }
      assert.equal(command, 'pack-all');
      const outputFlag = args.indexOf('--out');
      assert.ok(outputFlag >= 0);
      const destination = args[outputFlag + 1]!;
      return args
        .slice(outputFlag + 2)
        .map((id) => {
          const bytes = packs.get(id);
          assert.ok(bytes, id);
          // The real pack-all writes all results before returning the list.
          // Two same-name modules in one batch overwrite this scratch file.
          const file = join(destination, `${name}.dkm`);
          writeFileSync(file, bytes);
          return JSON.stringify({ id, file });
        })
        .join('\n');
    },
  }));
  try {
    for (const id of packs.keys()) {
      const dir = join(repo, 'modules', 'machine', id);
      mkdirSync(dir, { recursive: true });
      writeFileSync(
        join(dir, 'module.toml'),
        `[module]
id = "${id}"
name = "SHOT"
summary = "A package fixture."
version = "0.1.0"
category = "machines"
type = "machine"
dynamic = true

[targets]
"${device}-1.17" = "supported"
`,
      );
    }
    const { shipModules } = await import('../scripts/gen-modules.mjs');
    mkdirSync(out, { recursive: true });
    const { modules }: { modules: Pick<ShippedModule, 'id' | 'devices'>[] } = shipModules(out, repo);
    assert.equal(modules.length, packs.size);
    for (const [id, bytes] of packs) {
      const file = `${device}/${id}.dkm`;
      assert.deepEqual(modules.find((m) => m.id === id)?.devices[device], {
        file,
        size: bytes.length,
        sha256: createHash('sha256').update(bytes).digest('hex'),
      });
      assert.deepEqual(readFileSync(join(out, file)), bytes);
    }
    assert.deepEqual(readFileSync(join(out, device, `${name}.dkm`)), packs.get(publishedId));
  } finally {
    vi.doUnmock('node:child_process');
    vi.resetModules();
    rmSync(repo, { recursive: true, force: true });
  }
});

test('built site (when present) carries no firmware', { skip: !existsSync(join(root, 'apps/web/dist')) }, () => {
  const walk = (d: string): string[] =>
    readdirSync(d, { withFileTypes: true }).flatMap((e) =>
      e.isDirectory() ? walk(join(d, e.name)) : [join(d, e.name)],
    );
  for (const f of walk(join(root, 'apps/web/dist'))) {
    assert.ok(!/\.(syx|snap|mstate)$/i.test(f), f);
  }
});

test('the gallery names only the devices the site offers, whatever the modules list in [targets]', async () => {
  const { modules } = await import('../src/data/modules.ts');
  const { SITE_DEVICES } = await import('../src/firmware/site-policy.ts');
  assert.ok(modules.length > 0);
  for (const m of modules) {
    for (const d of m.devices) assert.ok(SITE_DEVICES.includes(d), `${m.id} names ${d}`);
  }
});

test('adding a device to the site list is the only change the gallery needs', async () => {
  vi.resetModules();
  vi.doMock('../src/firmware/site-policy.ts', async (orig) => {
    const real = await orig<typeof import('../src/firmware/site-policy.ts')>();
    return { ...real, siteDevices: () => real.siteDevices([...real.SITE_DEVICES, 'st']) };
  });
  try {
    const { modules } = await import('../src/data/modules.ts');
    assert.ok(
      modules.some((m) => m.devices.includes('st')),
      'a module that lists the Syntakt in [targets] shows it',
    );
  } finally {
    vi.doUnmock('../src/firmware/site-policy.ts');
    vi.resetModules();
  }
});
