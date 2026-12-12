# 380. The RATTLE insert sites: after each overdrive scan of the chain driver

Where can a per-track insert run before the filter machine and after it (RATTLE PRE and POST,
[plan](../plans/rattle-track-fx.md) step 1a)? Digitakt II OS 1.17, the emulator with the SHARC core in its default
configuration (generated blocks on), 2026-12-01. Nothing here ran on hardware. Marks as in `docs/FINDINGS.md`: every
result is **[D]** (read or measured once in this work) unless it is marked **[O]**.

## The order of the chain driver

The chain driver (FUN_1c642a, with out-of-line code in FUN_1c71ec) runs each stage over all 32 voice blocks before the
next stage starts. Read from the image (`out/firmware/dt2-1.17/dsp/firmware.sqlite`):

| Stage | Code | Notes |
| --- | --- | --- |
| render | CALL 0x1c4ecf at 0x1c6b00 (STRETCH: 0x1c5576 at 0x1c6af1), loop to 0x1c6b09 | one block a voice |
| BR | CALL 0x1cdd8b at 0x1c6b21, 32 calls | |
| a 32-voice DO loop | 0x1c6b46 to 0x1c6b8a | role **[O]** |
| overdrive, pre-filter | scan 0x1c6b96 to 0x1c6ba4 of the flags at DM(I6 - 21); CALL 0x1cb3d8 at 0x1c6c59 | |
| **PRE** | **0x1c6bab** | this finding |
| SRR, pre-filter | scan from 0x1c6bae, flags at DM(I6 - 20); CALL 0x1cdecb at 0x1c6c44 | |
| stage 0x1ccbd8, pre-filter | scan from 0x1c6bc4, flags at DM(I6 - 22); CALL at 0x1c6c2f | the base-width filter (step 1b) |
| filter | per-voice loop 0x1c6c0b to 0x1c6ec6, dispatch at 0x1c6c0d ([finding 148](148-filter-machines.md)) | type 0 skips to 0x1c6eb7, inside the loop |
| overdrive, post-filter | scan 0x1c6ed3 to 0x1c6ee3; CALL 0x1cb3d8 at 0x1c7387 | |
| **POST** | **0x1c6ee8** | this finding |
| SRR, post-filter | scan from 0x1c6eeb; CALL 0x1cdecb at 0x1c7372 | |
| stage 0x1ccbd8, post-filter | scan from 0x1c6f01; CALL at 0x1c735d | |
| AMP | CALL 0x1cbb57 at 0x1c6f29, per voice | then pan |

PRE sits between the pre-filter overdrive and the pre-filter SRR. POST sits between the post-filter overdrive and the
post-filter SRR, before AMP and pan. On both routes, SRR comes after RATTLE.

## The sites

The plan named 0x1c6b9d and 0x1c6edc. Each is the 16-bit `R14 = dec(R14)` inside its scan loop, followed by the
loop's 48-bit, PC-relative, delayed branch. A SHARC hook writes a 48-bit JUMP, which would cut that branch in half. A
hook there would also run once per voice inside the loop. The sites used instead are the first 48-bit instructions after
each scan. Each is reached only by falling through and runs once a block:

| Site | PC | Displaced instruction | Resume (`.next`) |
| --- | --- | --- | --- |
| `dsp.voice.site.chain.after_pre_overdrive` | 0x1c6bab | `R7 = PASS R5, I2 = MODIFY(I5, M5)` | 0x1c6bae, the pre-filter SRR scan's loop head |
| `dsp.voice.site.chain.after_post_overdrive` | 0x1c6ee8 | `I3 = MODIFY(I5, M5)` | 0x1c6eeb, the post-filter SRR scan's loop head |

The hooks `dsp.voice.hook.chain.after_pre_overdrive` and `after_post_overdrive` are `replace` hooks. The stub runs the
displaced instruction as `R7 = PASS R5; I2 = I5; MODIFY(I2, M5)` (and `I3 = I5; MODIFY(I3, M5)`) and jumps to `.next`.

At both sites:
- No DO loop is active.
- MODE1 is 0x39011cf8: SIMD off, the secondary register sets selected and CBUFEN set, so a stub must set the L
  registers it uses to 0.
- I5 holds the table of the 32 voice block pointers, read with stride M6 = 1.
- R15 holds the block length, 32.

