import fs from 'node:fs';
import path from 'node:path';
import { oledPng, repoRoot } from "@digi/test-support";
import { type Session } from "@digi/test-support/device";
import { afterAll, beforeAll, expect } from 'vitest';
import { seedServices } from '@digi/regression/runtime/card-seed.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { memory } from '@digi/regression/runtime/memory.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { waitEmulated } from '@digi/regression/runtime/port-compat.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { planSymbol, type PreparedRuntimePlan } from '@digi/regression/runtime/runtime-plan.ts';
import { prepareRuntimePlanModulesOffline } from '@digi/regression/runtime/runtime-plan-modules.ts';
import { cardAfter } from '@digi/regression/runtime/write-safety.ts';
import { LANE_INDEX, lockDecode, type Locks } from './lock-codes.ts';

// The rig of RATTLE's parameter-lock device tests (docs/plans/rattle-track-fx.md step 4f, finding 389): the rattle-locks-*.device.test.ts
// files, which Nx runs in parallel. Each file boots its own emulator and seeds the state its sections need with the panel actions of
// the sections that made it (seedHeld, liveRecord), as the one file they were split from did in a row.

/** The device of these tests: the DTII 1.17 addresses below are its. */
export const DEVICE = 'dt2' as const;
export const SCHEDULED = 0x4316501c;
export const PATTERNS = 0x41776cb8;
export const PATTERN_BYTES = 0x1db8c;
export const LOCKS = 0x17e50;
export const LIVE_KIT = 0x80004704;
const KITS = 0x426532b8;
const KIT_BYTES = 0x5574;
/** the firmware's working copy: pattern k's record at the arena + 0x310 + k * 0x15c00 (finding 374) */
export const WORK_RECORDS = 0x4099d588 + 0x310;
export const RECORD_BYTES = 0x15c00;
export const RECORD_LOCKS = 0x10a04;
export const RECORD_TAIL = 0x15acc;
export const OVER = 67;
const EXTENSION_PAGE = 36;
const TRACK_FX_PAGE = 12;
export const ENC = { DRIVE: 1, TONE: 2, RAT: 8, OVER: 2, LEVEL: 9 } as const;
export const BOOT_RECORD_ONLY = 2;
/** the TX frame word whose low half is OVER of `track` (its track page at 0x80005348 + 0x60 t, indices 64..68 at + 0x130) */
export const TX_WORD = (track: number) => 0x80005348 + 0x60 * track + 0x134;

export const out = path.join(repoRoot(), 'out', 'rattle-locks');
const bytes = (w: number) => [w >>> 24, (w >>> 16) & 0xff, (w >>> 8) & 0xff, w & 0xff];
export const s16 = (v: number) => ((v & 0xffff) << 16) >> 16;
/** RATTLE's frame update (finding 388): the word and the pad halfword */
export const update = (w: number, p: number) => ({
  track: w & 15,
  rat: (w >>> 4) & 127,
  sag: (w >>> 11) & 127,
  tone: (w >>> 18) & 127,
  drive: w >>> 25,
  step: (p >>> 7) & 1,
});

export interface Hit {
  n: number;
  icount: number;
  words?: (string | null)[];
}

/** The results of one file: out/rattle-locks/<name>.json, written after each section. */
export function results(name: string) {
  fs.mkdirSync(out, { recursive: true });
  const report: Record<string, unknown> = {};
  const save = () => fs.writeFileSync(path.join(out, `${name}.json`), `${JSON.stringify(report, null, 2)}\n`);
  return { report, save };
}

/** A card of the live sample folder with the service files `services`, built at describe level (before `withSession`). */
export function locksCard<T extends { firmware: string }>(options: T, prefix: string, services: string[]) {
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, prefix));
  beforeAll(async () => {
    const samples = liveSampleFolder(DEVICE);
    if (samples) fs.cpSync(samples, seed, { recursive: true });
    await seedServices(seed, DEVICE, services);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith(prefix)) throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  return { ...options, cardImage: () => seededCard(DEVICE, options.firmware, seed) };
}

/** The image of the plain-track files (core/rattle with its dependencies) loaded on the session's card, the runtime's UI up. */
export async function bootLocks(session: Session): Promise<{ image: PreparedRuntimePlan; sym: (name: string) => number }> {
  const image = await prepareRuntimePlanModulesOffline(session.options, session.runDir, session.runDir, ['DKRT_BOOT', 'DKRT_SAVE_MODE'], {
    modules: ['core/rattle', 'core/pattern-position', 'core/health'],
  });
  await session.client.firmwareLoad({ syx: image.syx, base_sha256: image.plan.base.syx_sha256, start: 'auto', force: true, auto_no: true, card: session.cardPath });
  await session.client.call('run.mode', { mode: 'free' });
  await expectRuntimeUi(session, image.plan, session.runDir);
  return { image, sym: (name: string) => planSymbol(image.plan, name) };
}

