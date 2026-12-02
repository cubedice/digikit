# 383. The RATTLE kernel: cost and aliasing

The second version of RATTLE's DSP kernel (`core/rattle`, `runtime/platform/rattle/src/dsp/rattle.s`; the first is
[finding 381](381-rattle-kernel.md)): what it costs against the plan's share of about 1,040 cycles a voice block
([plan](../plans/rattle-track-fx.md), DSP budget), and how much it aliases against the stock overdrive. Digitakt II OS 1.17,
the SHARC-only rig and the emulator with the SHARC core, 2026-12-01. Nothing here ran on hardware. Marks as in
`docs/FINDINGS.md`: every result is **[D]** unless it is marked **[O]**.

## What changed

The records, the publish and the behaviour of finding 381 are unchanged; the work is reorganised.

- **SIMD over the two blocks.** A track's two voice blocks are the two lanes of SIMD: PEx carries block 2t, PEy block 2t + 1.
  - Pass 0 copies the input into pairs, `_rt_xb`.
  - Passes 1 to 3 run on the pairs: one instruction does both blocks.
  - Pass 5 writes the mix back into the two blocks.
  The filter state of the two blocks is kept as pairs, state words 8 to 23 (the layout is in the header of `rattle.s`).
- **The stages at sqrt(0.5) scale.** With u' = sqrt(0.5) u, the stage u (1.5 - 0.5 u^2) is u' (1.5 - u'^2): one multiply
  fewer per stage. The pre-emphasis, the drive and the bias fold into G1 = 1.5 sqrt(0.5) g, G2 = -0.5 sqrt(0.5) g and
  B = sqrt(0.5) b; the clip is at sqrt(0.5). The DC blocker and the tilt run at that scale, and sqrt(2) folds into the tilt
  gains. The DC blocker moved from pass 1 into pass 2, beside the tilt.
- **No forward stalls in the loops.** On the SHARC+ a float result read by the next instruction costs a cycle
  (`tools/sharc_dev/sharc_timing.py`, FLOAT_FORWARD). Passes 1 to 3 are software pipelined so that no instruction does:
  - pass 1 runs over three pairs: the products of pair i, the first stage of pair i - 1 and the second of pair i - 2;
    11 instructions a pair
  - pass 2 (DC blocker and tilt): 6 instructions a pair
  - pass 3 (cabinet, transposed direct form II): 6 instructions a pair
- **Registers.** The scan of the 16 tracks uses only R1-R4, I0, I1 and I3. The first track with work saves everything else,
  once a call: R0-R15 with S0-S15 as SIMD pairs, the DAG registers it uses, MODE1, the stickies and LCNTR. It then sets
  RND32 and clears TRUNC, ALUSAT and both broadcasts.
- **Skips.** A silent block is left as it is once its filters have decayed: every input word 0, the filters of both blocks
  under 1e-7 and no crossfade. A mix settled at full copies the wet pairs instead of mixing.
- **Mono samples.** At PRE, a mono sample's two blocks are bit-identical. In the emulator this held in all 16 captures
  (tracks 1 and 2, both cards of the aliasing test, every drive), 32 of 32 samples each. One earlier capture, on a card of
  four samples, read 1 of 32 equal and was not repeated **[O]**. With SIMD, processing one block and copying it saves
  nothing: both blocks already cost one pass.

## Proof

**Rig** (`tests/kernel.rig.test.ts`, 10 tests, all pass).
- The eight tests of finding 381 pass with their thresholds unchanged, except the cost test (below) and an idle call now
  being held under 600 instructions instead of 1,600.
- **Against a model.** `tests/kernel-model.ts` is a float32 model of an engaged track, operation for operation in the
  kernel's order. Over 214 blocks the kernel stays within 2e-5 of it, on both blocks of a stereo track:
  - ramps, sag and a bias
  - a cabinet change with its crossfade
  - a partial mix
  - 160 silent blocks, which the kernel leaves as they are once its filters have decayed
  - the sound coming back
- **Registers.** After an engaged call at POST, every register is restored: R0-R15, S0-S15, the I, L and M registers the
  kernel uses, MODE1, ASTATX/Y, STKYX/Y and LCNTR.

**Emulator.** `tests/rattle.device.test.ts` passes on the new kernel:

| | RMS | Third harmonic / fundamental |
| --- | --- | --- |
| dry | 0.02555 | 1.1e-5 |
| PRE, drive 12, sag 1 | 0.3292 | 0.178 |
| POST, the same | 0.3293 | 0.178 |
| cleared record | 0.02555 | 1.1e-5 |

**Rig traps** **[D]** in the rig, the silicon's behaviour **[O]**:
- A dual DM/PM move with no compute stops the rig's interpreter ("stop"). The kernel gives each one a harmless compute.
- In SIMD mode, a single PM move (Type 3) transfers lane x only, while a dual move (Type 1) transfers both lanes. The
  kernel's single moves in SIMD are DM.

## Cost

In the rig, 16 tracks engaged at PRE with a stereo signal (the two blocks of each track differ). The cost is in
instructions a voice block: the call minus an idle call, divided by 32.

| Case | First kernel (381) | Now |
| --- | --- | --- |
| mix settled at full | 1,737 | 582 |
| mix at 0.5 (also a mono sine) | | 630 |
| the first block: the records published, the filters cleared, the mix ramping | | 656 |
| a cabinet crossfade, mix at 0.5 | | 859 |
| a silent block after the tail | | 116 |
| an idle PRE call (16 absent tracks), whole call | 1,139 | 471 |
| an idle POST call, whole call | | 290 |
| POST with 16 tracks routed to PRE | | 7 |

The worst case is 859, under the 1,040. Per pass, for one track (both blocks, set-up included):

| Pass | Instructions | A pair (both blocks) |
| --- | --- | --- |
| 0, the input into pairs | 77 | 2 |
| 1, the stages and the peak | 417 | 11 (35 passes) |
| 2, DC blocker and tilt | 226 | 6 |
| 3, a cabinet | 219 | 6 |
| the crossfade blend | 205 | 6 |
| 5, a partial mix | 176 | 5 |
| 5, a full mix (copy) | 79 | 2 |

**Cycles** **[O]**. These are counted, not measured, with the stall rule of `sharc_timing.py` (an instruction that reads the
float result of the one before it waits a cycle; nothing else counted):
- Passes 0 to 3 and the copy have no such pair, the partial mix 4 a pair and the blend 1 a pair.
- The first kernel's loops had about 25 a sample of a block, some 800 cycles a voice block on top of its 1,737
  instructions.
- Estimated cycles a voice block:

  | Case | Cycles |
  | --- | --- |
  | full mix | about 600 |
  | mix at 0.5 | about 715 |
  | crossfade | about 960 |
  | the first kernel | about 2,540 |

## Aliasing

**Rig, the kernel alone** (`tests/rattle-alias.rig.test.ts`). A sine of 0.25, the block level of the makeup table in
`src/cf/cook.c`, on one track at PRE with the OPEN cabinet, no sag and the default bias. It is captured over 4096 samples
once it has settled. Each tone sits on a DFT bin of odd index, so its harmonics and their images fall on bins of their own
and a rectangular window has no leakage. The aliased power is every bin off the harmonics below Nyquist (and off DC), in dB
against the fundamental. The drive gains are those of DRIVE 32, 64, 95 and 127 (cook.c: 2^(8 DRIVE / 127)).

| Tone | DRIVE 32 (x4) | 64 (x16) | 95 (x64) | 127 (x256) |
| --- | --- | --- | --- | --- |
| 3012 Hz | -68.3 | -26.1 | -19.1 | -18.0 |
| 5004 Hz | -47.0 | -18.6 | -15.6 | -15.0 |
| 8004 Hz | -22.2 | -12.1 | -10.6 | -10.2 |
| 11988 Hz | -8.5 | -6.6 | -6.4 | -6.3 |

**Emulator, against the stock overdrive** (`tests/rattle-alias.device.test.ts`).
- Two cards, each with two one-second mono sines (16 bit, half of full scale) on tracks 1 and 2: 3012 and 5004 Hz, then
  8004 and 11988 Hz. On a first card of four sines, tracks 3 and 4 of the boot project did not play their files as they are.
- Each track is captured dry, with FX OVER at its maximum, and with RATTLE at PRE as in the rig.
- 8192 samples of the output, Blackman-Harris window. The aliased power is every bin more than 8 bins from a harmonic below
  Nyquist and from DC, in dB against the fundamental.

| Tone (track, dry RMS) | dry | OVER max | RATTLE 32 | 64 | 95 | 127 |
| --- | --- | --- | --- | --- | --- | --- |
| 3012 Hz (1, 0.026) | -87.4 | -66.6 | -90.4 | -57.4 | -22.5 | -18.6 |
| 5004 Hz (2, 0.080) | -87.8 | -42.6 | -29.8 | -17.0 | -15.3 | -15.0 |
| 8004 Hz (1, 0.030) | -88.5 | -66.0 | -66.7 | -27.6 | -18.6 | -16.8 |
| 11988 Hz (2, 0.083) | -88.1 | -26.0 | -11.8 | -9.8 | -9.7 | -9.6 |

Two runs agree within 1.2 dB from DRIVE 95 up and within 3.5 dB for OVER. At DRIVE 32 they differ by up to 10 dB
(3012 Hz: -80.1 and -90.4; 5004 Hz: -24.1 and -29.8). The table is the second run.

How much the two saturate:
- The harmonics above the fundamental, against it: OVER at its maximum -32.6 dB (3012 Hz), -21.7 (5004) and -97 (8004);
  RATTLE at DRIVE 32 -20.0, -24.3 and -32.6; at DRIVE 64 -15.1, -27.4 and -38.8.
- So stock OVER at its maximum saturates much less than RATTLE does from DRIVE 32 up. Part of the gap in aliasing is the
  amount of saturation, not only the method.

Reading **[D]**:
- From DRIVE 64 up, RATTLE aliases far more than stock OVER at its maximum: 9 to 49 dB more aliased power from 3 to 12 kHz.
- At DRIVE 32 it is no worse than stock on the quieter track 1 (3 and 8 kHz), and 13 to 14 dB worse on the louder track 2
  (5 and 12 kHz).
- Above DRIVE 95 the aliasing hardly grows: both stages are clipping.
- At 12 kHz the OPEN cabinet takes the fundamental down while the images below it pass, which makes the ratio worse.

**Remedies, modelled** **[O]**. A float64 model of the two stages (pre-emphasis, then two clip and cubic stages), measured
at the stages' output before the DC blocker, tilt and cabinet, which are linear. The same tones and window as the rig:

| Tone, drive | 1x (the kernel) | ADAA1 on both stages | 2x, 31-tap halfband |
| --- | --- | --- | --- |
| 3012 Hz, x4 | -55.2 | -70.5 | -68.4 |
| 3012 Hz, x16 | -17.8 | -33.8 | -33.0 |
| 3012 Hz, x256 | -12.4 | -31.8 | -19.6 |
| 5004 Hz, x16 | -11.6 | -28.0 | -21.7 |
| 5004 Hz, x256 | -9.3 | -27.3 | -16.1 |
| 8004 Hz, x16 | -7.4 | -21.8 | -14.2 |
| 8004 Hz, x256 | -6.4 | -21.6 | -12.5 |

What they would cost, estimated from the operations, not built **[O]**:
- **ADAA1** cuts the aliased power by 14 to 19 dB.
  - Per stage it needs: the antiderivative (0.75 u^2 - 0.125 u^4 inside the clip, |u| - 0.375 outside); the difference of two
    of them; a reciprocal (RECIPS and two Newton steps); and a fallback where the input barely moves. That is about 25
    operations a stage.
  - After pairing that comes to 20 to 25 instructions a pair more, about +320 to +400 a voice block: about 900 to 980 at full
    mix and 1,180 to 1,260 with a crossfade, over the 1,040 in the worst case.
  - On the wet path it adds half a sample of delay and a slow top-end loss (-3 dB at 12 kHz), which a partial mix turns into
    a slight comb.
- **2x oversampling** of pass 1, with a 31-tap halfband up and down, does less than ADAA1 at high drive. It costs about 40
  instructions a pair more (+640 a voice block), well over the budget.

Neither is implemented: neither fits the worst case.

## Open **[O]**

- **Aliasing.** The choice is the owner's:
  - ADAA1, if the budget can take about +350 a voice block, for example with a cap on engaged tracks;
  - a lower top for DRIVE: on track 1, DRIVE 64 aliases 11 to 39 dB less than DRIVE 127;
  - less pre-emphasis at high drive: it lifts 12 kHz by 4 dB, and Nyquist by 6 dB, into the stages;
  - or accept it, with the listening review.
- **Two mono tracks in one pass.** Since a mono sample's two blocks are equal, two mono tracks could share one SIMD pass,
  one track a lane. That would halve their cost, but it needs per-lane coefficients and a pairing of tracks.
- **Cycles on the device.** The stall estimate above, and the 11-cycle loop exit of each short hardware loop, are not
  measured.
- **The SIMD single PM move.** Whether the silicon also transfers lane x only, as the rig does.
- **The partial mix.** Its 4 stalls a pair: a 7-instruction schedule would remove them.
