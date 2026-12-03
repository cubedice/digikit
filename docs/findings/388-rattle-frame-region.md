# 388. RATTLE step 4e: no two free frame words beside CANOPY's glide

Step 4e of the [RATTLE plan](../plans/rattle-track-fx.md) wants RATTLE's per-block update in a 2-word region of the ColdFire's block
frame, taken from core/dsp-link's chunk area (16 payload words a chunk down to 14). In an image with core/instrument-play (CANOPY) and
core/track-keyboard, which RATTLE requires from step 4f, those two words are taken: CANOPY's glide frame needs 18 of the chunk area's
19 words whenever the link is idle. Work on 4e stopped there for the owner's decision. Digitakt II OS 1.17, 2026-12-02. Marks as in
`docs/FINDINGS.md`: **[D]** read in this branch's sources; nothing here ran.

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
   both in the image). **[O]** Whether the stock DSP code reads the high half of ring word 0x200 (stock halfword 0x400 is its low half)
   was not read; finding 23 (S4b) counted the pad among the 698 bytes no stock code writes.
3. **One word, an update over two blocks**: as 2 without the pad; a trig's change reaches the DSP one block (0.67 ms) after OVER's.
4. **Window 5 as now**, with the values taken at the trig's copy and due event but sent from the UI task: not in the frame of OVER's
   change (UI pass and transfer latency, several ms or more).

## Not done

The rest of step 4e: the copy client at `FUN_4002d438`, `rattle_due`, the UI pass, the queue and tail writer, the SHARC receiver, cook,
step and glide, the removal of window 5, its tests and measurements. Only the transport depends on the choice above; the rest of the
plan's design stands.