/** The guest's card writes so far over the session's card: the card a fresh emulator powers up with. */
export async function savedCard(session: Session, name: string) {
  const overlay = path.join(session.runDir, `${name}.overlay.bin`);
  await session.client.call('card.overlay', { path: overlay });
  if (!session.cardPath) throw new Error('No source card');
  return cardAfter(session.cardPath, overlay, path.join(session.runDir, name));
}

export type Rig = ReturnType<typeof rig>;

/** The panel, the lanes and the store of one session. */
export function rig(session: Session, sym: (name: string) => number, tag: string) {
  const { edge, tap, turn } = acknowledgedPanel(session);
  const mem = memory(session);
  let shots = 0;
  const shot = async (name: string) => {
    await waitEmulated(session, 200);
    const f = await session.client.framebufferGet({ hash: true, data: true });
    fs.writeFileSync(path.join(out, `${tag}-${String(shots++).padStart(2, '0')}-${name}.png`), oledPng(new Uint8Array(Buffer.from(f.data_b64!, 'base64')), 4));
  };
  const at = async (addr: number, n: number) => {
    const base = addr - (addr % 4);
    const words = await mem.words(base, Math.ceil((addr - base + n) / 4));
    return words.flatMap(bytes).slice(addr - base, addr - base + n);
  };
  const held = async (key: string, fn: () => Promise<void>) => {
    await edge(key, true);
    try {
      await waitEmulated(session, 100);
      await fn();
    } finally {
      await edge(key, false);
    }
    await waitEmulated(session, 300);
  };
  const hold = (modifier: string, key: string) => held(modifier, () => tap(key));
  const selectTrack = (n: number) => hold('TRK', `TRIG ${n}`);
  const pattern = async () => mem.cf(SCHEDULED);
  /** the lanes of the pattern in RAM: the map, the headers and the values */
  const lanesOf = async (p?: number) => {
    const base = (p ?? (await pattern())) + LOCKS;
    const raw = await at(base, 0x5510 + 16 * 128);
    const lane = (track: number, index: number) => {
      const v = raw[0x50a0 + 71 * track + index]!;
      return v === 0xff ? -1 : v;
    };
    const value = (l: number, step: number) => s16((raw[l * 0x102 + 2 + 2 * step]! << 8) | raw[l * 0x102 + 3 + 2 * step]!);
    const header = (l: number) => [raw[l * 0x102]!, raw[l * 0x102 + 1]!];
    const count = (track: number, step: number) => raw[0x5510 + 128 * track + step]!;
    const locks = (track: number, step: number): Locks => {
      const all: Locks = {};
      LANE_INDEX.forEach((index, k) => {
        const l = lane(track, index);
        if (l >= 0) Object.assign(all, lockDecode(k, value(l, step)) ?? {});
      });
      return all;
    };
    const used = () => Array.from({ length: 80 }, (_, l) => header(l)).filter((h) => h[0] !== 0xff).length;
    return { base, lane, value, header, count, locks, used };
  };
  const slot = async (index: number) => {
    const [a, b] = await mem.words(sym('rattle_store') + 8 * index, 2);
    const [drive, tone, sag, cab] = bytes(a!);
    const [o, rout, rat, set] = bytes(b!);
    return { drive: drive!, tone: tone!, sag: sag!, cab: cab!, out: o! > 127 ? o! - 256 : o!, rout: rout!, rat: rat!, set: set! };
  };
  const liveKit = async () => ((await mem.cf(LIVE_KIT)) - KITS) / KIT_BYTES;
  const kitSlot = async (track: number) => slot(16 * (await liveKit()) + (track - 1));
  const info = async () => {
    const w = await mem.words(sym('rattle_lock_info'), 14);
    const names = ['entries', 'entryLanes', 'loads', 'rebuilt', 'dropped', 'edits', 'refused', 'rollbacks', 'dueLocks', 'snapshots', 'oneLane', 'allLanes', 'entryRefused', 'workMarks'];
    return Object.fromEntries(names.map((n, i) => [n, w[i]!])) as Record<string, number>;
  };
  const debug = () => mem.words(sym('rattle_ui_debug'), 8);
  /** the FX key's view on its first page (the stock Track FX page, code 12) or its extension page (36); rattle_ui_debug[6] is the page
   * of the FX view RATTLE saw last */
  const page = async (extension: boolean) => {
    const want = extension ? EXTENSION_PAGE : TRACK_FX_PAGE;
    for (let i = 0; i < 4 && (await debug())[6] !== want; i++) {
      await tap('FX');
      await waitEmulated(session, 500);
    }
    expect((await debug())[6], extension ? 'the extension page' : 'the Track FX page').toBe(want);
  };
  /** RATTLE's locks of one step (0-based) of a track (0-based), read lightly: the track's lane map and three values */
  const stepLocks = async (track: number, step: number): Promise<Locks> => {
    const base = (await pattern()) + LOCKS;
    const map = await at(base + 0x50a0 + 71 * track, 71);
    const all: Locks = {};
    for (const [k, index] of LANE_INDEX.entries()) {
      const lane = map[index]!;
      if (lane === 0xff) continue;
      const v = await at(base + lane * 0x102 + 2 + 2 * step, 2);
      Object.assign(all, lockDecode(k, s16((v[0]! << 8) | v[1]!)) ?? {});
    }
    return all;
  };
  /** turn an encoder with `steps` held until the lock of `field` on the first of them reaches `want`. The stock encoder filter swallows
   * a lone burst after idle (its lead-in), so each step of the loop turns twice in a row. */
  const lockTo = async (track: number, steps: number[], encoder: number, field: keyof Locks, want: number) => {
    const keys = steps.map((s) => `TRIG ${s}`);
    for (const k of keys) await edge(k, true);
    try {
      await waitEmulated(session, 100);
      for (let i = 0; i < 60; i++) {
        const got = (await stepLocks(track - 1, steps[0]! - 1))[field];
        if (got === want) return;
        const from = got ?? (field === 'drive' ? 40 : field === 'tone' ? 64 : 0);
        const far = Math.abs(want - from);
        const detents = (want > from ? 1 : -1) * (far > 12 ? 20 : far > 4 ? 6 : 1);
        await turn(encoder, detents);
        await turn(encoder, detents);
      }
      throw new Error(`encoder ${encoder}: the lock of ${field} did not reach ${want}`);
    } finally {
      for (const k of keys.reverse()) await edge(k, false);
      await waitEmulated(session, 300);
    }
  };
  /** A01's record in the working copy: RATTLE's lanes as unused entries, the track keyboard's stream (the tail's payload, then the
   * payloads of the unused entries in their order) with its typed entries, RTLK's lane count, the ids of track 1's entries */
  const work = async () => {
    const rec = WORK_RECORDS;
    const entries = await at(rec + RECORD_LOCKS, 80 * 0x102);
    const tail = await at(rec + RECORD_TAIL, RECORD_BYTES - RECORD_TAIL);
    const header = (i: number) => [entries[i * 0x102]!, entries[i * 0x102 + 1]!];
    const stream: number[] = tail.slice(6);
    for (let i = 0; i < 80; i++) if (header(i)[0] === 0xff && header(i)[1] === 0xff) stream.push(...entries.slice(i * 0x102 + 2, i * 0x102 + 0x102));
    const tkr1 = String.fromCharCode(...tail.slice(0, 4)) === 'TKR1';
    let pos = (tail[4]! << 8) | tail[5]!;
    const tags: string[] = [];
    let rtlk: number[] | null = null;
    while (tkr1 && pos + 6 <= stream.length && stream[pos]) {
      const tag = String.fromCharCode(...stream.slice(pos, pos + 4));
      const n = (stream[pos + 4]! << 8) | stream[pos + 5]!;
      tags.push(tag);
      if (tag === 'RTLK') rtlk = stream.slice(pos + 6, pos + 6 + n);
      pos += 6 + n;
    }
    const track1 = Array.from({ length: 80 }, (_, i) => header(i)).filter((h) => h[1] === 0).map((h) => h[0]);
    return { tkr1, tags, rtlkLanes: rtlk ? rtlk[1] : 0, track1Ids: track1, unused: Array.from({ length: 80 }, (_, i) => header(i)).filter((h) => h[0] === 0xff).length };
  };
  return { edge, tap, turn, mem, shot, at, held, hold, selectTrack, pattern, lanesOf, stepLocks, slot, kitSlot, liveKit, info, debug, page, lockTo, work };
}

