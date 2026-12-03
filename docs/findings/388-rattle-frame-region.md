# 388. RATTLE step 4e: the DSP follows the Sound in the block frame

Step 4e of the [RATTLE plan](../plans/rattle-track-fx.md): the DSP takes a track's RATTLE values where and when it takes OVER's. The
plan wanted RATTLE's per-block update in a 2-word region of the ColdFire's block frame, taken from core/dsp-link's chunk area (16
payload words a chunk down to 14). In an image with core/instrument-play (CANOPY) and core/track-keyboard, which RATTLE requires from
step 4f, those two words are taken: CANOPY's glide frame needs 18 of the chunk area's 19 words whenever the link is idle. Option 2
below was chosen after a proof that the pad halfword before the tail is free, and step 4e was built on it. Digitakt II OS 1.17,
2026-12-02. Marks as in `docs/FINDINGS.md`: **[D]** read in this branch's sources or the DSP firmware database, or measured once on the
host, the SHARC rig or in the emulator; nothing here ran on hardware.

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
| 0x864..0x8b4 | 20 | core/relay-track `relay_write_frame`: 4 timing words (word 0, unused before, carries the stock note edges since main's #56, written by `dl_tick`), 16 command or file words | `_relay_receive` |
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

## Step 4e as built [D]

**The update.** 48 bits a block in tail word 18 (W) and the pad (P), written by core/rattle's tail writer `rattle_write_frame` (core/dsp-link
calls it in the block interrupt, after the providers and before the stock driver sends):

| Bits | Field |
| --- | --- |
| W 25..31, 18..24, 11..17, 4..10 | DRIVE, TONE, SAG, RAT |
| W 0..3 | the track |
| P 8..15 | CORS = (CAB x 25 + OUT + 18) x 2 + ROUT, 0..149 |
| P 7 | the step flag |
| P 0..6 | the check: the top 7 bits of (W ^ (P >> 7) << 23 ^ 0x2c1b3c6d) x 0x9e3779b1 |

Settings without values go as the initial values with RAT 0. An all-zero W and P carry check 0 against a computed 79, so a frame without
RATTLE's update is refused; a CORS past 149 is refused too.

**ColdFire** (`src/cf/follow.c`, `follow.s`):
- *The copy client.* A hook at the stock mirror copy `FUN_4002d438` (sound, track), after both of its checks and before the Sound goes into
  the track's table (`cf.param.hook.mirror_copy`, site `0x4002d46c`, `ports/fw/param.toml`): the track takes that Sound's values and an
  update with the step flag is queued. It runs in the frame handler's due events, so the update goes out in the frame that carries the
  stock values of the same event (finding 385).
- *The due client* `rattle_due` (core/lock-watch): a note trig of a track whose last update was a glide steps it to its values, as a stock
  trig steps the parameters an edit marked. Trigless locks wait for 4f.
- *The UI pass* (the image tick `rattle_tick`): a track whose followed Sound's values changed (a load, a paste, a reload, a stock copy into
  it) glides to them. A track follows the Sound its last trig copied; until a trig copies one after a boot it follows the live kit's
  Sound it found.
- *The edits* (`rattle_edit`, the views): the edited Sound is the live kit's, and the track glides at once. A track that plays the Sound
  it follows as it was takes the edited Sound whole. After a pattern selection, before the track's next trig, the edited Sound is the
  new pattern's: the track then takes only the controls the edit changed, on top of what it plays, as stock OVER does (below, "An edit
  after a pattern selection"; until 2026-12-02 it took all seven values of the edited Sound).
- *The tail writer*: a pending step first, then a pending glide (round robin among the tracks), else the next track in turn: every track
  is refreshed every 16 blocks. k tracks queued in one block reach the DSP over k blocks.

**SHARC** (`src/dsp/rattle.s`):
- *The receiver* `_rattle_receive`, called from core/pattern-position's early block hook (beside `_tk_pool_receive`, inside its saved
  registers), keeps an update whose check and CORS hold and that differs from its track's last (W and P); a repeat (the refresh, or a frame
  that came twice) and a refusal change nothing. Counts in `_rt_rx`: kept, repeated, refused.
- *The cook* `_rt_cook`, in the PRE call of the same block (one update at most): cook.c's arithmetic operation for operation (four
  exp2 series, the makeup table), into the track's record. cook.c stays as the host model and leaves the image.