## The proof

Fixture `test/rattle-probe` (`tests/fixtures/modules/rattle-probe`). It hooks both sites and turns each sample of voice
block v into `x * gain[v] + bias[v]`. It also counts its calls and records the 32 block pointers.

Test `tests/fixtures/modules/rattle-probe/tests/rattle-sites.device.test.ts` passed three runs in a row. The numbers
are from the last run (`out/rattle-sites.json`). Captures are separate notes of track 1, so levels are compared as RMS
ratios; equal settings agree within 0.2 %.

- **Once a block, every voice.**
  - In 0.5 s of emulated time, PRE was called 761 times and POST 761 times. That is 750 blocks, plus the few that run
    while the test reads.
  - Both sites see a block length of 32.
  - Both see the same 32 distinct block pointers: 0x8045b3c0 + 0x80 v at this boot.
- **Track 1 is blocks 0 and 1.** Track 1 plays the card's mono 220 Hz test sample. Halving one block at POST gives
  this share of the RMS, on both channels:

  | Block | 0 | 1 | 2 | 31 |
  | --- | --- | --- | --- | --- |
  | RMS ratio | 0.7500 | 0.7499 | 0.9995 | 0.9999 |

  For a mono sample, both blocks carry the sample and each is half of what reaches both channels. Track t is blocks 2t
  and 2t + 1 ([finding 375](375-stock-voice-chords.md)). For a stereo sample they are L and R (step 1b).
- **Against the overdrive.** OVER swept up (six turns of 28 detents), both blocks multiplied by 4. A ratio of 4 means
  nothing nonlinear follows the site:

  | OD.RT | PRE | POST |
  | --- | --- | --- |
  | first end | 4.0019 | 4.0019 |
  | last end | 2.7678 | 4.0010 |

  **Correction (2026-12-12):** the sweep does not reliably reach the maximum. The stock encoder moves a value about one
  raw step per slow event and accelerates on fast ones ([finding 02](02-machines-and-parameters.md), knob problem), so
  where the six turns end depends on their timing, which load changes. The overdrive's output level for the same note
  was 0.078 in one run and 0.128 in another (a gate with 11 emulators). At the louder drive PRE at the last end was 2.35,
  and POST was 3.95 for both settings: four times both blocks then reaches a limit after the sites. The test proves the
  sites by ratios that hold at any drive: POST alike for both OD.RT settings and above 0.95 of 4, PRE equal to POST for
  exactly one setting, and below 0.8 of POST for the other.

  So the first end runs the overdrive before PRE (pre-filter) and the last end after it (post-filter). POST follows
  both overdrive scans. That the first end's label is PRE is **[O]** (the UI was not read).
- **Against the filter.** Filter type highpass at its highest FREQ, a bias of 0.25 on both blocks. The output's mean:

  | No bias | Bias at PRE | Bias at POST |
  | --- | --- | --- |
  | -6.4e-8 | 8.2e-8 (removed) | 0.0989 (passes) |

  **[C]** by step 1b: this does not separate PRE from the filter. The base-width filter after PRE removes a steady bias
  for every filter type, and with the filter skipped. Step 1b proves PRE before and POST after the filter with a bias
  step instead.
- **Generated blocks.** The patched sites inside FUN_1c642a execute with generated blocks on: the counters move.

Pitfall: in byte-addressed L2 data (`.PKDATA`), a `DM(n, Ia)` immediate offset counts 32-bit words, while
`MODIFY(Ia, n)` and register arithmetic count bytes. The first probe build wrote `DM(4, I0)` for byte offset 4, and
it landed at byte 16.

## Consequences for the plan

- **One call a block covers all 32 blocks.** The kernel pays its entry cost once a block, not once a voice. It can
  link both blocks of a track within the same block, without using the previous block's peak.
- **Mono samples.** Both blocks carry the same signal. When the two blocks' settings and states are equal, processing
  one and copying the result could halve the cost (to be measured in step 2). A stereo sample's blocks are L and R
  (step 1b), so this needs to know that the sample is mono.
- **SRR.** SRR follows RATTLE on both routes.

## Open **[O]**

- **Hardware.** The sites and their cost on the device.
- **Step 1b on this branch.** The track keyboard and CANOPY cases ran on main's services (step 1b below); on this branch
  they wait until `services/track-keyboard.dks` packs again.
