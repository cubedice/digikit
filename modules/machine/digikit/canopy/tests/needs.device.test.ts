import fs from 'node:fs';
import path from 'node:path';
import { repoRoot } from '@digi/test-support';
import { afterAll, beforeAll, expect, test, vi } from 'vitest';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { liveProtocol } from '@digi/regression/runtime/protocol.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { packageSymbol, prepareRuntimePlanListedOffline } from '@digi/regression/runtime/runtime-plan.ts';
import { HOST_DIR_SYMBOL, needPool, poolOf } from '@digi/dk-session';
import { instrumentSymbols } from '@digi/regression/runtime/instrument-symbols.ts';
import { waitInstrumentReady } from '@digi/regression/runtime/instrument-ready.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { moduleArtifact } from '@digi/regression/runtime/module-artifact.ts';
import { cardPortFile } from '@digi/regression/runtime/service-files.ts';
import { sessionRt } from '@digi/regression/runtime/session-rt.ts';
import { openDigikitMenu } from '@digi/regression/runtime/flows/menu.ts';
import { seedModules } from '@digi/regression/runtime/card-seed.ts';
import { claimedUnits, needsOf } from '@digi/regression/runtime/dkm.ts';
import { block } from '@digi/regression/runtime/synth.ts';

/**
 * What a load of CANOPY takes is what its file says (docs/design/digikit-dkm.md, "Needs are inferred"). CANOPY is a file of persistent
 * V2 instruments: the module and its keys stay resident, while DSP upload scratch is released at publication.
 * `patchkit needs` (the hosts' reader) and the runtime's scan (the MODULES page) read the same accounting, so the test compares the
 * needs with CAPACITY after the load and reads CANOPY's row of the page: its kind and the memory it takes.
 */
