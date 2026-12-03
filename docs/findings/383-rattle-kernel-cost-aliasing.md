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

## Option 1: a lower DRIVE top and less pre-emphasis at high drive

The owner chose option 1, with no increase of the cycle budget. Both parts are in the cooking (`src/cf/cook.c`), plus one
record word for the kernel.

- **Drive.** The gain is 2^(8 x - 3 x^2) with x = DRIVE / 127. At the low end the slope is the first curve's (2^(8 x)), and
  it eases toward the top, which is now x32 (+30 dB) instead of x256 (+48 dB).
- **Pre-emphasis.** The kernel's fixed e = x + 0.5 (x - x1) is now e = x + k (x - x1), where k is record word 9:
  k = 0.5 - 0.38 x^2. A version 1 record with word 9 = 0 has no pre-emphasis; the cooking always writes it. In pass 1,
  G1 = (1 + k) sqrt(0.5) g and G2 = -k sqrt(0.5) g. The publish copies words 0 to 9.

| DRIVE | 0 | 32 | 64 | 95 | 127 |
| --- | --- | --- | --- | --- | --- |
| gain, first | x1 | x4 | x16 | x64 | x256 |
| gain, option 1 | x1 | x3.5 | x9.6 | x19.8 | x32 |
| k, option 1 | 0.5 | 0.476 | 0.403 | 0.287 | 0.12 |