- **Bit-exact bypass.** No paired render yet against an image without the probe. Here, bypass was compared only
  within the probed image.
- **Unknown role.** The DO loop at 0x1c6b46. Stage 0x1ccbd8 is the base-width filter (step 1b).

## Step 1b: machines, a stereo sample, the track keyboard and CANOPY

Test `tests/fixtures/modules/rattle-probe/tests/rattle-matrix.device.test.ts`, the same probe, emulator, 2026-12-01; its
four tests passed together in the final run. The numbers below are from its runs that day (`out/rattle-matrix.json`).
Machines and filters are chosen in MACHINE SEL
(FUNC + SRC; RIGHT turns it to the FLTR list), with the cursor read from the OLED: the list does not always open on the
held entry, and the first FUNC + SRC after a commit is swallowed while the page shows "Loading...". The type is read back
from the Sound (bytes +0xa2 and +0xa3). Row order of the lists **[D]**: SRC ONESHOT, WERP, STRETCH, REPITCH, SLICE, GRID
(types 0, 1, 2, 3, 6, 4); FLTR MULTI-MODE, LOWPASS 4, LEGACY LP/HP, COMB-, COMB+, EQUALIZER (types 0, 1, 4, 3, 5, 2).

- **Every filter type** **[D]**, ONESHOT, both blocks of track 1 halved. RMS ratio against the unit note (a second unit
  note: 0.9991 to 1.0005):

  | Filter (type) | PRE | POST |
  | --- | --- | --- |
  | Multi-Mode (0) | 0.4995 | 0.4994 |
  | Lowpass 4 (1) | 0.5000 | 0.5004 |
  | Equalizer (2) | 0.5002 | 0.5000 |
  | Comb- (3) | 0.5000 | 0.5007 |
  | Legacy LP/HP (4) | 0.4998 | 0.4996 |
  | Comb+ (5) | 0.4998 | 0.4996 |
  | skip, S = 0 | 0.5000 | 0.5006 |

  No stock type reaches the dispatch's skip (S = 0 at 0x1c6eb7): types 0 to 5 map to S 1, 3, 2, 4, 5, 6 (the table at
  0x2567a0 read back as `1 3 2 4 5 6`). The skip row sets the table's word of Multi-Mode to 0 for the measurement.
- **Stage 0x1ccbd8 is the base-width filter** **[D]**. FLTR page 2 holds DEL, KEY.T, BASE, WDTH, BW.RT and RSET, and
  BW.RT shows PRE FLTR by default, as SR.RT and OD.RT do on the FX page. It is the third pair of scans: pre-filter
  flags at DM(I6 - 22), post-filter scan from 0x1c6f01. So the base-width filter is between PRE and the filter (BW.RT PRE
  FLTR) or after POST (POST FLTR).
- **[C] The highpass proof of step 1a does not separate PRE from the filter.** A steady bias of 0.25 at PRE reaches
  the output as 0.0003 to 0.0012 for every filter type and with the filter skipped (S = 0: 0.0004), against
  0.0987 to 0.0992 at POST. The base-width filter is a highpass, and removes a steady bias even with BASE at its minimum
  (0.00004 with the filter skipped). The step 1a result "removed by the filter" is removed by the base-width filter.
- **The filter is between PRE and POST** **[D]**, from a step instead. BASE at its minimum, WDTH at its maximum. While
  track 1 sounds, a bias of 1 goes on, and the mean of the first 5 ms after it is compared with the 20 ms before it:

  | Filter | Step at PRE | Step at POST |
  | --- | --- | --- |
  | skipped (S = 0) | 0.3243 | 0.3424 |
  | Multi-Mode, highpass, FREQ at its maximum | 0.0002 | 0.3428 |

  The base-width highpass passes most of a fresh step; the filter's highpass removes it at PRE only.
