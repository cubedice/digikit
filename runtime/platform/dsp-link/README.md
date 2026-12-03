# DSP link

`core/dsp-link` is a framework module: it lets the digikit runtime send bytes (DSP code and data) to the DSP while
the device runs. Nothing changes for the player. It ran on a Digitakt II (OS 1.17), where `fx/freqshift` loaded through it and ran (2026-10-30, finding 91); the Digitone II has run it in the emulator only.

## Optional V2 registration window

Window 4 (`dl_send_win(4, dst_word, buf, len)`, or the tagged and owned sends below) addresses a provider-owned registration
region. The optional SHARC symbols `_dl_irows` (aligned byte address) and
`_dl_iwords` (address of a word-count constant) define it. Both DTII and DNII receivers reject writes
without a valid provider, beyond its declared size, or when its size exceeds the
device's DSP-link area. The ordinary upload, voice and effect windows and upstream's stats control (window 3,
`_dl_stctl`) are unchanged. A transfer ACK confirms bytes only, not reset/initialization.

The window number has three bits: bits 30-31 of the chunk header word hold its low two bits, as they did for windows 0 to 3,
and bit 29 its third. Windows 0 to 3 keep bit 29 clear, so their headers are the ones a two-bit field gives; window 4 is bit
29 alone, window 5 (the module buffers, below) bits 29 and 30, and windows 6 and 7 are refused on both sides. Bit 29 was the top bit of the chunk number, which keeps 13 bits
(bits 16-28): a transfer has at most 8192 chunks, more than any device needs (7711 for the whole Digitakt II area in the
smallest chunk, 17 words with every frame provider; 6827 on the Digitone II), and the sender refuses a longer transfer
before its first chunk (`DL_E_GEOMETRY`). An older DSP side reads a window 4 chunk as a chunk number of 8192 or more, which
never matches its count of chunks taken: it ignores the chunk (the transfer times out) and never writes it into another window.
It consumes no extra frame or reply words.

The experimental `core/instrument-registry` provider exposes a query-only mailbox
on DTII. It is not enabled by default. Publication, reset completion, detachment
and matching loader tickets still require the V2 lifecycle implementation. Do not publish an instrument
on a data-transfer ACK alone.

## Module buffers (window 5)

A module sends data into a DSP buffer that it exports itself. It declares the buffer as an entry of the registry
`link_buffers` of this module:

```toml
[[entry]]
registry = "link_buffers"
id = "rattle_stage"
base = "_rt_stage"   # a global of the module's own DSP object
words = 256          # at most 4096
```

`base` is a field of kind `own`: patchkit refuses an entry whose symbol another module exports, so a module can name
only its own data. The module's ColdFire object takes the buffer's number as an extern
(`rt_stage_buf = "link_buffers.rattle_stage.index"`; the address of the extern is the number) and sends with
`dl_send_buf(buf, word, src, len, ticket)`, a tagged send into window 5. The destination carries the buffer in bits 12 to
16 and the word in bits 0 to 11, so there are at most 32 buffers of 4096 words. The ColdFire refuses what the field cannot
carry (-2). The DSP looks the buffer up in the registry's table (`_dl_win5_base`, `_dl_win5_rows`: a row of 2 words, the
buffer's byte address and its word count) and refuses a buffer number past the table or a write past the buffer's end
(status 3). The link sends the bytes as they lie in ColdFire memory and the DSP reads each word low byte first, so a ColdFire
sender stores its words that way (byte-swapped from its own order).

The link carries one transfer at a time for every sender, and the runtime's own queue (runtime/core/link) polls the
untagged state. A module should therefore send from the UI task, poll its own ticket with `dl_poll_tagged`, and send
again when the answer is -1 (a later transfer replaced its own before it saw the end) or an error. Data that arrives twice
must change nothing, as with a record whose head and tail carry its sequence. One interaction is left: when a module's
transfer starts after a runtime transfer has drained but before the runtime's next poll, the runtime reads the module's
state for its own. A module transfer that ends in an error then fails the runtime's request. That needs a link that has
stopped anyway (a timeout, or a reset).
`core/rattle` used it from finding 382 until its step 4e (finding 388), which sends its values in the frame instead; no module
uses it now.

