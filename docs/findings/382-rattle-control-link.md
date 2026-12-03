# 382. The RATTLE control link: module buffers and cooking (step 2)

The ColdFire half of RATTLE's control link ([plan](../plans/rattle-track-fx.md) step 2), on top of the kernel of
[finding 381](381-rattle-kernel.md). It has three parts:
- a general way for a module to send data into a DSP buffer that it exports itself (core/dsp-link window 5)
- the cooking of the seven settings of a track into its record, with the makeup gain linked to DRIVE
- the image tick that sends the records

Digitakt II OS 1.17, 2026-12-01. Tested on the host, on the ColdFire and SHARC cores of the dsp-link test suite, and in
the emulator with the SHARC core. Nothing here ran on hardware. Marks as in `docs/FINDINGS.md`: every result is **[D]**
unless it is marked **[O]**.

> **Historical (2026-12-02).** This control link is gone. core/rattle's step 4e ([finding 388](388-rattle-frame-region.md))
> sends a track's values in the block frame and cooks them on the SHARC, so the window-5 link, `_rt_stage`, `src/cf/link.c`
> and the ColdFire cooking were removed there. No other module used window 5, so on the owner's word ("remove") core/dsp-link
> lost it as well: the registry `link_buffers`, `dl_send_buf`, the DSP's window-5 dispatch and its `_dl_win5_base` /
> `_dl_win5_rows` externs, and patchkit's field kind `own`. Windows 5 to 7 are refused again, as before this finding. The
> sections below describe the code as it was; the byte-order and makeup results still hold.

## Module buffers: core/dsp-link window 5 (removed)

The four windows of the link were all taken, and a module could not send into its own DSP data. Window 5 is the module
buffers:

- **Declaration.** core/dsp-link owns a registry `link_buffers` (`window = 5`, at most 32 entries). Its fields are
  `base` and `words`. A module adds an entry naming a global of its own DSP object and its size in words, at most 4096.
- **Ownership.** `base` is a field of a new kind, `own`. patchkit refuses an entry whose symbol another module exports,
  so a module can name only its own data. patchkit test `an_own_field_takes_only_a_symbol_of_the_entry_s_module` covers
  the module's own symbol, the framework's symbol and another content module's symbol.
- **ColdFire.** `dl_send_buf(buf, word, src, len, ticket)` is a tagged send into window 5. `buf` is the module's
  extern `link_buffers.<id>.index`. The destination field carries the buffer in bits 12-16 and the word in bits 0-11. The
  sender refuses what the field cannot carry with -2.
- **DSP.** The receiver looks the buffer up in the registry table (`_dl_win5_base`, `_dl_win5_rows`; a row is the byte
  address and the word count). It refuses a buffer number past the table, a row with no address, and a write past the
  buffer's end (status 3). Windows 6 and 7 are still refused. The header of a window 5 chunk has bits 29 and 30 set.
- **Byte order.** The link sends the bytes as they lie in ColdFire memory, and the DSP reads each word low byte first.
  A ColdFire sender stores its words byte-swapped. The first emulator run of core/rattle found this: the flags word
  arrived as `0x02000000`. The head word `0x01000001` reads the same either way, so it had not shown.
- **Cost.** Nothing per block. The receiver's dispatch runs only for a chunk of window 5.

Tests: `runtime/platform/dsp-link/tests/test_dsplink.py`, 116 pass.
- On the ColdFire core: the window 5 header, `dl_send_buf`'s destination and its refusals.
- On the SHARC core, per device (DT2 and DN2): the writes and refusals of window 5 inside and past two buffers.

## core/rattle on the ColdFire

- **Settings.** `RattleSettings` holds the view's seven values, the RATTLE_ON flag and the pattern: 12 bytes
  (`src/cf/rattle.h`). A writer stores a track's settings and adds 1 to its change count `rattle_gen[t]` (`rattle_set`).
  The writer only adds to the count and the tick only reads it, so no change is lost between the two.
- **The tick.** `rattle_tick` runs once per UI pass (an image tick).
  - It cooks every track whose count moved into its record.
  - It sends the span from the lowest to the highest unconfirmed track in one transfer, from the records in place.
  - A track in flight is not cooked again until its transfer ends.
  - A transfer that ends in an error goes again, and so does one whose end the tick did not see (another sender's
    transfer came after it: `dl_poll_tagged` answers -1). The DSP publishes a record only when its head and tail
    agree and its head is new, so a record that arrives twice changes nothing.
- **Cooking** (`src/cf/cook.c`):

  | Record word | From |
  | --- | --- |
  | flags | ROUT in bit 0, CAB in bits 1-2 (past 2: BOX) |
  | mix | RAT / 127 |
  | drive | 2^(8 x - 3 x^2), x = DRIVE / 127: 0 to +30 dB, the slope easing toward the top ([finding 383](383-rattle-kernel-cost-aliasing.md), option 1; first 2^(8 x), 0 to +48 dB) |
  | bias | 0.12 |
  | sag | 8 SAG / 127 |
  | tone | t = (TONE - 64) / 63, limited to -1..1. High band 2^(1.5 t) (+-9 dB), low band 2^(-t) (+-6 dB) |
  | out | OUT (-18..+6 dB) plus the makeup of the DRIVE, applied to both tone gains |
  | owner | pattern << 8 \| track |
  | pre-emphasis k (word 9) | 0.5 - 0.38 x^2: 0.5 down to 0.12 at DRIVE 127 (finding 383, option 1) |

  A track without RATTLE_ON gets a version 0 record: zero mix, its owner, nothing else.
