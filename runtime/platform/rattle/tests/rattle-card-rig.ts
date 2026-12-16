import fs from 'node:fs';
import path from 'node:path';
import { oledPng, repoRoot, type StackView } from "@digi/test-support";
import { type Session } from "@digi/test-support/device";
import { afterAll, beforeAll, expect } from 'vitest';
import { portAnchorAddress } from '@digi/regression/runtime/device-data.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { memory } from '@digi/regression/runtime/memory.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { sessionRt } from '@digi/regression/runtime/session-rt.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { cardAfter } from '@digi/regression/runtime/write-safety.ts';

const EXTENSION_PAGE = 36;
export const ENC = { DRIVE: 1, RAT: 8 } as const;
/** the store's slots (store.c): kit k track t is 16 k + t, pool Sound p is 16 * 129 + p, 8 bytes each */
export const POOL_SLOT = 16 * 129;
const KITS = 0x426532b8;
const KIT_BYTES = 0x5574;
export const LIVE_KIT = 0x80004704;
/** the firmware's working copy: the project file at arena + 0x110 (finding 374), kit k's record at + 0xae0200 + 0x5800 k */
export const WORK_KITS = 0x4099d698 + 0xae0200;
/** DigiKit's restart with the boot record writer alone (finding 40) */
export const BOOT_RECORD_ONLY = 2;
const PROJECT_SLOT = 0; // Project 001 of the seeded card.
const TEMP_SLOT = 0x80;
const DRIVE_FIRST_SECTOR = 0x2400 * 8; // +Drive preset A:001.

interface StorageProbe {
  pc: number;
  label: string;
  stack?: number;
}

interface StorageHits {
  label: string;
  count: number;
  hits: { stack: (string | null)[] }[];
}

function sawArgument(probes: StorageHits[], label: string, argument: number, value: number): boolean {
  return probes.find((probe) => probe.label === label)?.hits.some(({ stack }) => {
    const word = stack[argument];
    return word != null && Number(word) === value;
  }) ?? false;
}

interface Values {
  drive: number;
  tone: number;
  sag: number;
  cab: number;
  out: number;
  rout: number;
  rat: number;
  set: number;
}

export function cardWith<T extends { firmware: string }>(
  options: T,
  prefix: string,
  fill: (dir: string) => Promise<void>,
  selection: string[] = [],
) {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, prefix));
  beforeAll(async () => {
    const samples = liveSampleFolder('dt2');
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await fill(seed);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith(prefix)) throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  return { ...options, cardImage: () => seededCard('dt2', options.firmware, seed, { selection }) };
}

export const out = path.join(repoRoot(), 'out', 'rattle-card');
const bytes = (w: number) => [w >>> 24, (w >>> 16) & 0xff, (w >>> 8) & 0xff, w & 0xff];
const s8 = (b: number) => (b > 127 ? b - 256 : b);