## RATTLE's frame word and the pad (finding 388)

With `rattle_write_frame` in the image (core/rattle), `dl_tick` keeps the chunk area to 18 words in every geometry and calls it with
tail word 18 (ring byte 0x84c) and the pad halfword before the tail (frame entry 0x401, the high half of ring word 0x200), which no
stock code writes or reads. The chunk area's 18 words are CANOPY's glide frame while the link is idle and a chunk of 15 payload
words while a transfer runs (the DSP caps a chunk at 15 when `_rattle_receive` is in the image); the largest transfer is 8192
chunks of 15 words, 122,880 words. Every region from the track keyboard's onward stays where it was.

## Transfer identity and drainage

The optional V2 loader can use `dl_send_tagged(win, dst, buf, len, ticket_out)`.
Window 0 uses an L2 byte destination; windows 1..4 use word offsets. Successful
starts return zero and write a nonzero request ID. Busy returns -1; invalid
arguments or exhausted IDs return -2. Failed starts leave `ticket_out` unchanged.
Every accepted request, including legacy `dl_send` and `dl_send_win`, advances
this ID. It never wraps during a boot; exhaustion requires reboot.

`dl_poll_tagged(ticket, status)` returns -1 for a zero/stale ticket or null output
without writing the output, zero while pending, and one only when that exact
request has reached DONE or ERROR **and all END frames have drained**. Inspect
`status.state` to distinguish success from failure. A caller timeout is not proof
of drainage. Legacy `dl_poll` behavior and the status layout are unchanged.

Starts and polls must be serialized on the UI task; the frame ISR only advances
the current request. The source stays valid through transfer completion. The
new request ID is host-side bookkeeping, distinct from the small on-wire chunk
ID, and does not alter the frame format. A drained transfer confirms neither
row installation nor reset completion: V2 still needs the registry reply.
The V2 runtime coordinator is not yet wired to these entry points.

## Exclusive transaction ownership

`dl_claim(lease_out)` acquires an idle, drained code channel for one UI-task
transaction. It returns zero and a nonzero lease, -1 when owned/busy/draining,
or -2 for null output or exhausted lease IDs. Failure leaves output untouched.
Lease generations never wrap or reuse an ID within a ColdFire boot.

While leased, legacy `dl_send`, `dl_send_win` and unowned `dl_send_tagged` return
busy, including between transfers while the owner awaits a registry reply.
`dl_send_owned(lease, win, dst, buf, len, ticket_out)` requires the current lease
and returns a normal tagged request ID; `dl_poll_tagged` still proves drainage.
A zero/stale lease or null ticket output returns -2 without starting a write.
Claiming ownership does not consume a transfer ID or change the wire protocol.

`dl_release(lease)` returns zero only for the current lease after START/BUSY and
all END frames have finished. It returns -1 while undrained, -2 for zero/stale
leases. Transfer errors and timeouts never release ownership automatically.
On lost boot trust or uncertain drainage, retain ownership until whole-boot
recovery; do not release merely because the caller's deadline expired.

These calls serialize physical writes, not the runtime's entire job queue.
The future UI scheduler must finish or suspend legacy load/FX transactions before
claiming, keep their pollers paused while owned, and release only when the V2
coordinator permits it. No live coordinator binding is enabled by this API.

## Optional DTII instrument allocation

An optional `instrument_write_frame(tx_queue, entry, rec)` provider reserves 32
forward words at ring byte `0x9fc`, immediately before pattern position's 16-word
suffix at `0xa7c`. It must require `core/pattern-position` and export the matching
16-word DSP mailbox `_instrument_reply`. Without those providers the existing
allocations remain unchanged. This is transport space for the proposed V2
instrument interface, not an implemented event protocol or playable machine.

