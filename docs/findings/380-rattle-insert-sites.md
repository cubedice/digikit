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
| stage 0x1ccbd8, pre-filter | scan from 0x1c6bc4, flags at DM(I6 - 22); CALL at 0x1c6c2f | role **[O]** |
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
  and 2t + 1 ([finding 375](375-stock-voice-chords.md)). That they are L and R for a stereo sample is **[O]**: no stereo
  sample was played here.
- **Against the overdrive.** OVER at its maximum, both blocks multiplied by 4. A ratio of 4 means nothing nonlinear
  follows the site:

  | OD.RT | PRE | POST |
  | --- | --- | --- |
  | first end | 4.0019 | 4.0019 |
  | last end | 2.7678 | 4.0010 |

  So the first end runs the overdrive before PRE (pre-filter) and the last end after it (post-filter). POST follows
  both overdrive scans. That the first end's label is PRE is **[O]** (the UI was not read).
- **Against the filter.** Filter type highpass at its highest FREQ, a bias of 0.25 on both blocks. The output's mean:

  | No bias | Bias at PRE | Bias at POST |
  | --- | --- | --- |
  | -6.4e-8 | 8.2e-8 (removed by the filter) | 0.0989 (passes) |

  PRE is before the filter, and POST after it.
- **Generated blocks.** The patched sites inside FUN_1c642a execute with generated blocks on: the counters move.

Pitfall: in byte-addressed L2 data (`.PKDATA`), a `DM(n, Ia)` immediate offset counts 32-bit words, while
`MODIFY(Ia, n)` and register arithmetic count bytes. The first probe build wrote `DM(4, I0)` for byte offset 4, and
it landed at byte 16.

## Consequences for the plan

- **One call a block covers all 32 blocks.** The kernel pays its entry cost once a block, not once a voice. It can
  link both blocks of a track within the same block, without using the previous block's peak.
- **Mono samples.** Both blocks carry the same signal. When the two blocks' settings and states are equal, processing
  one and copying the result could halve the cost (to be measured in step 2).
- **SRR.** SRR follows RATTLE on both routes.

## Open **[O]**

- **Hardware.** The sites and their cost on the device.
- **Step 1b.** Not yet covered:
  - filter types, the comb filters and type 0 (bypass), whose skip lands inside the filter loop, ahead of POST
  - the other sample machines, and STRETCH
  - CANOPY
  - chord copies and hidden voices
  - a stereo sample
- **Bit-exact bypass.** No paired render yet against an image without the probe. Here, bypass was compared only
  within the probed image.
- **Unknown roles.** The DO loop at 0x1c6b46 and stage 0x1ccbd8.