/** The panel, the store and the card helpers of one emulator session. */
export function rig(session: Session, sym: (name: string) => number, tag: string) {
  const { edge, tap, turn } = acknowledgedPanel(session);
  const mem = memory(session);
  const { ui } = sessionRt(session);
  const { device, firmware } = session.options;
  const anchor = (name: string) => portAnchorAddress(device, firmware, name);
  const saveReturn = () => anchor('cf.project.site.save_exit') + 8;
  const stockStorage = async (
    probes: StorageProbe[],
    action: () => Promise<void>,
    complete: (hits: StorageHits[]) => boolean,
    message: string,
  ) => {
    await session.client.call('pc.probe.set', { keep: 16, probes });
    try {
      await action();
      await pollEmulated(
        session,
        async () => (await session.client.call<{ probes: StorageHits[] }>('pc.probe.report')).probes,
        complete,
        { emulatedMs: 15_000, message },
      );
    } finally {
      await session.client.call('pc.probe.set', { probes: [] });
    }
  };
  const saveDialogCloses = (openedFrom: StackView[]) =>
    pollEmulated(
      session,
      () => ui.stack(),
      (stack) => stack.length > 0 && stack.length <= openedFrom.length,
      { emulatedMs: 10_000, message: 'the project save dialog closes', retry: true },
    );
  let shots = 0;
  const shot = async (name: string) => {
    await waitEmulated(session, 200);
    const f = await session.client.framebufferGet({ hash: true, data: true });
    fs.writeFileSync(path.join(out, `${tag}-${String(shots++).padStart(2, '0')}-${name}.png`), oledPng(new Uint8Array(Buffer.from(f.data_b64!, 'base64')), 4));
  };
  const hold = async (modifier: string, key: string) => {
    await edge(modifier, true);
    try {
      await waitEmulated(session, 100);
      await tap(key);
    } finally {
      await edge(modifier, false);
    }
    await waitEmulated(session, 500);
  };
  const keys = async (key: string, n: number) => {
    for (let i = 0; i < n; i++) await tap(key);
  };
  const slot = async (index: number): Promise<Values> => {
    const [a, b] = await mem.words(sym('rattle_store') + 8 * index, 2);
    const [drive, tone, sag, cab] = bytes(a!);
    const [o, rout, rat, set] = bytes(b!);
    return { drive: drive!, tone: tone!, sag: sag!, cab: cab!, out: s8(o!), rout: rout!, rat: rat!, set: set! };
  };
  /** Values into a slot directly (DRIVE and RAT over the initial values): the CANOPY session sets them without the views. */
  const plant = async (index: number, drive: number, rat: number) => {
    await session.client.call('mem.cf.poke', { addr: sym('rattle_store') + 8 * index, value: ((drive << 24) | (64 << 16) | (20 << 8) | 1) >>> 0 });
    await session.client.call('mem.cf.poke', { addr: sym('rattle_store') + 8 * index + 4, value: ((rat << 8) | 1) >>> 0 });
  };
  /** A slot back to the initial values (no values), as the views leave a Sound whose seven values are the initial ones. */
  const unplant = async (index: number) => {
    await session.client.call('mem.cf.poke', { addr: sym('rattle_store') + 8 * index, value: 0 });
    await session.client.call('mem.cf.poke', { addr: sym('rattle_store') + 8 * index + 4, value: 0 });
  };
  const kitSlot = (kit: number, track: number) => slot(16 * kit + (track - 1));
  const liveKit = async () => ((await mem.cf(LIVE_KIT)) - KITS) / KIT_BYTES;
  const info = async () => {
    const w = await mem.words(sym('rattle_card_info'), 12);
    const names = ['payloads', 'payloadLoads', 'kitEntries', 'kitApplied', 'poolEntries', 'poolApplied', 'poolLeftOut', 'trailers', 'trailerReads', 'trailerLoads', 'workWrites', 'workRefusals'];
    return Object.fromEntries(names.map((n, i) => [n, w[i]!])) as Record<string, number>;
  };
  const soundLoads = async () => (await mem.words(sym('sw_info'), 1))[0]!;
  /** n bytes at any ColdFire address */
  const at = async (addr: number, n: number) => {
    const base = addr - (addr % 4);
    const words = await mem.words(base, Math.ceil((addr - base + n) / 4));
    return words.flatMap(bytes).slice(addr - base, addr - base + n);
  };
  /** the 14 bytes of a Sound record's positions 4..28 step 4 */
  const payloadOf = async (record: number) => {
    const b = await at(record + 0x24, 0x32);
    return Array.from({ length: 7 }, (_, i) => [b[8 * i]!, b[8 * i + 1]!]).flat();
  };
  const selectTrack = (n: number) => hold('TRK', `TRIG ${n}`);
  const debug = () => mem.words(sym('rattle_ui_debug'), 8);
  const extensionPage = async () => {
    for (let i = 0; i < 4 && (await debug())[6] !== EXTENSION_PAGE; i++) {
      await tap('FX');
      await waitEmulated(session, 400);
    }
    expect((await debug())[6], 'the Track FX extension page').toBe(EXTENSION_PAGE);
  };
  /** turn an encoder until the live kit's Sound of the track reaches `want` */
  const turnTo = async (encoder: number, track: number, field: keyof Values, want: number) => {
    for (let i = 0; i < 80; i++) {
      const v = await kitSlot(await liveKit(), track);
      const got = v.set ? v[field] : field === 'drive' ? 40 : 0;
      if (got === want) return;
      const far = Math.abs(want - got);
      await turn(encoder, (want > got ? 1 : -1) * (far > 12 ? 30 : far > 4 ? 8 : 2));
    }
    throw new Error(`encoder ${encoder}: ${field} did not reach ${want}`);
  };
  // the stock PRESET menu, left column: LOAD and SAVE (+Drive), MANAGE, POOL (as CANOPY's sound-transfer test drives it)
  const presetMenu = async (entry: number) => {
    await tap('PRESET');
    await waitEmulated(session, 300);
    await keys('UP', 4);
    await keys('DOWN', entry);
    await tap('YES');
    await waitEmulated(session, 600);
  };
  const leaveMenus = async () => {
    for (let i = 0; i < 3; i++) {
      await tap('NO');
      await waitEmulated(session, 250);
    }
  };
  const confirmSave = async (save: () => Promise<unknown>) => {
    await tap('YES'); // the proposed name
    await waitEmulated(session, 600);
    await save(); // YES on the tags page, then the selected destination completes.
  };
  const driveSave = async () => {
    await presetMenu(1);
    await keys('UP', 8);
    await tap('YES');
    await waitEmulated(session, 600);
    await confirmSave(() =>
      stockStorage(
        // At the instruction after the native writer's call, stack[1] is its sector argument.
        [{ pc: anchor('cf.storage.site.preset_write') + 12, label: 'preset-written', stack: 2 }],
        () => tap('YES'),
        (probes) => sawArgument(probes, 'preset-written', 1, DRIVE_FIRST_SECTOR),
        'the stock write to +Drive preset A:001 returned',
      ),
    );
    await leaveMenus();
  };
  const driveLoad = async (complete: () => Promise<unknown>) => {
    await presetMenu(0);
    await waitEmulated(session, 900);
    await keys('UP', 8);
    await tap('YES');
    await complete();
    await leaveMenus();
  };
  const poolSave = async (complete: () => Promise<unknown>) => {
    await presetMenu(3);
    await keys('UP', 8);
    await tap('RIGHT');
    await waitEmulated(session, 400);
    await tap('YES');
    await waitEmulated(session, 600);
    await confirmSave(async () => {
      await tap('YES');
      await complete();
    });
    await leaveMenus();
  };
  /** FUNC + SETTINGS, YES: the stock quick save into the project's slot and Temp */
  const projectSave = async () => {
    const open = await ui.stack();
    await hold('FUNC', 'SETTINGS');
    await waitEmulated(session, 300);
    // The return point follows the stock write. stack[2] is its project slot argument.
    await stockStorage(
      [{ pc: saveReturn(), label: 'save-return', stack: 3 }],
      () => tap('YES'),
      (probes) => sawArgument(probes, 'save-return', 2, PROJECT_SLOT) && sawArgument(probes, 'save-return', 2, TEMP_SLOT),
      'the stock project save returned after writing project 001 and Temp',
    );
    await saveDialogCloses(open);
  };
  /** SETTINGS, YES three times, YES: the stock project load of slot 001 (CANOPY's persistence test) */
  const projectLoad = async () => {
    await tap('SETTINGS');
    await waitEmulated(session, 300);
    for (let i = 0; i < 2; i++) {
      await tap('YES');
      await waitEmulated(session, 500);
    }
    // The load wrapper writes Temp, then sets even the already-current slot (finding 110).
    await stockStorage(
      [
        { pc: anchor('cf.project.site.project_load'), label: 'project-load' },
        { pc: saveReturn(), label: 'save-return', stack: 3 },
        { pc: anchor('cf.project.site.slot_set'), label: 'slot-set', stack: 2 },
      ],
      async () => {
        await tap('YES');
        await waitEmulated(session, 500);
        await tap('YES');
      },
      (probes) =>
        probes.some((probe) => probe.label === 'project-load' && probe.count > 0) &&
        sawArgument(probes, 'save-return', 2, TEMP_SLOT) &&
        sawArgument(probes, 'slot-set', 1, PROJECT_SLOT),
      'the stock project load completed for slot 001',
    );
  };
  /** FUNC + NO on the main screen: the stock reload of the pattern (sequence and kit) from Temp */
  const patternReload = () => hold('FUNC', 'NO');
  /** TRK + TRIG n + NO: the stock reload of track n's Sound from Temp */
  const soundReload = async (n: number) => {
    await edge('TRK', true);
    await edge(`TRIG ${n}`, true);
    try {
      await waitEmulated(session, 100);
      await tap('NO');
    } finally {
      await edge(`TRIG ${n}`, false);
      await edge('TRK', false);
    }
    await waitEmulated(session, 800);
  };
  return {
    edge, tap, turn, mem, shot, hold, keys, slot, plant, unplant, kitSlot, liveKit, info, soundLoads, at, payloadOf, selectTrack, extensionPage,
    turnTo, driveSave, driveLoad, poolSave, projectSave, projectLoad, patternReload, soundReload,
  };
}

/** The guest's card writes so far over the session's card: the card a fresh emulator powers up with. */
export async function savedCard(session: Session, name: string) {
  const overlay = path.join(session.runDir, `${name}.overlay.bin`);
  await session.client.call('card.overlay', { path: overlay });
  if (!session.cardPath) throw new Error('No source card');
  return { card: cardAfter(session.cardPath, overlay, path.join(session.runDir, name)), overlay };
}