- *Step and glide.* A step takes the targets at that block: the mix moves linearly across the block (as the stock OVER stage takes a new
  value), the drive, tone gains, pre-emphasis and sag at the block boundary. A glide moves the mix and those parameters 3 % of the way a
  block (a one-pole of 0.97, about 22 ms) and settles them within 0.02 % (the mix within 1/2048). CAB keeps its 8-block crossfade; a ROUT
  change passes a wet track through dry at RT_STEP a block, both ways. State words 25..31 hold the parameters now, their motion and the
  pass through dry.
- *Removed:* RATTLE's window-5 buffer `_rt_stage` and its `link_buffers` entry, the publish (`_rt_ready`, `_rt_publish`), `src/cf/link.c` and
  the ColdFire cook in the image. Window 5 stayed in core/dsp-link without a user until the owner had it removed (2026-12-02): the
  registry `link_buffers`, `dl_send_buf`, the DSP's window-5 dispatch and patchkit's field kind `own` are gone (finding 382's note).

## Step 4e: proof [D]

- **Host** (`tests/cf.test.ts`, 16): the follow cases (`tests/cf_harness.c` through the real store: the boot, a queued switch that a
  track without a trig ignores, a copy as a step, two copies in one block over two frames, steps before glides, the due client, an edit,
  a load over the followed Sound, the refresh in turn) and the encoding against the rig's (`record.ts` frameUpdate) at every control's
  edges.
- **Rig** (`tests/follow.rig.test.ts` and the updated kernel, bench and L1 tests, 18 pass, 8 s): the SHARC cook equals cook.c on 224
  value sets with no difference at all (the 1e-6 bound is not needed); the receiver refuses an empty frame, a flipped bit in W, the check
  or the step flag and a CORS of 150, keeps an update, repeats it as a repeat, keeps the same values as a step, and after the DSP's
  state is wiped the next refresh brings the record back; a step puts the targets in place at the end of the block that takes it; a glide
  of DRIVE 40 to 100 is 3 % of the way after one block and 63 % after 33 blocks (22 ms), and settles after 271 blocks.
- **Emulator** (`tests/rattle-follow.device.test.ts`, image core/rattle, core/pattern-position and core/health with `fx.dks`; 221 s;
  `out/rattle-follow/follow.json`; 175 s with the window of the section below). A01: track 1 with trigs, OVER and RAT up; track 2 OVER
  and RAT up (BR too since that section), no trigs. A02: track 1 with trigs, OVER 0, no RAT; track 2 OVER 0 (and DRIVE 70).
  - *A queued switch*, a PC probe at `dl_forward_frame` on every frame from the boundary: track 1's OVER in the TX frame went from 18432
    to 0 in frame 592 after the boundary (finding 384: 588), and RATTLE's update in that same frame was track 1's step to A02's values.
    Track 2's OVER stayed 18432 and its updates stayed A01's RAT, without a step, through the 3,759 frames.
  - *Stopped*: selecting A02 left the stock mirror's OVER, RATTLE's values and the DSP's record; a TRIG key copied A02's Sound into both
    (one copy, one step); a turn of RAT reached the DSP's record within 100 ms, as a glide.
  - *The DSP's state lost* (records, state and the receiver's last updates zeroed with the emulator stopped): both tracks' records were
    back 100 ms later.
  - *Stats rows* (stats on, rows 12 and 13): with track 2 engaged and nothing changing, 762 blocks gave 762 repeats, no update kept and
    none refused (PRE 859, POST 604 instructions a call in the emulator); twelve turns gave 9 updates kept over 3,298 blocks.

## Step 4e: cost [D]

| | Before (window 5) | Step 4e |
| --- | --- | --- |
| An idle block (rig instructions) | PRE 65 + POST 57 = 122 | PRE 61 + POST 57 + the receiver's repeat 41 = 159 |
| A block with one update | the publish and a scan: +482 over idle | the receiver 44 and the cook and a scan: +611 over idle |
| The cook | on the ColdFire, soft float | 214 instructions on the SHARC |
| A voice block, all 16 tracks engaged | full 582, crossfade 859 | full 592, crossfade 871, silent 64 |
| cf.expansion, the owner's image set | 546,740 | 541,220 of 1,396,736 |

The window-5 transfer also cost core/dsp-link's chunk handling and a UI-task transfer per change; the frame update costs the tail writer
in the block interrupt every block (not measured on the ColdFire).

## An edit after a pattern selection [D]

