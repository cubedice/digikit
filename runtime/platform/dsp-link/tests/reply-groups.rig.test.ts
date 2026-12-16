/**
 * The fourteen shared reply cells in the block tail of core/dsp-link on the DTII, on the SHARC-only rig (finding 399). A
 * copy of the reply on the device can hold rows 17 to 20 of one block and rows 29 to 31 of another, so every reply in the
 * cells stays the same for a group of four beats (LS_WIRE_HOLD): Overloop's carrier (loop-status.inc, dk_loop.inc) is
 * latched in the first block of each group and sent the same in all four; RELAY's control snapshot (relay-status.inc)
 * takes beats 12 to 15 of each sixteen, latched in beat 12, and a file transfer's reply the groups that PRISM, Overloop and
 * the snapshot leave it.
 *
 * The rig calls `_dl_hook` as the stock block handler reaches it (see dsp-stats.rig.test.ts): I4 the reply record, R2 the
 * record's first word, I6 the handler's frame whose word -3 points to the receive ring (empty here). PRISM's own reply
 * (`_phrase_reply`) is not linked: with PRISM on, its beats keep Overloop's carrier here.
 */
import path from 'node:path';
import { describe, expect, it } from 'vitest';
import {
  DATA_BASE,
  CODE_BASE,
  ROOT,
  SW_ALIAS_BASE,
  STOCK_BP,
  assembleSource,
  link,
  nw,
  openRig,
  placeData,
  sharcIncludeDirs,
  type CallResult,
  type Op,
  type RigPort,
} from '@digi/sharc-rig-kit';

const MOD = path.join(ROOT, 'runtime/platform/dsp-link');
const [REC, RING, FRAME, DVDIAG, FXDIAG, DVREC, FXREC, STATUS, RELAY_STATUS, REQUEST, RESPONSE, PHRASE_INFO] = [
  0x20090000, 0x20092000, 0x20093800, 0x20094000, 0x20094100, 0x20094200, 0x20094210, 0x20094300, 0x20094400, 0x20094500,
  0x20094600, 0x20094700,
];
/** The fourteen cells in the reply record, in words (OVL3 order: magic, words 1 to 6, the check, words 8 to 13). */
const CELLS = [381, 382, 402, 403, 423, 424, 444, 445, 633, 634, 654, 655, 675, 676];
const LS_MAGIC_VALUE = 0x4f564c31;
const LS_WIRE_MAGIC = 0x4f564c33;
const RELAY_CONTROL = 0x524c5932;
const RELAY_REQUEST = 0x524c5831;
const RELAY_TRANSFER = 0x524c5832;
const SENTINEL = 0xdeadbeef;
const NOTHING = CELLS.map(() => SENTINEL);
const u32 = (n: number): number => n >>> 0;

/** The engine's status of the block with beat BEAT (16 words; words 7, 14 and 15 zero). */
const status = (beat: number): number[] =>
  Array.from({ length: 16 }, (_, j) => (j === 0 ? LS_MAGIC_VALUE : j === 7 || j > 13 ? 0 : u32(0x01000000 * j + 0x100 * beat)));
/** The OVL3 carrier of a status: its words 1 to 6 and 8 to 13, the check rotated left by 5 from the magic. */
function carrier(words: number[]): number[] {
  let check = LS_WIRE_MAGIC;
  for (let j = 1; j < 14; j++) if (j !== 7) check = u32(((check << 5) | (check >>> 27)) ^ words[j]!);
  return [LS_WIRE_MAGIC, ...words.slice(1, 7), check, ...words.slice(8, 14)];
}
/** RELAY's control snapshot as its engine writes it in the block with beat BEAT (the words are the link's to copy). */
const control = (beat: number): number[] => [RELAY_CONTROL, ...Array.from({ length: 13 }, (_, j) => u32(0x5100_0000 + 0x100 * beat + j))];
/** The pinned response of a file transfer. */
const response = [RELAY_TRANSFER, ...Array.from({ length: 13 }, (_, j) => 0x7700 + j)];