**Why x32** **[D]** (the float32 model of the kernel, `tests/kernel-model.ts`, the rig test's measurement):
- The drive top does most of the work; k does little. At a peak of 0.05, k at 0.12 instead of 0.5 takes off at most 3 dB,
  at 5 to 8 kHz. At 0.25 it takes off under 1 dB.
- x32 still breaks up a quiet input. At 220 Hz and a peak of 0.035 (the card's sine), the harmonics against the
  fundamental are -11.2 dB at x32, against -15.2 at x16 and -8.7 at x64.

**Aliasing before and after**, in the rig (as above: a sine of 0.25, OPEN cabinet; the first cooking on the current kernel):

| Tone | DRIVE 32 | 64 | 95 | 127 |
| --- | --- | --- | --- | --- |
| 3012 Hz | -68.1 -> -72.0 | -25.8 -> -38.6 | -19.1 -> -24.1 | -18.0 -> -21.1 |
| 5004 Hz | -46.5 -> -53.7 | -18.5 -> -22.7 | -15.6 -> -18.0 | -15.0 -> -16.7 |
| 8004 Hz | -22.0 -> -24.9 | -12.0 -> -13.9 | -10.6 -> -11.9 | -10.2 -> -11.3 |
| 11988 Hz | -8.5 -> -9.2 | -6.6 -> -6.9 | -6.4 -> -6.6 | -6.3 -> -6.5 |

In the emulator (the cards and measurement above; before is the table above). Stock OVER at its maximum, in the two runs
before and the one after: -66.6 dB at 3012 Hz in all three, -42.6 and -46.1 at 5004, -66.0 and -72.1 at 8004, and -26.0 and
-27.3 at 11988.

| Tone (track) | DRIVE 32 | 64 | 95 | 127 |
| --- | --- | --- | --- | --- |
| 3012 Hz (1) | -90.4 -> -90.3 | -57.4 -> -71.4 | -22.5 -> -49.9 | -18.6 -> -31.6 |
| 5004 Hz (2) | -29.8 -> -50.2 | -17.0 -> -21.7 | -15.3 -> -17.5 | -15.0 -> -16.4 |
| 8004 Hz (1) | -66.7 -> -89.8 | -27.6 -> -60.7 | -18.6 -> -36.5 | -16.8 -> -28.8 |
| 11988 Hz (2) | -11.8 -> -13.0 | -9.8 -> -10.2 | -9.7 -> -9.8 | -9.6 -> -9.7 |

Reading **[D]**:
- On the quieter track 1, DRIVE 127 now aliases 12 to 13 dB less at 3 and 8 kHz. DRIVE 64 is at or near stock OVER at its
  maximum: -71 against -67 at 3 kHz, and -61 against -66 and -72 at 8 kHz.
- On the louder track 2, from DRIVE 64 up, the gain is 0 to 5 dB: at its level the stages clip at any of these drives.
- At DRIVE 127, 3 to 8 kHz still aliases 26 to 43 dB more than stock. Closing that needs ADAA1 or oversampling, above.
- DRIVE 127 still breaks up hard. On track 1 at 3012 Hz the harmonics are -15.0 dB against the fundamental (-32.6 for OVER
  at its maximum).
- At DRIVE 32 the run-to-run spread above applies (up to 10 dB in the two earlier runs).

**Makeup.** Recalibrated with the host model of finding 382 for the new drive curve and k (the table there). At DRIVE
0, 16, ..., 128 it is -5.6, -10.4, -13.1, -14.1, -14.4, -14.6, -14.7, -14.7 and -14.7 dB. The card's 220 Hz sine at
DRIVE 40, BOX, RAT 127 (`tests/rattle-link.device.test.ts`) comes out +4.1 dB over dry, against +5.1 dB with the first
cooking.

**Cost.** The kernel loads k and computes G1 and G2 with a multiply, an add and a negation, where it had two multiplies;
the publish copies one word more. That is 4 instructions in the object. In the rig, a voice block costs:

| Case | Before | Option 1 |
| --- | --- | --- |
| full mix | 581.8 | 582.8 |
| mix at 0.5 | 630.3 | 631.3 |
| crossfade (the worst case) | 858.8 | 860.8 |

Pass 1 costs 419 a track, against 417.

## The bench build

For the hardware measurement of the DSP budget, `rattle.s` has a build option, RATTLE_BENCH. The production object does not
have it.

- **The switch.** It is the parity of core/dsp-link's stats clear generation: `_dl_stctl` word 1, which the runtime writes
  through window 3 when the debug module's PROFILE_DSP op 3 (clear) runs. `_dl_stctl` is an extern of the bench object
  only. It is a `.PKDATA` symbol of dsp-link, and those are global already, so dsp-link needs no change. Adding
  `.GLOBAL _dl_stctl` made the assembler emit a second `_dl_stctl` at the start of the code section; that change was
  reverted.
- **What it does.** At each PRE publish the kernel reads the parity. When it changes, it stages a record for each of the 16
  tracks, and the same publish takes them:
  - **odd:** the bench record, version 1 with a new sequence each time, and the track as its owner;
  - **even:** an all-zero record, absent as at boot.
  The ramps, the clears and the route switch then run as for any record. Going back to even ends in the boot state, so an
  idle call costs what it did before the first switch.
- **The bench record** is what the cooking makes of DRIVE 64, TONE 64, SAG 20, CAB BOX, OUT 0, RAT 127 and ROUT PRE, from
  `tests/cf_harness.c`'s cook mode (`64 64 20 1 0 0 127 1 0 0 1`):
  - flags 2 (PRE, BOX), mix 1, drive 9.64, bias 0.12, sag 1.26
  - the tone flat with the makeup: the high gain 0.1906 (-14.4 dB), the low-minus-high 0
  - k 0.403
  RATTLE_BENCH_POST makes the flags 3 (ROUT POST).
- **Cost** (rig). Reading the parity adds 6 instructions to every PRE call: an idle PRE call is 477, against 471. A parity
  change stages the 16 records, about 400 instructions, once. Engaged, a voice block costs 582.8, the same as production
  at full mix.
- **Proof** (`tests/bench.rig.test.ts`, 2 tests, pass):
  - **even:** every block bit-exact at PRE and at POST;
  - **odd:** every track publishes the bench record with its own owner, all 32 blocks break up once the 15-block ramp is
    done, and POST leaves them alone;
  - **even again:** the mix ramps down block by block, the blocks are bit-exact dry within 16 blocks, the published
    record is absent (head 0), and an idle call costs what it did before the first switch;
  - **RATTLE_BENCH_POST:** every block breaks up at POST, and PRE leaves them alone.
- **Build.** `patchkit build core/rattle --define RATTLE_BENCH --out out/rattle-bench` builds the DSP object only, and says
  that a define applies to DSP sources only. The result is `out/rattle-bench/build/rattle-dsp.dko.json`; with
  `--define RATTLE_BENCH_POST` as well, `out/rattle-bench-post/`.
  - The bench object's source hash differs from the production object's.
  - With the bench object in `build/`, `patchkit apply` of core/rattle and core/health on DT2 1.17 links: the extern
    resolves. The committed object stays the production one.

## Silent path on hardware

**What the device showed** (the bench image of c9d54408d on the owner's DTII, measured by the coordinator):
- With all 16 tracks engaged and the sequencer stopped, RATTLE took +2.2 points of the block. That is about 14,800 cycles,
  or about 925 cycles per silent track per block.
- Playing, it took +2.4 points: at any moment most tracks are silent.
- So on the device RATTLE's real cost was its silent path. The rig counted about 232 instructions for a silent track, so
  the device paid about 4 times its instruction count, where stock code pays about 1.5 times.
- In the emulator the skip did engage. With all 16 tracks engaged and nothing playing, the filter state stayed 0 and pass 1
  never ran. So the cost was cycles, not logic.

**The cause** **[O]**, likely but not measured: memory. Before deciding anything, the old silent path:
- read both voice blocks (`0x8045b3c0` and up, external DDR on the 2156x);
- wrote them as 64 pair words into the L2 buffer;
- then loaded the record and state from L2 and ran the drive and sag maths, a dependent RECIPS and Newton chain.

**The change** **[D]**:
- **A quiet word.** State word 24 is set when a silent block finds the filters decayed (state words 8-17 under 1e-7, the
  old check). It is cleared whenever the track is processed or cleared. The filters move only when the track is
  processed, so the word stands for the check.
- **The silent path.** A quiet track with no crossfade running and no new cabinet goes straight to `_rt_zero`, right
  after the mix ramp. `_rt_zero` ORs the 64 input words in place: SIMD paired reads through DM and PM, unrolled, with no
  stores. When the OR is 0, the block is left as it is, and only the envelope's release (x0.97) and a path count run. There
  is no pair copy, no gain or sag maths, and no filter.
- **Anything else** goes on to the full path: the cabinet set-up, the pair copy, the old quiet check (which now sets the
  quiet word), and then the drive gain, moved to just before pass 1.
- **-0 is silent.** Both silence tests drop the sign bits, so a block of +0 and -0 is silent. The coordinator's diagnostic
  found -0 in the voice blocks later in the chain; the old test counted -0 as sound, so a block that carried it never took
  the skip.
- **Behaviour.** The drive gain no longer moves on a silent block of a quiet track. It resumes, halfway a block, when the
  sound comes back, and the envelope still releases. The model (`tests/kernel-model.ts`) does the same.

The silent path, per track, in the rig (the scan, the decision and the call's share included):

| | Before | After |
| --- | --- | --- |
| instructions | about 232 | about 120 |
| reads of the voice blocks | 64 words, one at a time | 64 words in 32 paired reads, plus 2 pairs past the end |
| stores to the L2 pair buffer | 64 | 0 |
| other loads and stores (records, state, scratch) | about 64 | about 37 |
| float maths | the mix ramp, the crossfade set-up, RECIPS with two Newton steps | the mix ramp, one multiply |

In the cost test, a silent block costs 59.8 instructions a voice block, against 115.8. The full path costs 587.8, against
582.8 (+5: the quiet word, a path count and the stats test). An idle call costs 478 at PRE and 297 at POST, against 471
and 290.

**Cycle counters** (PROFILE_DSP). While core/dsp-link's stats are on, RATTLE adds to the stats window `_dk_stats`:

| Row | calls | cycles (64-bit), largest call, largest block |
| --- | --- | --- |
| 12 | PRE calls | the whole `_rt_run` of each, as a service span does |
| 13 | POST calls | the same |
| 14 | tracks that took the silent path | none: the block sum counts the tracks |
| 15 | tracks that took the full path | none: the block sum counts the tracks |

- **The rows.** The effect rows count up from 8 in the fx registry order, so rows 12 to 15 collide only with 5 effects or
  more; rows 8 to 10 are in use on the owner's device. `RT_STATS_BYTES` in `rattle.s` moves them.
- **The switch.** It is core/dsp-link's control word 0 (`_dl_stctl`), which the runtime writes through window 3. RATTLE
  imports `_dl_stctl` and `_dk_stats` (both global symbols of dsp-link, so neither dsp-link nor `module.toml` changes).
  core/dsp-link's block tail folds rows 12 to 15 like any other: the largest block, and the block sum back to 0.
- **Cost.** With stats off, a call pays 7 instructions (a load, a store, a test and a branch at entry; a load, a test and
  a branch at exit), and each track with work pays 3 for its path count. With stats on, a call pays about 47 more: two
  reads of the cycle counter and the row updates. In the rig, a block with both calls costs 4,830 against 4,736.
- **Reading them.** With the debug module: PROFILE_DSP op 1 (start), then op 0 (get), then rows 12 to 15 of the sweep.
  - PRE cycles per call = row 12 cycles / row 12 calls.
  - Silent-path cycles per track: with every track silent, the PRE call minus an idle call (no track engaged), divided by
    16. The silent tracks per call are row 14 calls / row 12 calls.
  - On the bench image, op 3 (clear) also flips the bench, so every clear starts a count of the other state.

**Proof**:
- **Rig** (`tests/kernel.rig.test.ts` 11 tests and `tests/bench.rig.test.ts` 2, all pass):
  - the model match still holds over the 214 blocks, silence included;
  - the sag test now checks the envelope's release in silence, the gain held once the track is quiet, and the gain back
    within six quiet blocks of sound;
  - a new test: with stats off, rows 12 to 15 stay 0. With stats on, 10 blocks with 2 sounding and 2 silent tracks at PRE
    and 1 sounding at POST give 10 PRE and 10 POST calls, 20 silent and 30 full tracks, and the cycles. Off again, the
    rows stay;
  - every register is restored with stats on.
- **Emulator** (`tests/rattle-stats.device.test.ts`, passes, `out/rattle-stats-device.json`; stats switched on by writing
  control word 0, the window's rows written to 0 first):
  - 16 tracks engaged, nothing playing: 761 PRE calls with 16 silent tracks each (12,176 in row 14) and none on the full
    path. A PRE call costs 2,357 instructions (the emulator's counter counts instructions).
  - Track 1 playing: 543 of the 548 blocks took the full path.
  - Off again: the rows stay.
- `tests/rattle.device.test.ts`, `rattle-link.device.test.ts` (wet +4.05 dB) and `rattle-alias.device.test.ts` pass.
  - This aliasing run gave -27.8 dB at 3 kHz and -25.8 at 8 kHz on track 1 at DRIVE 127, against -31.6 and -28.8 in the run
    above. The processing did not change, so runs agree only within about 4 dB there.

## Cycles on the device

**Measured** **[C]** on the owner's DTII on 2026-12-02 with the bench image of 4a276397f (b0248dbbb5bb2b81), read from rows 12
to 15. Each run had 3 engaged and 3 dormant phases of 10 s, about 15,000 blocks each. Results:
`~/digikit-data/out/dt2-install-20261202-rattle2/measure2-{stopped,playing}.json`.

| | cycles | rig instructions | cycles an instruction |
| --- | --- | --- | --- |
| idle PRE call (no track engaged) | 3,375 | 478 | 7.1 |
| idle POST call | 583 | 297 | 2.0 |
| silent track (stopped: (engaged PRE call - idle) / 16) | 253 (was about 925) | about 120 | 2.1 |
| track on the full path, both voice blocks (playing, 0.92 tracks a block) | 3,645 | 2 x 587.8 | 3.1 |

- **Stopped**, with all 16 tracks engaged, RATTLE's own share is 1.25 % of a block against 0.59 % dormant. core/health's
  mean is +0.67 points, against +2.2 on the old kernel. There are no overruns.
- **Playing** the owner's pattern, the share is 1.70 % against 0.58 %. The largest block stays at 81.4 %, with no overruns.
- **The full path** costs about 1,820 cycles a voice block, 1.75 times the plan's 1,040 share. With all 16 tracks sounding
  through RATTLE, the projection is about 16 x 3,645 + 3,958 = 62,300 cycles, 9.3 % of a block, against the plan's
  33,300.
- **The release** is the largest single call. The first block after the bench disengages all 16 tracks (the crossfade path)
  costs 56,300 cycles, 8.4 % of a block.
- **The idle cost** is paid on every block by every image with core/rattle: about 3,960 cycles (0.59 %) with no track
  engaged. The idle PRE call runs 7 cycles an instruction, the worst ratio here.
- **Memory latency** fits every figure, though it is not proven. The records, the state and the stage are in L2
  (`dsp.l2`), and the voice blocks are in DDR. The paths that touch the most memory per instruction pay the most.

## Idle early-out

**The change** **[D]**. An idle call used to publish and scan on every block: 16 staged heads against 16 published ones,
then four state words of each track. That is 32 + 64 scattered loads for nothing. Now a call skips both when nothing can
change:
- **The publish runs only after a chunk of the link** (`_rt_ready`, PRE). core/dsp-link changes `_dl_xid` with the first
  chunk of a transfer and `_dl_cum` with every further one. Its hook takes at most one chunk a block, so a write into the
  stage between two PRE calls always changes `cum << 5 | xid`, which the kernel keeps in `_rt_sig`. The bench's clear
  generation comes through the link too (window 3). A write past the link, such as a test's `dsp.patch` or the rig's
  `stage`, must mark one: `_rt_sig = -1` (or a new `cum`).
- **The scan runs only while there is work ahead** (`_rt_busy`). A decided track adds its target mix, its mix now and its
  live flag. After that call such a track is settled (a route switch at mix 0 happens in it), and every later call leaves
  it as it is until a new record comes. A publish sets `_rt_busy` too. So the skip is exact: the scan it saves would have
  changed nothing.
- **The stats rows** still count every call, the early-out included. The silent and full rows count only tracks with work.

**Cost** (rig instructions, `tests/kernel.rig.test.ts`):

| | Before | After |
| --- | --- | --- |
| idle PRE call | 478 | 65 |
| idle POST call | 297 | 57 |
| PRE call that publishes and scans with nothing to do | 478 | 494 |
| a decided track, each call | | +7 (its work-ahead test) |

The voice-block costs measured against the publishing and scanning call are as before: 585.6 at full mix, 869.3 at worst.

**Proof**:
- The rig tests pass: 11 kernel, 2 bench and 1 alias.
  - The bench's dormant call after the release ramp again costs what an idle call at boot costs.
  - The publish test stages through the link stand-ins `_dl_xid` and `_dl_cum`.
- In the emulator, `rattle.device`, `rattle-link`, `rattle-stats`, `rattle-ui` and `rattle-alias` pass.

## The L1 measurement build

**`RATTLE_L1`** **[D]** was a build option of the kernel, a measurement only, like `RATTLE_BENCH` (removed since: "L1
placement" below keeps its layout in a real region).
- **What moves.** It places the records, the state, the work buffers and the SIMD register save (4,560 bytes) in L1 block 2
  at `0x310000`. Finding 100 shows that block free below its cache, from `0x300000` to `0x31c000`, in the stock image; no
  DSP source of the device image's tree names an address there, and modules load into the L2 area.
- **What stays in L2.** The stage stays, since window 5 took a buffer the module exports (both went with step 4e, finding 388), and so do the scalars and the
  cabinet coefficients.
- **Start-up.** Nothing loads L1, so the first call zeroes the range once (`_rt_l1_zero`, `_rt_l1_ready`).
- **The question.** A device run against the L2 build tells how much of the full path's 3.1 cycles an instruction is
  memory.

**Proof**:
- **Rig** (`tests/rattle-l1.rig.test.ts`):
  - with the range filled with garbage first, the L1 build renders bit for bit what the production build renders, over 140
    calls (both sites, every cabinet, a partial mix, a crossfade, a release, silent and mono tracks);
  - its state and records in L1 equal the production build's in L2;
  - the words around the range stay.
- **Emulator**: the rehearsal of the device measurement image `216d31a633385a53` (bench + L1 + the idle early-out, on the
  installed tree; `~/digikit-data/out/rattle-hw-prep/rehearsal-bench3.json`).
  - **After the boot:** RATTLE's range is zeroed (no byte unknown), and the rest of block 2 below its cache was never
    written by anything (65,536 bytes below the range and 44,592 above it, every byte unknown).
  - **During the run:** a pattern every 256 bytes around the range (429 words) is unchanged after the engaged, dormant,
    silent and playing bench phases.
  - **The image itself:** the seven modules load, CANOPY publishes, the stats rows count, and the bench engages from L1
    (mix 1.0 at track 1).
- The production object's code is unchanged (only its source hash).

## The early-out and L1 on the device

**Measured** **[C]** on the owner's DTII on 2026-12-02 with image 216d31a633385a53: the bench build of 289ce3f40 with
RATTLE_L1 and the idle early-out. The method was the same as above. Results:
`~/digikit-data/out/dt2-install-20261202-rattle3/measure3-{stopped,playing}.json`.

| | L2, no early-out (b0248dbb) | L1 + early-out (216d31a6) | change |
| --- | --- | --- | --- |
| idle, PRE + POST a block | 3,958 cycles (0.59 %) | 321 (0.05 %) | -92 % |
| PRE call, 16 tracks engaged and silent | 7,419 | 4,681 | -37 % |
| POST call, engaged | 896 | 791 | -12 % |
| PRE call, playing (0.92 tracks on the full path) | 10,498 | 6,827 | -35 % |
| a track on the full path, both voice blocks | 3,645 | 2,605 | -29 % |
| the release of all 16 tracks (largest PRE call) | 56,300 | 44,573 | -21 % |

- **The idle line is the early-out alone.** Its path does not touch the data that moved.
- **The other lines are mostly L1.** The early-out adds 7 instructions a decided track there.
- **The full path** now runs about 2.2 cycles an instruction (was 3.1): about 1,300 cycles a voice block, 1.25 times the
  plan's 1,040 share.
- **All 16 tracks sounding** would take about 42,800 cycles, 6.4 % of a block (was 9.3 %), against the 5 % budget.
- **No overruns.** The largest block, playing, was 82.1 %.
- **Memory latency is confirmed as most of the device's excess.** Moving 4,560 bytes of records, state and work buffers
  from L2 to L1 block 2 cut every engaged path by 12 to 37 %, far more than the 6 % the chord records gained (finding 375).
- **RATTLE_L1 is a measurement switch, not a placement.** It writes a fixed range of L1 block 2 that nothing in the tree
  claims, proved free only statically and in the emulator. A product build needs a real dsp.l1 region in patchkit, or
  another way to claim the range.

## L1 placement **[D]**

The owner chose to keep the gain (2026-12-02). RATTLE_L1 is gone; the kernel's data has a real place in L1.
- **The region.** `dsp.l1` on the DT2 1.17 port: L1 block 2 below its cache, `0x300000-0x31c000` (114,688 bytes; finding
  100). `devices/digitakt-ii.toml` names the range (`dsp_l1_lo`, `dsp_l1_hi`) and `port_resolve.py` emits the region
  only when no stock stream block loads any of it (none does). DN2 has no such region.
- **Boot contents: the stream loads them.** A stock stream loads L1 through the alias `0x28000000 + address` (its blocks
  of L1 blocks 0, 1 and 3, FILL blocks among them), so patchkit does the same: an all-zero object is one FILL block (a
  16-byte header, no payload), anything else a plain block (`dsp::Stream::append_l1_block`). L1 data then starts as L2
  data does, at every DSP boot, and the module needs no zeroing of its own (the measurement build's `_rt_l1_zero` and
  its first-call test are gone). The alternative, a bss-only region that each module zeroes, would put a zeroing path
  and its ready flag in every user, and a DSP boot without the CPU's first call would see stale words.
- **Data only, image modules only.** apply refuses an object with code in `dsp.l1` and a hook tail placed there; pack
  refuses a module with a `dsp.l1` object (a `.dkm` loads into the DSP area of L2 and has no stream). The allocator
  refuses overflow and keeps two objects apart as in every region; the stream refuses a block over loaded memory.
- **core/rattle.** A second DSP object, `src/dsp/rattle-l1.s`, holds the records, the state, the work buffers and the
  SIMD register save (1,140 words, all `.VAR`, in the measurement build's order) with `place = "dsp.l1"`; the kernel
  names them as externs. The stage (window 5 takes a buffer of L2), the scalars and the cabinets stay in L2 with the
  code. The kernel's code is unchanged (3,566 parcels); its L2 data is 1,112 bytes (was 5,672). The object opens the
  region: `_rt_rec` at `0x300000`, the state at `0x300400`, the register save ending at `0x3011d0`.
- **The rigs.** `RawRig` places an object's data at its own `dataBase`; rattle's rig puts the L1 object at `0x300000`
  for every rig test.

**Proof**:
- **patchkit** (`tests/dsp_l1.rs`, on the stock DT2 1.17 and DN2 1.12 images; `bootrom.rs`):
  - 4,560 zero bytes become one FILL block at `0x28000000 + address`, 8 bytes of data a plain block, both inside the
    region and apart, nothing of the stock stream in the region, and the boot ROM's rules hold;
  - 114,688 bytes fit, 4 more do not, two objects that fit alone do not fit together, an object with code is refused;
  - DN2 refuses the module (no region), pack refuses a run-time module with a `dsp.l1` object;
  - `append_l1_block`: FILL or plain block, refused over loaded memory, outside L1, unaligned or empty.
- **The resolver** (`tests/patchkit/test_port_l1.py`): no keys, no region; a stock block in the range, a range outside L1 or
  unaligned is refused; the DT2 port holds the device's range and the DN2 ports none. Regenerated, `ports/dt2-1.17.toml`
  differs from before only by the region.
- **Rig** (`tests/rattle-l1.rig.test.ts`, and every rig test with the object in L1): over 140 calls the kernel renders
  bit for bit, and in the same instructions, what it renders with the object in L2; its state and records are in L1;
  the words after the object stay.
- **Emulator** (`tests/rattle.device.test.ts`): after the boot RATTLE's 4,560 bytes are loaded and zero, and the other
  110,128 bytes of the region are unwritten; a pattern every 256 bytes over them survives the PRE, POST and cleared
  renders, nothing else of them is written, and the last record is published in L1. `rattle-link`, `rattle-stats`,
  `rattle-ui`, `rattle-ui-sends` and `rattle-alias` pass.

**On the device** **[C]** (2026-12-02, the owner's DTII, image 6b14e4e06fb42cfd: the bench build of 8a98ec981 with the
placement and the early-out; `~/digikit-data/out/dt2-install-20261202-rattle4/measure4-{stopped,playing}.json`):
- **The boot ROM takes the block.** It is the first stream with a block in L1 block 2, a FILL block through the L1 alias.
  The DSP booted, every module and CANOPY came up, and the kernel ran from L1 through all phases. Stock firmware never
  loads block 2, so this was the open hardware question.
- **The cost matches the measurement build within about 1 %:**

| | measurement build (216d31a6) | placement (6b14e4e0) |
| --- | --- | --- |
| idle, PRE + POST a block | 321 | 377 |
| PRE call, 16 tracks engaged and silent | 4,681 | 4,715 |
| PRE call, playing (0.92 tracks on the full path) | 6,827 | 6,846 |
| a track on the full path, both voice blocks | 2,605 | 2,595 |

- **The small differences** fit the new addresses: the object at `0x300000` instead of `0x310000`, and the L2 objects
  after it `0x40` lower.
- **Playing,** the largest block was 82.4 %, and there were no overruns.

## Open **[O]**

- **Aliasing.** Option 1 is done (above). At the top of DRIVE, reaching stock still needs ADAA1 (about +350 a voice block)
  or oversampling, and the listening review.
- **Two mono tracks in one pass.** Since a mono sample's two blocks are equal, two mono tracks could share one SIMD pass,
  one track a lane. That would halve their cost, but it needs per-lane coefficients and a pairing of tracks.
- **Cycles on the device.** Measured (above): 253 a silent track, 3,645 a track on the full path, about 3,960 a block
  idle. The early-out and L1 then cut these to 321 a block idle and 2,605 a full track (above), and the L1 placement
  keeps them (above). Still open: the full path's remaining 1.25 times the 1,040 share.
- **The SIMD single PM move.** Whether the silicon also transfers lane x only, as the rig does.
- **The partial mix.** Its 4 stalls a pair: a 7-instruction schedule would remove them.