// ---- the panel actions that make the locks the sections check (rattle-locks-held.device.test.ts checks each as it makes it)

/** Trigs on steps 1, 5, 9 and 13 of track 1 on the Track FX page (grid recording stays on), then step 5: a stock OVER lock (the
 * control) and RAT 100 by a held turn of H on the extension page. */
export async function lockStep5(r: Rig) {
  await r.page(false);
  await r.tap('RECORD');
  for (const s of [1, 5, 9, 13]) await r.tap(`TRIG ${s}`);
  await r.held('TRIG 5', async () => {
    for (let i = 0; i < 3; i++) await r.turn(ENC.OVER, 30);
  });
  await r.page(true);
  await r.lockTo(1, [5], ENC.RAT, 'rat', 100);
}

/** A trigless lock trig on step 3 (FUNC + TRIG) with DRIVE 100 in the detail view (a click of H opens it); returns
 * rattle_ui_debug[3], the detail views opened, read before the turn. */
export async function triglessStep3(r: Rig, session: Session) {
  await r.hold('FUNC', 'TRIG 3');
  await r.tap('PUSH H');
  await waitEmulated(session, 300);
  const opened = (await r.debug())[3]!;
  await r.lockTo(1, [3], ENC.DRIVE, 'drive', 100);
  return opened;
}