function build(prism: boolean) {
  const object = assembleSource(path.join(MOD, 'src/dsp/dt2.s'), sharcIncludeDirs(MOD), (t) =>
    t.replace(/\.PKBSS _dl_area, DL_AREA_BYTES;/, '.PKBSS _dl_area, 4096;'),
  );
  const layout = placeData([object], DATA_BASE);
  const externs: Record<string, number> = {
    _dl_back: STOCK_BP,
    _dl_win1_base: 0,
    _dl_win1_rows: 0,
    _dl_win2_base: 0,
    _dl_win2_rows: 0,
    _dv_diag: DVDIAG,
    _dv_rec: DVREC,
    _fx_diag: FXDIAG,
    _fx_rec: FXREC,
    _dl_tail_chain: 0,
    _dk_rec: 0,
    _dl_irows: 0,
    _dl_iwords: 0,
    _pattern_position_info: 0,
    _loop_ui_status: STATUS,
    _instrument_reply: 0,
    _iv_lock_stage: 0,
    _phrase_control_info: prism ? PHRASE_INFO : 0,
    _phrase_reply: 0,
    _relay_status: RELAY_STATUS,
    _relay_request: REQUEST,
    _relay_response: RESPONSE,
    _tk_pool_receive: 0,
    _tk_pool_quiet_reply: 0,
    _rattle_receive: 0,
    ...layout.data,
  };
  const linked = link(object, CODE_BASE, externs);
  return { linked, data: layout.data, inits: layout.inits, hook: linked.symbols._dl_hook! };
}

class Tail {
  private port!: RigPort;
  private readonly pending: Op[] = [];
  readonly b: ReturnType<typeof build>;
  private constructor(b: ReturnType<typeof build>) {
    this.b = b;
  }

  static async open(b: ReturnType<typeof build>): Promise<Tail> {
    const tail = new Tail(b);
    const poke: [number, number][] = [];
    for (const init of b.inits) {
      const view = new DataView(init.bytes.buffer, init.bytes.byteOffset, init.bytes.byteLength);
      for (let k = 0; k < init.bytes.length / 4; k++)
        poke.push([nw(init.address) + k, init.bss ? 0xffffffff : view.getUint32(4 * k, true)]);
    }
    for (const [base, words] of [
      [REC, 0x800],
      [RING, 0x400],
      [FRAME, 8],
      [DVDIAG, 32],
      [FXDIAG, 8],
      [DVREC, 4],
      [FXREC, 4],
      [STATUS, 16],
      [RELAY_STATUS, 16],
      [REQUEST, 16],
      [RESPONSE, 16],
      [PHRASE_INFO, 64],
    ] as const)
      for (let k = 0; k < words; k++) poke.push([nw(base) + k, 0]);
    // PRISM's enable word (PH_C_ENABLED), read only when the build links PHRASE_INFO
    poke.push([nw(PHRASE_INFO) + 4, 1]);
    const { port } = await openRig({
      return_sw: 0xb9f100,
      breaks: [STOCK_BP],
      code: [{ address: SW_ALIAS_BASE + 2 * b.linked.baseSw, hex: b.linked.codeBoot }],
      ops: [{ poke }],
    });
    tail.port = port;
    return tail;
  }

  close = (): Promise<void> => this.port.close();
  /** WORDS from the normal-word address AT. */
  pokeWords(at: number, words: number[]): void {
    const last = this.pending.at(-1);
    const pairs = words.map((w, k) => [at + k, u32(w)] as [number, number]);
    if (last && 'poke' in last) last.poke.push(...pairs);
    else this.pending.push({ poke: pairs });
  }
  poke = (address: number, words: number[]): void => this.pokeWords(nw(address), words);
  sym = (name: string): number => this.b.data[name]!;

  /**
   * One block: the cells set to a sentinel first. Returns the beat after the block, the cells it left and the header of
   * RELAY's mailbox after it.
   */
  async block(): Promise<{ beat: number; cells: number[]; relayHeader: number }> {
    for (const c of CELLS) this.pokeWords(nw(REC) + c, [SENTINEL]);
    this.pokeWords(nw(FRAME) - 3, [RING]);
    const regs = { I4: REC, I6: FRAME, I7: FRAME, R2: 0, R1: 0, M5: 0, M6: 1, L2: 0, L3: 0 };
    const reads: [number, number][] = [
      [nw(this.sym('_dl_beat')), 1],
      ...CELLS.map((c) => [nw(REC) + c, 1] as [number, number]),
      [nw(RELAY_STATUS), 1],
    ];
    const [res] = (await this.port.run([
      ...this.pending.splice(0),
      { call: { pc: this.b.hook, regs, max_steps: 5000, reads, read_regs: [] } },
    ])) as [CallResult];
    expect(res.halt, 'the tail returns to the block handler').toBe('breakpoint');
    expect(res.final_pc).toBe(STOCK_BP);
    const words = res.reads.map((w) => w[0] ?? 0);
    return { beat: words[0]!, cells: words.slice(1, 15), relayHeader: words[15]! };
  }
}