- **Sample machines** **[D]**, Multi-Mode, both blocks halved at PRE and at POST, doubled at PRE, and a second unit
  note. The plain RMS ratio of a 200 ms capture is not enough for WERP, REPITCH and GRID: their separate notes moved by
  up to 30 % (GRID PRE x0.5 read 0.4510 to 0.5112 and its repeat 0.9231 in different runs, WERP POST x0.5 0.3590 once,
  0.5000 in another run). Separate notes are mostly the same signal shifted in time, so each note is aligned with the unit
  note (the lag of the best positive correlation within 20 ms) and the least-squares gain is taken over the overlap. Now and
  then a WERP note is not a shifted copy, at either site or as a unit note: in one try PRE x0.5 aligned to exactly 0.5 and
  POST x0.5 to 0.339, in the next POST to exactly 0.5 and PRE to 0.050. So a capture counts only when its normalized
  correlation with the unit note is above 0.9999, and is taken again up to five times:

  | Machine (type) | PRE x0.5 | POST x0.5 | PRE x2 | again |
  | --- | --- | --- | --- | --- |
  | ONESHOT (0) | 0.500000 | 0.500000 | 2.000000 | 1.000000 |
  | WERP (1) | 0.500000 | 0.500000 | 2.000000 | 1.000000 |
  | STRETCH (2) | 0.500000 | 0.500000 | 2.000000 | 1.000000 |
  | REPITCH (3) | 0.500000 | 0.500000 | 2.000000 | 0.999603 |
  | GRID (4) | 0.500000 | 0.500000 | 2.000000 | 1.000000 |
  | SLICE (6) | 0.500000 | 0.500000 | 1.999979 | 1.000000 |

  Every capture above correlates with its unit note above 0.999996; one WERP repeat (0.417) and one GRID repeat (0.958)
  were taken again. So every machine, STRETCH included (it renders through 0x1c5576), keeps track 1 in blocks 0 and 1
  at both sites. The deviations of the plain RMS ratios follow the note, not the site.

  Since 2026-12-11 the capture starts before the key goes down, and the 200 ms are cut from 60 ms after the note's first
  sample: the first above 1 % of the capture's peak, 2 to 5.5 ms into the capture. Where the output is not silent at the
  capture's start (the later notes of STRETCH and REPITCH) the cut is from the capture's start, about 4 ms early, which
  the alignment covers. The captures above started 60 ms after the key was acknowledged, a place in the note that the
  host decides. On the tree merged with upstream dace2cfff2, 12 runs with them took 0 to 18 of a run's 24 notes again,
  and three runs found no GRID note that matched in five takes (correlation 0.967, PRE x0.5 read 0.4664). Cut from the
  note's start, 9 runs took no note again (216 notes; four of the runs alternated with the old capture on an idle
  machine, one ran beside 72 busy loops). In the last five every correlation is 1.0000000 and every gain is within
  4e-11 of its value.