The ColdFire sender rejects an instrument provider without pattern position or
the exact DTII frame geometry before writing anything. Both sender and DSP loader
limit upload payloads to 123 words with the instrument allocation, 155 with only
pattern position, and 171 with neither. The callback runs even while uploads are
idle, may touch only its 32 data words, and must not allocate or wait. `entry` is
the first queue halfword entry; `rec` is the previous reply copy.

The DTII block tail copies `_instrument_reply` into entries 11/12 of rows 21-28
(record word offsets 465/466 through 612/613). This preserves loader ACK row 0,
diagnostics rows 1-12 and Overloop rows 13-20. No such allocation exists on DNII.
The pinned DTII driver passes the complete requested reply length to `memcpy`;
the test checks its actual instruction bytes. This is static copy-path evidence,
not a live DMA or hardware proof. Component tests execute the production CF
sender and SHARC writer/loader, checking allocation bounds and unchanged words
outside the reservation. Live coexistence and the event protocol remain open.

- Firmware: Digitakt II 1.17 and Digitone II 1.12 (the same anchor rules on both).
- What it adds: a hook on the ColdFire's per-block frame sender (to put a chunk in the unused end of the frame) and a hook
  at the end of the DSP's block handler (to take the chunk, copy it into a reserved area of free L2 (512 KiB on the Digitakt II, 320 KiB on the Digitone II), and
  acknowledge). The ColdFire interface is `dl_send(dst_l2, buf, len)`, `dl_send_win(win, dst_word, buf, len)` (window 1: the voices registry of
  `core/dsp-voice`, window 2: the effect rows of `core/fx`, one word at a time, window 3: the stats control words, only the runtime sends them,
  window 4: optional V2 registration data, window 5: the module buffers through `dl_send_buf`) and `dl_poll(status)` (C ABI).
- Speed: about 960 KB/s on the Digitakt II and 72 KB/s on the Digitone II; with no transfer it costs the DSP about 90
  instructions per block (about 0.04 % of a block's cycles: 24 for the link itself, 23 to pin and restore M5, M6, L2 and L3, 43 for
  the diagnostic words below and the record addresses; findings 45 and 48).