- **Arithmetic.** Plain `float` through the ColdFire libgcc's soft float, with a 5-term series for 2^x (within 2e-4).
  A record is cooked only when a setting changes.
- **Size.** 5,014 bytes of code with the soft-float helpers, and 1,508 bytes of data (the 16 records are 1,024). No
  libc: a struct copy and a loop of stores compiled to `memcpy`/`memset` calls, which no core object has, so both are
  written out.

## Makeup gain

The wet level against DRIVE, from a host model of the shaper path (pre-emphasis, both stages with the bias, the DC
blocker; tone flat, no cabinet), with the drive curve and the pre-emphasis k of option 1 (finding 383). It uses a 220 Hz
sine, and the level is wet over dry in dB:

| Input peak | DRIVE 0 | 16 | 32 | 48 | 64 | 96 | 127 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 0.05 | +6.0 | +11.7 | +16.8 | +21.1 | +24.3 | +27.5 | +28.1 |
| 0.125 | +5.9 | +11.4 | +15.8 | +18.6 | +19.8 | +20.5 | +20.6 |
| 0.25 | +5.6 | +10.4 | +13.1 | +14.1 | +14.4 | +14.7 | +14.7 |
| 0.5 | +4.5 | +7.4 | +8.2 | +8.5 | +8.6 | +8.8 | +8.8 |

The makeup table in `src/cf/cook.c`, at DRIVE 0, 16, ..., 128, is therefore -5.6, -10.4, -13.1, -14.1, -14.4, -14.6, -14.7,
-14.7 and -14.7 dB. With the first drive curve it was -5.6, -10.6, -13.5, -14.3, -14.6, -14.7, -14.8, -14.8 and -14.9.

Past DRIVE 48 the wet level no longer follows the input. A gain linked to DRIVE alone can therefore match the dry level
at one input level only. The makeup is set for a block peak of 0.25 (-12 dBFS): minus the 0.25 row, interpolated
between the 16-step points. Louder input comes out quieter than dry and quieter input louder. The cabinets add their
own level (BOX +6 dB at 2.2 kHz).
- **[O]** Whether 0.25 is the right reference for real samples. Where full scale is at the voice block is open: the card's
  quiet sine is about 0.08 there. This is for the listening review.

## Proof

**Host** (`tests/cf.test.ts`, 9 tests pass).
- The cooked record against the formulas above, for four settings including every value past its range.
- The cleared record.
- A flat tone at every DRIVE.
- 2^x against the exact value.
- The link's cases over a fake core/dsp-link (`tests/cf_harness.c`): a span, a change held while in flight, an error, a
  stale ticket, a busy link, an invalid start, and a cleared track.

**Emulator** (`tests/rattle-link.device.test.ts`, passes; `out/rattle-link.json`). Modules `core/rattle` and
`core/health`, with `core/dsp-link` pulled in by `requires`. Settings are written into `rattle_settings[0]` and the
change count moved; everything after that is the image's own code.
- The view's initial values with RAT 127 arrive in `_rt_stage`, and the published record is the staged one (version 1,
  sequence 1, PRE, BOX, mix 1, DRIVE 40).
- Track 1, the card's 220 Hz sine:

  | | RMS | Third harmonic / fundamental |
  | --- | --- | --- |
  | dry | 0.02555 | 1.08e-5 |
  | DRIVE 40, BOX, RAT 127 | 0.04076 (+4.1 dB) | 0.0393 |
  | RAT 0 | 0.02555 (0.02 % from dry) | 1.08e-5 |

  This is with option 1's drive curve, pre-emphasis and makeup (finding 383). The first cooking gave 0.04606 (+5.1 dB)
  with a third harmonic of 0.0586. Without the makeup, finding 381 measured +22 dB at drive gain 12.
- Clearing the track publishes version 0, sequence 3.
- The counters: 3 records cooked, 3 transfers sent, 3 confirmed, none again, refused or busy.

## Open **[O]**

- **The runtime's own poll** (moot since window 5 was removed). The runtime's link queue polls the untagged state. A module transfer that starts after a
  runtime transfer has drained, but before the runtime's next poll, is read by the runtime as its own. Only a module
  transfer that fails would then fail the runtime's request, and that needs a link that has stopped anyway. A tagged
  poll in the runtime's transport would close it.
- **Pattern ownership.** The sender keeps a track's pattern in the owner word. Sending a pattern's records when the
  pattern changes belongs to the pattern storage (step 4).
- **The UI.** Nothing calls `rattle_set` yet: step 3.
- **The makeup reference.** The listening review, above.
- **Size.** Doing the soft-float arithmetic in fixed point, or cooking on the DSP at publish, would save most of the
  5 KB of code.