describeOn('dt2', 'CANOPY needs on the DT2', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions('dt2', { fresh: true });
  const fixtureRoot = fs.realpathSync(path.join(repoRoot(), 'out'));
  const cardSeed = fs.mkdtempSync(path.join(fixtureRoot, 'canopy-needs-card-'));
  const moduleFile = moduleArtifact('dt2', 'digikit/canopy');
  beforeAll(async () => {
    for (const name of ['1-sine220.wav', '2-sine880.wav', '3-noise.wav'])
      fs.copyFileSync(path.join(liveSampleFolder('dt2')!, name), path.join(cardSeed, name));
    await seedModules(cardSeed, 'dt2', [{ file: moduleFile, name: 'canopy.dkm', needs: ['machines', 'instrument', 'track-keyboard'] }]);
  });
  afterAll(() => {
    const owned = fs.realpathSync(cardSeed);
    if (path.dirname(owned) !== fixtureRoot || !path.basename(owned).startsWith('canopy-needs-card-'))
      throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  const h = withSession({ ...options, cardImage: () => seededCard('dt2', options.firmware, cardSeed!), dsp: 'sharc', restart: false });

  test('the load takes what the needs say, and the MODULES page shows them', { timeout: 600_000 }, async () => {
    const { session } = h;
    const artifacts = path.join(repoRoot(), 'out/canopy-needs', path.basename(session.runDir));
    fs.mkdirSync(artifacts, { recursive: true });
    const { syx, plan } = await prepareRuntimePlanListedOffline(
      session.options,
      session.runDir,
      artifacts,
      ['DKRT_BOOT', HOST_DIR_SYMBOL],
      { modules: ['core/instrument-play', 'core/track-keyboard', 'core/health'] },
    );
    await session.client.firmwareLoad({
      syx,
      base_sha256: plan.base.syx_sha256,
      start: 'auto',
      force: true,
      auto_no: true,
      card: session.cardPath,
    });
    await session.client.call('run.mode', { mode: 'free' });
    const dk = liveProtocol(session);
    expect(await dk.verifyFile('modules/canopy.dkm', fs.readFileSync(moduleFile))).toBe(true);
    await dk.select(['modules/canopy.dkm']);
    const beforeRestart = (await session.status()).epoch;
    if (typeof beforeRestart !== 'number') throw new Error('Missing pre-restart epoch');
    await dk.restart();
    await dk.waitForBoot();
    const sym = await instrumentSymbols(session, plan);
    const word = async (address: number) => {
      const value = await session.client.memPeek(address);
      if (value === null) throw new Error(`Unreadable firmware word at ${address.toString(16)}`);
      return value >>> 0;
    };
    await waitInstrumentReady(session, (name, i) => word(sym(name) + 4 * i));
    await expectRuntimeUi(session, plan, artifacts, { afterEpoch: beforeRestart, emulatedMs: 180_000 });

    // CANOPY is the only module of this boot. After publication its transfer block has been released. The arena still holds its
    // resident block and the services it needs, and the DSP area holds its image, bss and track states. Its instruments claim
    // row and track pools. The SHARC machine voice pool stays unused.
    // The services the runtime loads with it (machines; instrument, which runs the host code of core/instrument-play: docs/plans/fork-image-diet.md;
    // and track-keyboard, CANOPY's note engine)
    // take arena too: each its image block (`patchkit needs` of the packed file the card holds) and the block of its keys table (as
    // `inferred-needs.device.test.ts` of the runtime counts a provider).
    // and the port file the services resolve their firmware names from (upstream since the merge): a provider of the arena as well, counted the same way
    const services = [...['machines', 'instrument', 'track-keyboard'].map((name) => moduleArtifact('dt2', `core/services/${name}`)), cardPortFile('dt2').file];
    const [needs, ...serviceNeeds] = await needsOf([moduleFile, ...services]);
    if (!needs) throw new Error('Missing CANOPY needs');
    const provided = services.reduce(
      (sum, file, i) => sum + serviceNeeds[i]!.ARENA + block(fs.readFileSync(file).readUInt32BE(0x94)),
      0,
    );
    const capacity = await dk.capacity();
    fs.writeFileSync(path.join(artifacts, 'needs.json'), JSON.stringify({ needs, provided, capacity }, null, 2));
    const claimedPools = ['machines.types', 'machines.voice_rows', 'instrument.rows', 'instrument.tracks'];
    expect(
      {
        'core.arena': needPool(capacity, 'core.arena').used,
        'core.dsp_area': needPool(capacity, 'core.dsp_area').used,
        ...Object.fromEntries(claimedPools.map((id) => [id, poolOf(capacity, id)?.used ?? 0])),
      },
      'published CANOPY takes its resident needs after the transfer block is released',
    ).toEqual({
      'core.arena': needs.ARENA + provided,
      'core.dsp_area': needs.DSP_AREA,
      ...Object.fromEntries(claimedPools.map((id) => [id, claimedUnits(needs, id)])),
    });
    expect([
      needs.ARENA_XFER,
      claimedUnits(needs, 'machines.voice_rows'),
      claimedUnits(needs, 'instrument.rows'),
      claimedUnits(needs, 'instrument.tracks'),
    ]).toEqual([block(4096 + 2 * 512), 0, 1, 4]);
    const tracks = needPool(capacity, 'instrument.tracks');
    expect([tracks.limit, tracks.used]).toEqual([4, 4]);

    // SETTINGS > DIGIKIT > MODULES (the last row): the scan gives the file its kind and its memory, not a dash and its file size
    const { tap: key } = acknowledgedPanel(session);
    await openDigikitMenu({ ...sessionRt(session), dk });
    for (let i = 0; i < 8; i++) await key('DOWN');
    await key('YES');
    // the menu is part of the system package since the upstream merge: its rows are found through the host directory
    const loadRows = await packageSymbol(session, plan, 'MENU_LOAD');
    const loadCount = await packageSymbol(session, plan, 'MENU_LOAD_N');
    await expect.poll(() => word(loadCount), { timeout: 60_000 }).toBe(1);
    const row = Buffer.alloc(24);
    for (let k = 0; k < 24; k += 4) row.writeUInt32BE(await word(loadRows + k), k);
    // `module_text` of the menu: the name (12 columns and a space), the kind, the memory right aligned to 23 columns
    const memory = `${Math.ceil((needs.ARENA + needs.DSP_AREA) / 1024)}K`;
    expect(row.toString('latin1').split('\0')[0], 'the MODULES row of CANOPY').toBe(
      `${'CANOPY'.padEnd(13)}MACH`.padEnd(23 - memory.length) + memory,
    );
    await session.expectNoFault('CANOPY needs');
  });
});
