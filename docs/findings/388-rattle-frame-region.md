# 388. RATTLE step 4e: no two free frame words beside CANOPY's glide

Step 4e of the [RATTLE plan](../plans/rattle-track-fx.md) wants RATTLE's per-block update in a 2-word region of the ColdFire's block
frame, taken from core/dsp-link's chunk area (16 payload words a chunk down to 14). In an image with core/instrument-play (CANOPY) and
core/track-keyboard, which RATTLE requires from step 4f, those two words are taken: CANOPY's glide frame needs 18 of the chunk area's
19 words whenever the link is idle. Work on 4e stopped there; option 2 below was chosen after a proof that the pad halfword before
the tail is free. Digitakt II OS 1.17, 2026-12-02. Marks as in `docs/FINDINGS.md`: **[D]** read in this branch's sources, the DSP
firmware database, or measured once in the emulator.

## The frame tail with every provider [D]

The ColdFire sends 0xabc bytes a block, of which the stock fills 0x802 (wire halfwords 0..0x400; finding 23). core/dsp-link's tail
starts at the first whole word, ring byte 0x804: 174 words. `dl_tick` (`runtime/platform/dsp-link/src/cf/dsp-link.c`) lays the
providers out from the frame's end at fixed offsets, and the DSP side caps a chunk's payload to match (`DL_POSITION_LIMIT`,
`src/dsp/dt2.s`). The owner's image set with core/rattle (`patchkit apply`, cf.expansion 546,740 of 1,396,736 bytes) links every
provider below.

| Ring bytes | Words | Writer (ColdFire) | Reader (DSP) |
| --- | --- | --- | --- |
| 0x802..0x804 | a halfword | none: the pad before the first whole word (wire halfword 0x401) | none |
| 0x804..0x850 | 19 | core/dsp-link's chunks while a transfer runs (2 header words, at most 16 payload words, a check); while the link is idle, CANOPY's glide frame (`ip_write_glide_frame`, core/instrument-play `glide.c`): a magic word, 8 words of pitch deltas, 4 of target tags, 4 of live gestures, a check, 18 words | the link's receiver; `_iv_portamento_frame` (`glide.s`, at 0x804, checks the magic and the XOR of 16 words) |
| 0x850..0x864 | 5 | core/track-keyboard `tk_pool_link_write`: the stock-chord shape word, the pool map (4) | `_tk_pool_receive` (`TK_CHORD_SUFFIX` 0x850) |
| 0x864..0x8b4 | 20 | core/relay-track `relay_write_frame`: 4 timing words, 16 command or file words | `_relay_receive` |
| 0x8b4..0x9b4 | 64 | core/phrase-control or core/loop-control `phrase_write_frame` (`PH_CONTROL_WORDS` 64) | `_phrase_receive` |
| 0x9b4..0x9fc | 18 | core/instrument-play `instrument_write_lock_frame` (`ML_WORDS` 18) | `_iv_lock_stage` |
| 0x9fc..0xa7c | 32 | core/midi-events `instrument_write_frame` (`MT_WORDS` 32) | midi-events `block.s` |
| 0xa7c..0xabc | 16 | core/pattern-position `pp_write_frame` | `_pp_block_entry` |

- **The geometry is fixed** once core/track-keyboard is linked: `dl_tick` reserves all six regions (155 words) whether or not the
  others are linked, so the chunk area is 19 words in every image with the track keyboard.
- **Every region is used to its end** by its owner. Nothing is free but the pad halfword and, while the link is idle and the glide
  runs, the chunk area's last word (0x84c).
- **The glide needs 18 words.** `dl_tick` writes it only while the chunk area has `words >= 18`. The plan's two words leave 17: the glide
  frame would never be sent, `_iv_portamento_frame` would find none in any block, and CANOPY's native and live portamento following
  (`play.s` calls `_iv_portamento` per voice) would stop. Without core/instrument-play in the image there is no conflict.

## Options for the owner

1. **The glide in 17 words** (core/instrument-play, `glide.c` and `glide.s`): for example the magic and a 16-bit check share one word.
   RATTLE then takes the plan's 2 words (chunk payload 14 words, largest transfer 114,688 words). This changes installed CANOPY code; both
   halves are in the image, so the image installs alone.