/** Steps 9 and 13 held together take TONE 10. */
export const tone9and13 = (r: Rig) => r.lockTo(1, [9, 13], ENC.TONE, 'tone', 10);

/** An encoder press with step 13 held clears its TONE. */
export const clear13 = (r: Rig) => r.held('TRIG 13', () => r.tap('PUSH B'));

/** All of the above on a fresh boot, the detail view closed and grid recording off after, as rattle-locks-held leaves them: track 1
 * has RAT 100 and OVER on step 5, DRIVE 100 on step 3 (trigless), TONE 10 on step 9. */
export async function seedHeld(r: Rig, session: Session) {
  await r.tap('NO');
  await r.selectTrack(1);
  expect(await r.pattern(), 'A01').toBe(PATTERNS);
  await lockStep5(r);
  await triglessStep3(r, session);
  await tone9and13(r);
  await clear13(r);
  await r.tap('NO');
  await r.tap('RECORD');
  const lanes = await r.lanesOf();
  expect({ s5: lanes.locks(0, 4), s3: lanes.locks(0, 2), s9: lanes.locks(0, 8), s13: lanes.locks(0, 12) }, 'the seeded locks').toEqual({
    s5: { rat: 100 },
    s3: { drive: 100 },
    s9: { tone: 10 },
    s13: {},
  });
}

/** Live recording on track 3 (trigs on the odd steps): stock OVER and RATTLE's RAT turned while RECORD + PLAY runs; track 3 stays
 * selected. What it recorded: OVER's Sound value and track 3's RATTLE values before and after, the steps with an OVER lock and with a
 * RAT lock, the RAT locks. */
export async function liveRecord(r: Rig, session: Session) {
  await r.selectTrack(3);
  await r.tap('RECORD');
  for (let s = 1; s <= 15; s += 2) await r.tap(`TRIG ${s}`);
  await r.tap('RECORD');
  const sound3 = async () => {
    const kit = await r.mem.cf(LIVE_KIT);
    const b = await r.at(kit + 0x34 + 2 * 0x450 + 0x14 + 2 * OVER, 2);
    return { over: s16((b[0]! << 8) | b[1]!), rattle: await r.kitSlot(3) };
  };
  const before = await sound3();
  await r.page(false);
  await r.hold('RECORD', 'PLAY');
  await waitEmulated(session, 800);
  for (let i = 0; i < 5; i++) {
    await r.turn(ENC.OVER, 6);
    await waitEmulated(session, 160);
  }
  await r.page(true);
  for (let i = 0; i < 8; i++) {
    await r.turn(ENC.RAT, 6);
    await waitEmulated(session, 160);
  }
  await r.tap('STOP');
  await waitEmulated(session, 300);
  const lanes = await r.lanesOf();
  const overLane3 = lanes.lane(2, OVER);
  const overSteps = overLane3 < 0 ? [] : Array.from({ length: 16 }, (_, s) => s).filter((s) => lanes.value(overLane3, s) >= 0);
  const ratSteps = Array.from({ length: 16 }, (_, s) => s).filter((s) => lanes.locks(2, s).rat !== undefined);
  return { before, after: await sound3(), overSteps, ratSteps, rats: ratSteps.map((s) => lanes.locks(2, s).rat) };
}