- Diagnostics (the fault table): `int dl_diag(u32 *out, u32 n)` (ColdFire C ABI, optional link) returns the DSP's diagnostic words of the last
  block, 32 words (24 before runtime 0.5.3, 17 before runtime 5), or a negative number when there are none (-1: no record address in the image;
  -2: the reply carries no diagnostic block, or the DSP has stopped writing it). The link fills the table in every image, with or without
  `core/dsp-voice`; the words of a site that is not in the image stay 0. The words travel in the DSP's reply record, two per slot row (rows 1 to 16, bytes
  +0x44 and +0x48 of the row, the entries 11 and 12 that no DSP code writes); the exact offsets are in `src/dsp/dsp-link.inc`, and
  `tools/patchkit/pk_ctxprobe.py` reads them in the emulator. The record has 32 rows, so no row is added; on the Digitone II these bytes are samples of
  the effect buses (finding 31), and rows 13 to 16 add four to the twelve used before. Layout:

  | word | content |
  | --- | --- |
  | 0 | `0xD1A6` in the low half, the word count (32) in the high half |
  | 1 | blocks that ran the link's hook (a heartbeat of the block handler) |
  | 2 | blocks that reached `core/dsp-voice`'s hook (its heartbeat) |
  | 3-8 | M5, M6, M7, M13, M14, M15 |
  | 9-13 | I6, I7, B7, L7, MODE1 |
  | 14 | the voice site's `last`, the breadcrumb: stage in bits 0-7, voice (0-31) in bits 8-15, machine type in bits 16-31 |
  | 15 | dispatches to registered machine types since the start |
  | 16 | routines that returned (15 minus 16 is 1 while a routine runs; a core stopped inside one leaves it at 1) |
  | 17 | the guard of `core/dsp-voice` (finding 51): faults counted so far (low 16 bits) \| kind of the last fault << 16 (1 Inf or NaN, 2 over the level bound) \| machine types disabled << 24 |
  | 18 | type \| voice << 16 of the last fault |
  | 19-22 | the eight machine parameter words of that call (clamped, as the routine saw them), knob 2k in the low half, knob 2k + 1 in the high half of word 19 + k |
  | 23 | the machine type the guard disabled last |
  | 24 | the effect site's `last` (`core/fx`): stage (4 the core is about to call the module, 5 it returned), site << 8 (2 master route, 3 send route), the row's byte offset in the effect table << 16 |
  | 25 | the module step: what the last module call of the block stored into `_dk_step` (`DK_STEP`); the sites clear `_dk_step` right before each call into a module, the tail copies it |
  | 26-27 | module calls of the master route and of the send route |
  | 28 | effect faults (low 16 bits) \| the row of the last fault (byte offset + 1) << 16 |
  | 29-30 | the addresses of this block's reply record and of the one before |
  | 31 | the effect row switched off last (byte offset + 1) |

  Who reads the words: the runtime core keeps the heartbeat (1, 2), the breadcrumbs (14, 24, 25) and the raw log of the block; the machine-registry owner logs words 17 to 23 and the effect-registry owner words 28 and 31 (`DspPart::diag`); the layout is this file's.

  Words 3-13 are the registers as the firmware left them at the first voice of the block, before the wrapper pins anything. A frozen heartbeat is a halted
  core. The breadcrumb names the step of a machine's path that `core/dsp-voice` reached last: 1 hook entered (every voice; the type is not known yet and
  the field is 0), 2 type registered, 3 stock path taken for a type of 7 or more that no module registered, 4 routine about to be called, 5 routine returned,
  6 the odd voice's copy done, 7 epilogue done. The wrapper writes it into the reply record at once (both reply records, header and dispatch count with it),
  not only at the end of the block, so that it is there when the core stops inside a routine and never reaches the block's end: the DMA that sends the record
  does not need the core (finding 48). The effect site (word 24) is written the same way. On the Digitone II the voice wrapper
  writes only the stages 4 and 5 (the slot is the voice) and words 15 to 23 are 0 (the dispatch counts and the guard belong to the Digitakt II wrapper; the
  Digitone II wrapper only scans rows of the new size).
  The module step (word 25): `core/dyndsp` exports `_dk_step`, a 32-bit DM word of this module. A module stores its step there. The sites that call modules
  (`core/fx`, `core/dsp-voice`) clear `_dk_step` right before each call into a module, so a step belongs to the call that stored it. The block tail (`src/dsp/dsp-link.inc`)
  copies `_dk_step` into word 25 of the record of the block, after all module calls of the block, and clears it again. So every record carries the step of its block
  (the last module call that stored one; 0 when the last module stored nothing or no module ran), 1500 words a second. The tail also gives each site the address
  of `_dk_step` (`_fx_rec[2]`, `_dv_rec[2]`; 0 until the first block with the link), because the sites do not depend on this module.
  A step stored in a call that stops the DSP is lost with the core: the record of a stopped DSP carries the step of the last block that ended (finding 77).
  **[D]** Why the first design lost the word (emulator, DN2 1.12, 2026-10-31, `test/step-beacon` with `digikit/probe`, `docs/findings/101-module-step-word-on-hardware.md`).
  The two reply records alternate, one per block, and the ColdFire reads a record while the next block runs: the record that the tail filled at the end of block B is
  read after the hooks of block B + 1 have run. The sites cleared word 25 in both records before each module call (`_fx_rec`, `_dv_rec` hold the record of block B and
  the one before), so the clear in block B + 1 removed the step that the tail had just copied into the record of block B. The old scheme (the runtime pointed the module's stores at
  word 25 of one fixed record, the older of the two, `patch_steps`) worked only because the module stored after the clear, into that record, and only every second record has that
  address. With the clear taken out of the records (the experiment: the mark did not clear, the tail copied the static word) the module's words arrived in every block, so the static
  word, the relocation of the import (the store in the module image held the address of `_dk_step`) and the tail copy were right all along. On a Digitakt II (OS 1.17) the clear also
  ran while the reply DMA was sending the record, and 3995 of 4000 words were 0 there.
  Order of events in one block **[D]** (read in the images): the effect hooks run before the tail in the same block. DT2 1.17: the handler `0x1c75d8` calls the orchestrator
  `0x1c2b24` at `0x1c771e` and the function `0x1c74cd` (hook site `0x1c75c1`) at `0x1c7756`; the orchestrator calls the master hook site `0x1c80f2` at `0x1c311f` and the send hook
  site `0x1c207b` at `0x1c3099`. DN2 1.12: handler `0x1c9e76`, orchestrator `0x1c2712` at `0x1c9fbc`, tail function `0x1c9d6b` at `0x1c9ff4`; effect sites `0x1c244d` (call
  `0x1c307b`) and `0x1c1f1e` (call `0x1c305d`).