2. **One word for RATTLE and the pad halfword**: 48 bits a block, every block, owned by RATTLE alone: the track (4 bits), the step flag
   (1), the seven values (36: DRIVE, TONE, SAG and RAT 7 bits each, CAB x OUT x ROUT = 150 combinations in 8 bits) and a 7-bit check
   (the plan has about 23 bits of tag and check). The glide keeps its 18 words and the link's chunk payload goes from 16 to 15 words
   (largest transfer 122,880 words). The DSP reads the pad as the high half of ring word 0x200. A duplicated frame (a late ColdFire
   block interrupt sends the queue again) repeats an absolute update and changes nothing. Changes core/dsp-link only (CF and DSP objects,
   both in the image). Proved free below.
3. **One word, an update over two blocks**: as 2 without the pad; a trig's change reaches the DSP one block (0.67 ms) after OVER's.
4. **Window 5 as now**, with the values taken at the trig's copy and due event but sent from the UI task: not in the frame of OVER's
   change (UI pass and transfer latency, several ms or more).

## The choice: option 2 (2026-12-02)

Option 2, after the proof below that no stock code reads the pad: the only option with stock-exact timing that leaves CANOPY's glide frame
alone and changes the image only. core/dsp-link reserves tail word 18 (ring byte 0x84c) for `rattle_write_frame` in every geometry
(`DL_RATTLE_WORD`), so its chunk area is 18 words: the glide's 18 while idle, a chunk of 15 payload words while a transfer runs (the DSP
side's `DL_POSITION_LIMIT` with `_rattle_receive` in the image: 174 - 159). The largest transfer is 8192 chunks of 15 words, 122,880
words; one word more is refused before its first chunk (`DL_E_GEOMETRY`).

## The pad is free [D]

**Static (DT2 1.17 DSP, the firmware database; the DSP blob is 1.16's, finding 23).** The receive DMA lands the 0xabc-byte frame in one
of two buffers, `0x264220` and `0x265220` (`FUN_1c778a`, finding 04 lane G1). Their readers:
- the block handler (`FUN_1c74cd` at `0x1c750a`) reads word 0, the command;
- `render_frame` (`FUN_1c2b24`) copies the stock data into its working copy `0x2558dc` (`0x1c2c71..0x1c2c8d`, again at
  `0x1c305a..0x1c3078`): 512 SIMD pairs of sign-extended short words (halfwords 0..0x3ff), then one more short word read and stored
  (`0x1c2c86`/`0x1c2c8d`, short-word accesses in the database): 0x802 bytes, halfword 0x400 the last. The pad is never read there;
- `render_frame` reads the buffer directly at short-word 17, `0x94 + 2 t`, `0x73c + 2 t`, `0x75c + 2 t`, `0xda + 0x60 t` (the track
  pages) and the short word at modifier `0x39d`: all below byte 0x800;
- the fork's own receivers read from byte 0x804 up (the link, the glide, the track keyboard, RELAY, the phrase, the locks, the instrument
  packet, the position).
The working copy's readers (absolute addresses and resolved pointers in the database, in `FUN_1c24e9`, `FUN_1c2b24` and `FUN_1c3289`)
reach `0x2560d0` (byte 0x7f4) at most; nothing reads or writes `0x2560de` (where halfword 0x401 would be).

**In the emulator** (`tests/fixtures/modules/frame-pad-probe/tests/pad.device.test.ts`, image test/frame-pad-probe, core/pattern-position
and core/health; results in `out/frame-pad/`). The probe takes RATTLE's place in core/dsp-link and writes the pad on every block: a
constant (0xa5c3), then a 16-bit LFSR (another value every block); the runs without it leave the pad as the stock does.
- Stock track 1 (the card's sine) with trigs on steps 1, 5, 9 and 13, 2.3 s from PLAY: the two runs without the probe give the same
  samples, and both runs with it too (maximum difference 0 after onset alignment); the 16 tracks' parameter mirrors and the TX frame's
  0x802 bytes are the same after every run. Both receive buffers hold the value in the high half of word 0x200 (`a5c3` under the stock
  halfword 0x0000); render_frame's working copy has 0 where halfword 0x401 would be. 76 s.
- CANOPY on track 2 beside the stock track 1: the glide frame is taken in every run (`_iv_portamento_values` nonzero), the mirrors and
  the TX frame are the same, and the pad reaches the receive buffers but not the working copy. CANOPY's PCM differs from run to run by
  itself (0.23 between the two runs without the probe; 0.16 and 0.29 with it), so its PCM is recorded, not compared. 521 s.

## Not done

The rest of step 4e: the copy client at `FUN_4002d438`, `rattle_due`, the UI pass, the queue and tail writer, the SHARC receiver, cook,
step and glide, the removal of window 5, its tests and measurements.