2026-12-02, the owner's "yes wait": an edit made after a pattern selection and before the track's next trig must do what stock OVER does.
The views edit the live kit's Sound, which after a selection is the new pattern's, while the track still plays the Sound its last trig
copied.

**Stock**, in the emulator (a scratch probe on the image of this test, then `tests/rattle-follow.device.test.ts`): track 2 has no trigs;
A01's Sound has BR and OVER up, A02's has both at 0. After selecting A02 the track's raw mirror (`0x80003362 + 0x8e t`, indices 64 BR and
67 OVER) and its TX frame keep A01's BR and OVER. An OVER turn in A02's view writes A02's turned value (the Sound's own, at Sound byte
+0x98) into the mirror and the frame at once; BR keeps A01's value until the track's next trig, and a TRIG key then copies A02's Sound
whole.

| | Stopped | Playing (A02 queued and started) |
| --- | --- | --- |
| Probe: OVER in the mirror and frame, A01's to the turned A02 value | 18432 to 2304 (Sound 0 to 0x900) | 18432 to 4608 (0x900 to 0x1200) |
| Probe: BR after the turn | 18432 (A01's) until a TRIG key, then 0 | 18432, still 2.5 s later |
| Test: OVER, BR after the turn | 27648 to 768; BR 23040 kept; the TRIG key gives BR 0 | 27648 to 1536; BR 23040 kept 1 s later |

So the turned parameter is heard at once and the Sound's other parameters wait for the trig: possibility (b) of the owner's question,
not (a). Before the change RATTLE took all seven of A02's values at a RAT turn (the probe: DRIVE 40 to A02's 50).

**RATTLE now** (`src/cf/follow.c`): a track that plays the Sound it follows, as it was, takes the edited Sound whole, as before. Otherwise
it takes only the controls the edit changed, on top of the values it plays (the initial values when it has none), glides to them at once
and keeps following the Sound its last trig copied, until its next trig copies the edited Sound whole. The UI pass now compares the
followed Sound with `rt_seen`, its values as the track last took them, so it still glides on a load, paste or reload of that Sound but
leaves such an edit alone. In the test (track 2 plays A01's RAT 20 and DRIVE 40; A02's DRIVE is 70): stopped, a RAT turn gave RAT 2 with
DRIVE 40 and the DSP's mix 2 within 100 ms, as a glide and no step; the TRIG key then gave DRIVE 70, RAT 2 as a step. Playing: RAT 4 with
DRIVE 40, the same 1 s later. Host: `tests/cf_harness.c`'s follow cases.

## Step 4e: where it differs from the plan

- **The update is 48 bits, not two words** (option 2 above): a 7-bit check instead of about 23 bits of tag and check, and the link's chunk
  payload goes from 16 to 15 words (largest transfer 122,880 words), not to 14.
- **The step's in-block ramp is the mix's only.** The drive, the tone gains, the pre-emphasis and the sag take a step at the block
  boundary; the plan's optional linear ramp across that block (about 160 instructions a track) is not built for them.
- **The glide** is 3 % a block for the mix and the five parameters alike, and settles at 0.02 % of the target (the mix at 1/2048), so the
  idle early-out comes back once a glide ends.
- **An edit made the track follow the edited Sound** (fixed 2026-12-02, below): the stock writes only the turned parameter into the
  mirror, RATTLE took all seven values of that Sound. They differed only after a pattern selection, before the track's next trig.
- **`rattle_due`** steps a glided track at its next note and does nothing else until the locks of step 4f.
- **The DSP reset** is tested as RATTLE's DSP state wiped: the emulator has no DSP reset of its own, and after a real one core/dsp-link
  revokes its sender for the rest of the ColdFire's boot (its README, "DSP reset revocation"), so no frame comes until a restart.
- **The cook** is 214 instructions, not about 150.
- **Window 5 stayed** in core/dsp-link without a user; only RATTLE's buffer, its entry and link.c went with step 4e. The owner then had
  window 5 removed (2026-12-02, finding 382's note).

## Step 4e: open [O]

- Hardware.
- The tail writer's ColdFire cost in the block interrupt (every block), and the copy client's at a trig.
- Locks (4f): the due client applies a trig's RATTLE lanes on top, and a trigless lock at the first due site.
- k tracks changing in one block reach the DSP over k blocks: 16 tracks switching Sound at one trig take 16 blocks (11 ms) to all arrive,
  steps first.