describe("Overloop's carrier in the block tail on DT2", () => {
  const built = build(false);

  it('is latched in the first block of each group of four beats and sent the same in all four', async () => {
    const tail = await Tail.open(built);
    try {
      let latched: number[] | null = null;
      for (let k = 0; k < 40; k++) {
        // the engine's status changes every block; at beats 12 to 15 it does not publish at the latch, at beats 25 and
        // 26 it stops after the latch
        const beat = k + 1;
        const words = status(beat);
        if ((beat >= 12 && beat < 16) || beat === 25 || beat === 26) words[0] = 0;
        tail.poke(STATUS, words);
        const got = await tail.block();
        expect(got.beat, 'the beat moves once a block').toBe(beat);
        if (beat % 4 === 0) latched = words[0] === LS_MAGIC_VALUE ? carrier(words) : null;
        expect(got.cells, `beat ${beat}`).toEqual(latched ?? NOTHING);
      }
    } finally {
      await tail.close();
    }
  });
});

describe.each([
  { prism: false, quiet: [28] },
  { prism: true, quiet: [28, 76] },
])("RELAY's replies in the block tail on DT2 (PRISM on: $prism)", ({ prism, quiet }) => {
  const built = build(prism);
  // A file transfer from beat 36 to 95; Overloop's engine does not publish at the latches of beats 32 and 48; RELAY's
  // engine does not publish at QUIET (beat 28 without a transfer, and with PRISM beat 76, the turn of the transfer that
  // latches a snapshot).
  const TRANSFER = [36, 96];
  const loopQuiet = [32, 48];

  it('holds the control snapshot in beats 12 to 15, one turn in four during a transfer, and gives the transfer the rest', async () => {
    const tail = await Tail.open(built);
    try {
      let loop: number[] | null = null;
      let relay: number[] | null = null;
      const seen = { control: 0, transfer: 0, loop: 0 };
      for (let k = 0; k < 96; k++) {
        const beat = k + 1;
        const transfer = beat >= TRANSFER[0]! && beat < TRANSFER[1]!;
        if (beat === TRANSFER[0]) {
          tail.poke(RESPONSE, response);
          tail.poke(REQUEST, [RELAY_REQUEST]);
        }
        if (beat === TRANSFER[1]) tail.poke(REQUEST, [0]);
        const words = status(beat);
        if (loopQuiet.includes(beat)) words[0] = 0;
        tail.poke(STATUS, words);
        const snapshot = quiet.includes(beat) ? control(beat).map((w, j) => (j ? w : 0)) : control(beat);
        tail.poke(RELAY_STATUS, snapshot);
        const got = await tail.block();
        expect(got.beat, 'the beat moves once a block').toBe(beat);

        const slot = beat & 15;
        const group = slot >> 2;
        if (slot % 4 === 0) loop = words[0] === LS_MAGIC_VALUE ? carrier(words) : null;
        let took = false;
        if (slot === 12) {
          relay = null;
          if ((!transfer || ((beat >> 4) & 3) === 0) && snapshot[0] === RELAY_CONTROL) {
            relay = snapshot;
            took = true;
          }
        }
        const rest = transfer ? response : NOTHING;
        const expected: number[] =
          group === 0
            ? (loop ?? rest)
            : group === 1
              ? prism || !transfer
                ? (loop ?? NOTHING)
                : response
              : group === 2
                ? transfer
                  ? response
                  : (loop ?? NOTHING)
                : (relay ?? (transfer ? response : (loop ?? NOTHING)));
        expect(got.cells, `beat ${beat}`).toEqual(expected);
        // the latch clears the mailbox's header: the engine starts its next waveform window
        expect(got.relayHeader, `beat ${beat}: RELAY's mailbox header`).toBe(took ? 0 : snapshot[0]);
        if (expected === relay) seen.control++;
        else if (expected === response) seen.transfer++;
        else if (expected === loop) seen.loop++;
      }
      // the cases the beats above pass through: snapshots in beats 12 to 15 and (without PRISM) 76 to 79
      expect(seen.control).toBe(prism ? 4 : 8);
      expect(seen.transfer).toBeGreaterThan(prism ? 24 : 40);
      expect(seen.loop).toBeGreaterThan(20);
    } finally {
      await tail.close();
    }
  });
});