- Per-block callback: `dk_dsp_link_set_tick(dl, cb)` (an import for modules, `requires core/dsp-link`; without the module it returns DK_E_MISSING) sets one
  function, `void cb(const volatile u16 *rec)`, that `dl_tick` calls every block in the block interrupt, before the transfer code, with the copy of the
  previous reply record (diagnostic word j: see `dl_diag`). NULL is off and costs one pointer test per block. The callback must be a short C function with
  no allocation and no logging, and its module clears it in `fini`; the runtime also clears it after a `fini` when it points into the module
  (`dl_tick_cb_drop`).
- Limits: the destination must lie in the module's area (`_dl_area`); the DSP code that runs from it must be linked for
  that address or relocated by the runtime (`docs/design/digikit-dkm.md`, "DSP section"). The emulator does not model the DSP caches, so the cache invalidate after the last chunk has not run on
  a device.

Design, measurements and open points: [docs/findings/31-dsp-link.md](../../../docs/findings/31-dsp-link.md) and, for the windows and
the wider chunk header, [docs/findings/32-runtime-dsp-machines.md](../../../docs/findings/32-runtime-dsp-machines.md). Proof:
`uv run python -m tools.patchkit.pk_dsplink proof --device dt2|dn2`; tests: `tests/test_dsplink.py`.


## DSP reset revocation

The DTII reset hook calls `dl_reset_begin` with interrupts masked. Before the
link has ever issued a request or lease this is a no-op. After use it permanently
revokes the sender for that CF boot: no new claim/send/release succeeds, the
source and lease remain retained, and tagged polls remain unresolved (BUSY,
error 102). Old ACKs cannot convert the request to a drained completion.
The periodic frame hook now returns before the stock sender, preventing DMA
rearming. Direct sender ticks still clear sideband magic. The DTII reset callback
also disables eDMA requests 28/29 and sets DSPI2 HALT. A bounded 65,536-poll wait
requires SPI TXRXS and both DMA START/ACTIVE bits to clear, rejecting linked or
scatter/gather descriptors, before flushing both FIFOs. A timeout retains HALT
and suppresses subsequent DSP reset release. Neither outcome releases ownership
or resumes V2 admission; whole-device restart is required.

`dl_reset_hw` records eight words: result (0 unused, 1 stopped, 2 timed out), poll
count, initial MCR/SR/RX-CSR/TX-CSR, final SR, and combined final DMA status. The
register sequence follows MCF54418RM rev 5 chapters 19/40. Processor tests verify
success and timeout decisions; physical validation uses the explicit
`test/dsp-reset-probe` service and `tools.device.dsp_reset_probe`. The probe is
read-only unless RSET is sent, and leaves the DSP reset asserted after testing.
The hook covers the identified DTII GPIO helper, not every possible reset source.