- **A stereo sample** **[D]**. A one-second stereo WAV on track 1 of a card built for the test: a 220 Hz sine on L and
  550 Hz on R. The output keeps them apart (the other channel's tone at 7e-6 of the level). The tone level of each channel
  against the unit note, a gain of 0.5 on one block:

  | Site and block | L (220 Hz) | R (550 Hz) |
  | --- | --- | --- |
  | PRE, block 0 | 0.50000 | 1.00000 |
  | PRE, block 1 | 1.00000 | 0.50000 |
  | POST, block 0 | 0.50000 | 1.00000 |
  | POST, block 1 | 1.00001 | 0.50000 |

  Block 2t carries a stereo sample's L channel and block 2t + 1 its R channel; for a mono sample both carry the sample.

### The track keyboard and CANOPY, on main's services

The three describes of the same test for the track keyboard and CANOPY passed together on 2026-12-01 in a worktree of
origin/main (ba40f2a3a) with the probe, its port anchors and this test added, emulator with the SHARC core. On this
branch they cannot run yet (below). Main's track keyboard has the stock chord prototype, hidden voices and helper groups
(findings 369 and 375). Levels are tone levels (Hann window) or RMS against a unit capture; L and R agree in every row.

- **Chord copies** **[D]**. KEYS POLY, CHRD MAJ, TRIG 9: track 1 alone (`tk_native_audio_active` 1), voices 0 and 1 on
  the chord path (`_cs_vmask` 3), two copies, shape word `0xc5`.

  | Setting | Root, 220 Hz | Third | Fifth |
  | --- | --- | --- | --- |
  | PRE, blocks 0 and 1 x 0.5 | 0.5001 | 0.5006 | 0.5007 |
  | POST, the same | 0.4998 | 0.5007 | 0.5009 |
  | PRE, every other block x 0 | 1.0003 | 1.0017 | 1.0019 |
  | POST, the same | 0.9980 | 0.9940 | 0.9958 |
  | a second unit chord | 1.0003 | 1.0018 | 1.0020 |

  The copies are in the owner's two blocks at both sites: core/dsp-voice adds them into the owner's block right after
  its render (finding 375). The final run, the three describes together, gave 0.4999 to 0.5021 with the blocks halved
  and 1.0001 to 1.0091 with every other block silenced; the copies vary most between notes.
- **Hidden voices** **[D]**. CHRD PLAY, TRIG 9 then TRIG 13 (220 and 330 Hz), no helper (active 1), the second key on
  hidden voice 1 of track 1 (word `0xc6`, gate open). Both notes are at 0.4999 to 0.5001 with blocks 0 and 1 halved at
  PRE or POST, and at 0.9999 to 1.0001 with every other block silenced at either site.
- **A helper track** **[D]**. A group of track 1 with track 2, its first eligible helper, applied as in
  `pool.device.test.ts`; TRIG 9 and TRIG 11 (220 and 277 Hz) held together, both tracks active:

  | Setting | TRIG 9, 220 Hz | TRIG 11, 277 Hz |
  | --- | --- | --- |
  | PRE, blocks 0 and 1 x 0.5 | 0.5003 | 1.0009 |
  | POST, the same | 0.4994 | 1.0004 |
  | PRE, blocks 2 and 3 x 0.5 | 1.0008 | 0.5004 |
  | POST, the same | 1.0003 | 0.4993 |
  | PRE, every other block x 0 | 1.0005 | 1.0005 |

  A helper's note is in the helper's own blocks 2h and 2h + 1, not in its owner's. The DSP knows the owner from the
  track keyboard's pool map, which `_tk_pool_receive` (`track-pool.s` of core/track-keyboard) takes from the frame once a
  block: `_tk_pool_mask` held 2 (track 2 is a helper) and nibble 1 of `_tk_pool_owners_low` held 0 (its owner is
  track 1). A non-helper's nibble is empty, so the mask decides. Both words are local to `track-pool.s`.
- **CANOPY** **[D]**. CANOPY on track 1 (MACHINE SEL, the last entry), MIDI note 57 held on channel 1 and captured
  continuously:

  | Setting | RMS ratio |
  | --- | --- |
  | PRE, block 0 x 0.5 | 0.7499 |
  | PRE, block 1 x 0.5 | 0.7500 |
  | PRE, blocks 0 and 1 x 0.5 | 0.5001 |
  | POST, the same | 0.5002 |
  | PRE, every other block x 0 | 0.9999 |
  | POST, the same | 0.9984 |
  | the held note again | 0.9999 |

  CANOPY's voice is in blocks 0 and 1 at both sites, each half of both channels, as a mono sample is.
- **For RATTLE.** Track t's sound is in blocks 2t and 2t + 1 at both sites for every machine, filter, chord copy,
  hidden voice and CANOPY. A helper's notes are in the helper's blocks, so the helper's blocks must take the owner's
  settings, with filter state of their own: either the control link stages the owner's record for the helper track
  while the group holds it, or the kernel reads the pool map at PRE.

Why not on this branch **[D]**: `patchkit pack core/services/track-keyboard` stops at 111,428 bytes against the
109,568-byte staging buffer. On main the file is 90,752 bytes (image 67,808, 2,505 relocations). On this branch it has
81,178 bytes of code, 2,981 of read-only data and 3,036 relocations of 8 bytes each, a fifth of the file. The older
packed file in `dist/modules/dt2` is not loaded by the branch's image ("service track-keyboard is not in the load
table"). CANOPY's card fails with it: canopy.dkm needs the track-keyboard service, while `instrument.dks` itself packs
(76,152 bytes, as on main). Unreferenced code is already dropped (`ld -r --gc-sections` from the exports), and the
64-bit compiler helpers the arpeggiator's tick arithmetic pulls in are about 1.1 KB. A fix belongs to the track
keyboard's own work **[O]**: trimming or moving code (b5953ccd8 moved `track-step-keys.c` into the image adapter), a
compact relocation format (patchkit and the runtime loader), or a second service file.
