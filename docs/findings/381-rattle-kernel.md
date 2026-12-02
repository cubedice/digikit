# 381. The RATTLE kernel and its records (step 2, first version)

The first version of RATTLE's DSP side ([plan](../plans/rattle-track-fx.md) step 2): the module `core/rattle`
(`runtime/platform/rattle`), its record format, the block-boundary publish, and what it costs. Digitakt II OS 1.17, the
SHARC-only rig and the emulator with the SHARC core, 2026-12-01. Nothing here ran on hardware. Marks as in
`docs/FINDINGS.md`: every result is **[D]** unless it is marked **[O]**.

## What it is

- **Artifact.** `core/rattle`, a core module.
  - Its DSP object `build/rattle-dsp.dko.json` is placed in `dsp.l2` and committed.
  - It hooks `dsp.voice.hook.chain.after_pre_overdrive` and `after_post_overdrive` ([finding 380](380-rattle-insert-sites.md)) in `replace` mode.
  - It claims both sites, so it conflicts with `test/rattle-probe`.
  - It has no ColdFire object yet, and no seam: nothing else calls into it.
- **Records.** 16 words a track. The layout is in the header of `src/dsp/rattle.s`:
  - Head (`version << 24 | sequence`, version 1).
  - Flags: route in bit 0, cabinet in bits 1-2.
  - Mix, drive gain, bias, sag depth, and the tilt gains with OUT folded in.
  - Word 8, owner: `pattern << 8 | track`.
  - Word 15, the tail: equal to the head.
- **Publish.** The control link writes `_rt_stage`. Once a block, at the PRE call (which comes before POST in the same
  block), a staged record is copied to `_rt_rec` only when all of these hold:
  - its head equals its tail
  - it differs from the published head
  - it names its own track
  A torn, repeated or misdirected record waits. A record of any other version is absent and resolves to zero mix.
- **Per block and track.**
  - **Mix.** The target mix is the record's. It moves at most 1/15 a block (10 ms from dry to full), linearly across the
    block.
  - **Route change.** It fades to dry, switches at mix 0, and clears the filters.
  - **Cabinet change.** It runs both cabinets and crossfades them over 8 blocks.
  - **Drive.** The drive gain is the record's divided by (1 + sag depth x envelope), moved halfway toward it each block.
    The envelope is the previous block's input peak over both blocks, released by 0.97 a block, so a stereo sample's
    L and R share it.
  - **Dry tracks.** A track that is dry and settled costs a few tests and no sample loop.
- **Per voice block.** Four passes through 32-word scratch buffers, because the chain needs more live values than the 16
  data registers:
  1. Pre-emphasis `x + 0.5 (x - x1)`, two cubic stages `u (1.5 - 0.5 u^2)` on `clip(g e + b, 1)` and `clip(y + b, 1)`,
     a DC blocker at 0.995, and the peak.
  2. A 700 Hz one-pole tilt.
  3. The cabinet biquad.
  4. The blend `x + m (w - x)`.
- **Cabinets** (48 kHz):

  | Cabinet | Filter | Response |
  | --- | --- | --- |
  | OPEN | 7.5 kHz lowpass, Q 0.707 | -3.7 dB at 8 kHz |
  | BOX | 2.2 kHz lowpass, Q 2 | +6 dB at 2.2 kHz, -23.5 dB at 8 kHz |
  | RADIO | 1.8 kHz bandpass, Q 1 | -25 dB at 100 Hz, -13.6 dB at 8 kHz |

## Proof

**Rig** (`tests/kernel.rig.test.ts`, 8 tests, all pass). The hook entries are called as the chain driver calls them,
with a table of 32 block pointers.

- **Untouched when dry.** With absent records, and with a record at mix 0, every block is bit-identical. Every register
  is restored; at PRE, R7 and the flags take the displaced `R7 = PASS R5`.
- **Engaged.** An engaged track changes only its two blocks, and only at its own site. The first block stays within 0.07
  of dry, and the mix reaches 1 after 15 blocks.
- **Bounded.** At drive 60 and input amplitude 2, the output is finite and its peak stays under 2.5. A constant input
  of 0.3 is removed: mean under 0.01 after 200 blocks.
- **Sag.** At sag depth 4, a full-scale sine pulls the gain under 0.4 of the record's. 150 silent blocks bring it back
  above 0.95.
- **Cabinets.** In the shaper's linear region, against OPEN:

  | Measurement | Against OPEN |
  | --- | --- |
  | BOX at 2.2 kHz | above 1.6x |
  | BOX at 8 kHz | under 0.15 |
  | RADIO at 200 Hz | 0.118 (its bandpass is -19 dB there) |
  | RADIO at 8 kHz | under 0.4 |

- **Crossfade.** A cabinet change crossfades with no sample step over twice the steady one. A route change goes through
  dry.
- **Publish.** The rules above, case by case.

**Emulator** (`tests/rattle.device.test.ts`, passes). Modules `core/rattle` and `core/health`, records written into
`_rt_stage` through `dsp.patch`. Track 1 is the card's 220 Hz sine:

| | RMS | Third harmonic / fundamental |
| --- | --- | --- |
| dry | 0.0256 | 1.1e-5 |
| PRE, drive 12, sag 1 | 0.330 | 0.178 |
| POST, the same | 0.330 | 0.178 |
| cleared record | 0.0255 (0.06 % from dry) | 1.1e-5 |

Gain staging **[D]**: at drive 12 and OUT 0 dB, the wet signal is about 13 times (+22 dB) the dry level of this quiet
sample. The shaper saturates near 1, far above a voice's level. The makeup gain linked to DRIVE (plan, Routing and
audio) is therefore needed. It belongs in the cooking of the 7 settings into a record, which comes with the control
link.

## Cost

In the rig, 16 tracks engaged at one site cost 56,723 instructions a call. With every record absent, a call costs 1,139
instructions, the 16-track publish included. So a voice block costs **1,737 instructions**, against the plan's share of
about 1,040 cycles. The emulator and the rig count instructions, not stalls **[O]**.

Per sample, by reading the code: pass 1 has 24 instructions, pass 2 has 8, pass 3 has 11 and pass 4 has 7. None of it
is packed into multifunction instructions. Where the cost could come down **[O]**:
- **Packing.** Multiply/ALU packing, and unrolling by 2 to drop the `PASS` copies of pass 1: estimated 14 instructions.
- **Merging passes 2 and 3:** estimated 14 instructions for both.
- **Mono samples.** Both blocks are equal, so processing one and copying could halve the cost. A stereo sample's
  blocks are L and R ([finding 380](380-rattle-insert-sites.md), step 1b), so the record must say the sample is mono.
- **Silent blocks.** Skipping a silent block once the tail has decayed.

## Open **[O]**

- **The transport.** The ColdFire side of the control link. Every dsp-link window is taken, and modules do not
  `dl_send` into their own data. RATTLE needs a new window for the 16 staged records (256 words), or an owned send into
  `_rt_stage`: a core/dsp-link change.
- **Cooking.** Turning the 7 settings (DRIVE, TONE, SAG, CAB, OUT, ROUT, RAT) into a record, makeup gain included.
- **Aliasing.** Against the stock overdrive at its maximum, measured in the emulator.
- **Cost.** The reductions above, and cycles on the device.
- **Kernel details.** The listening review, the asymmetry and pre-emphasis constants, and the cabinet voicings.
