# 385. RATTLE as a Track FX of the Sound: the firmware facts (step 4a)

Step 4a of the [RATTLE plan](../plans/rattle-track-fx.md). The owner's decision of 2026-12-02 ("Make it work similarly to other
track fx", then "Sounds and parameter locks") makes the seven values part of the track's Sound and lets them take parameter locks
as OVER does. This finding settles the firmware facts that design rests on. Digitakt II OS 1.17. Static facts are pinned by
`tests/patchkit/test_rattle_sound_sites.py` (image bytes); the emulator facts come from
`runtime/platform/rattle/tests/rattle-facts.device.test.ts` (results in `out/rattle-facts/facts.json`). Nothing here ran on hardware.
Marks as in `docs/FINDINGS.md`: **[D]** read or measured once, **[C]** corrects an earlier reading, **[O]** open.

## The Sound record has no room left for a CANOPY Sound [D]

- The Sound writer `0x400dba94` zero-fills record positions 0..89 (`+0x1c`, 0xb4 bytes) and writes 69 parameters through the save
  permutation `0x40213a50`; the loader `0x400db3b2` reads positions 0..76 through `0x40213b64`. Stock's 69 positions (position 0
  is the dummy parameter's), CANOPY's 20 (4..28 step 4, 77..89) and position 32 (which must stay zero: it is the last load of
  parameter 0) are all 90. CANOPY's formats 4 and 5 also use 0 and 90, and its format 3 fills 295 of the 296 bits of bytes 1..37
  (`sound-compact.h`). RELAY's payload (`0xd1 'RLY'`, bytes 0..21 and a CRC at 38..39) is under RELAY's own CRC.
- A Sound whose payload neither CANOPY nor RELAY uses has positions 4..28 step 4 free: 14 bytes, which stock never writes and loads
  only into the dummy parameter 0. That is RATTLE's payload.

## Containers with room [D]

- **The kit record's tail.** The kit serializer `0x400dbdca` writes version 4 and the tail magic at `+0x573a`; the loader
  `0x400db898` checks both and reads nothing after `+0x573e`; the project file keeps kits at `0xae0200` in steps of `0x5800`
  (`0x400df81e`, `0x400df844`). 194 bytes of every kit record are neither written nor read.
- **The gap after the pool.** The pool block is a version word and 128 Sound records of 0x455 at `0xda5a00` (`0x400dbd7c`,
  `0x400df8d6`; the loader reads them from `0xda5a04`, `0x400dfbdc`); the next block starts at `0xdc8600` (`0x400df722`,
  `0x400df9da`). 380 bytes, `0xdc8484..0xdc8600`, are neither written nor read.
- **A +Drive preset slot.** `MmcFs::vfunc_13` `0x40131cda` puts the Sound record at +5 of a zeroed 0x45a-byte buffer; `FUN_401309a6`
  writes 0x45a bytes to the slot (`0x40130a1e`); `FUN_4012f8c0` reads 0x45a bytes back (`0x4012f91c`). A slot's sector is
  `(slot + 0x2400) * 8` (`0x4012f8a4`), the sector both calls take, so the 0x45a bytes start the slot and 2,982 of its 4,096 bytes
  are neither written nor read. A trailer there for CANOPY and RELAY presets needs two hooks, on those two lengths. The owner's
  answer of 2026-12-02 ("If there's no spare room it's fine") holds as the fallback if those hooks are not wanted. **[O]** what the
  file system writes into the rest of the slot's last sector.

## Lock lanes 0, 69 and 70 in the stock code [D]

- The set-lock routine `0x40040702` takes track < 16, step < 128 and index < 0x47 (71) and one of 80 lanes; the lane map is
  `track * 71 + index` (`+0x50a0`). The trig's lock list `0x400d6916` collects indices 0..70; the due event's application
  `0x400d9368` writes any of them into the track's parameter mirror (`0x80003362 + 0x8e t`), the smoother's target
  (`0x8000dd40`) and the locked mask (`0x47db461c + 12 t`).
- The frame handler copies four runs of the smoother's output into each track page of the TX frame (`0x4002eb8c..0x4002ebd6`):
  indices 25..34, 35..48, 49..61 and 64..68. Indices 0, 62, 63, 69 and 70 never reach the DSP.
- **The lane's id on the card is the low byte of its save table entry**, in both lane writers: `0x400dc94e` (one lane, index up to
  0x46, no bound against the table's 69 entries) and `0x400dc804` (all 80). Index 0 saves as id 0 and loads back as index 0. Index
  69 reads the table's 70th word, which is the load table's first, 0: it saves as id 0 and loads as index 0. Index 70 saves as
  id 1, the position of LFO1 SPEED: it would load as an LFO1 SPEED lock. The lane loader `0x400dc60a` takes ids up to 0x4c and
  leaves the slot of any other id free.
- **The working copy takes a lane at every lock change**, not only at a save: the set-lock routine notifies
  `PatternParamLocksParamChangedInfo(index, track)`, and `PatternParamLocks::vfunc_17` (`0x40040c3c`) writes that one lane with
  `0x400dc94e` into the storage mirror, or all lanes with `0x400dc804` ("Lock mem full!" when it fails). So a converter for lanes
  69 and 70 must sit in both writers, not only in the pattern serializer's hook.
- The page view's lock paths ask the parameter's class first: the held-trig get (`0x40069f24`), set (`0x4006a6c6`) and clear
  (`0x4006a762`) call vfunc 35, `0x4006a3d0` (bit 0 or bit 3 of the class word: not lockable), so the send cells (indices 69 and 70,
  the Delay class) neither show nor record a lock.
- The parameter codes: an empty machine cell is code 0, whose index is -1, which the set-lock routine refuses; only 'None' (0x13) and
  'Trig Note' (0x14) have index 0 (`FUN_400da03c`, rows at `0x4020f59c`).
- The preset NameView (`0x400b64da`, "ENTER PRESET NAME") saves the snapshot `0x40047d00` when its step field (`+0x46c4`) is not
  negative; the snapshot writes the step's lock of every index 0..70 into the copied Sound's parameters (`0x40047ea8`), so RATTLE's
  lanes would land in the saved Sound's 0, 69 and 70.

## The due events and the frame [D]

- Both applications of a due event's locks sit behind the list test that CANOPY's capture hooks: `0x4002e348` (the first site, the
  call at `0x4002e358`) and `0x4002e5c2` (the second, `0x4002e5d2`).
- A trig's Sound is the event's `+0x40` (a sound lock's pool Sound), else `+0x3c`, else the live kit's track Sound (`0x4002e242`).
  A note copies it into the mirror with `FUN_4002d438` when the table `0x8000470c + 4t` holds another Sound (`0x4002e4fa`).
- The block interrupt handler sends the TX frame `0x80005348` near its start (`0x4002dd74`, offset 0x68: the call core/dsp-link's
  `dl_frame_hook` takes, writing the tail first), and builds the next frame after the due events.

## In the emulator [D]

`rattle-facts.device.test.ts`: an image with core/rattle and core/health on the emulated DTII with the SHARC core; the boot
project's pattern A01 cleared, track 1 (the card's 220 Hz sine, SAMPLE) with trigs on steps 1, 5, 9 and 13, the project's tempo
102. Each run plays 2.3 s from PLAY (steps 1 to 13) after a short PLAY and STOP, captures the PCM and arms PC probes at PLAY.

- **The run-to-run floor is 0.** Two runs without locks give the same samples (265,920, maximum difference 0, onset shift 0).
- **Lanes 0, 69 and 70 change nothing that is heard.** Planted on steps 1 and 5 of track 1 as the set-lock routine writes them
  (header, values, lane map, counts): the PCM is identical to the run without them (maximum difference 0), no MIDI byte leaves on
  DIN or USB, and a write guard on the indices 69 and 70 of the 16 live Sounds (the fx send amounts) saw no write.
- **The stock applies them all the same.** A probe after the second due site's call (`0x4002e5d8`) read track 1's parameter
  mirror: after step 1's trig indices 0, 69 and 70 held the planted `0x1234`, `0x2a55`, `0x0137`; after step 5's `0x2101`, `0x0101`,
  `0x7ffe`; after steps 9 and 13 (no locks) 0 again, restored from the Sound. The smoother's entries took the same values.
- **The control.** An OVER lock (`0x7f00`) on steps 1 and 5 changes the PCM by up to 0.18 (12.6 dB louder): the comparison sees a
  lock. It sent no MIDI either (the card's default MIDI settings).
- **The frame's order.** For each of the four due events of track 1: the handler run sent its frame once before the event (12,188
  to 13,816 instructions after the handler's entry), built the next frame after the per-track copy loop (`0x4002ecf8`, 32,632 to
  32,822 instructions after the event), and the next run sent it (74,241 to 75,869 after the event). So a word the frame tail's
  writer puts in at the next send travels with the stock values of the same due event.
- **A trigless lock takes the first due site.** A lock trig on step 3 (FUNC and the TRIG key in grid recording) with an OVER lock
  and a planted lane 0 hit `0x4002e358` once a bar with track 0; the note trigs hit only the second site.
- **The project save writes the lanes with the stock ids.** FUNC + SETTINGS, YES ("SAVE ALL PATTERNS AND PROJ SETTINGS?")
  serialized the patterns into a heap image (`0x400dc894` called from `0x400df7b8` with record `0x43f54eb0` for A01, the lanes by
  `0x400dc804` at `+0x10a04`): the entries of the planted lanes read `00 00`, `00 00` and `01 00`, index 70 as id 1.
- **A lock change reaches the working copy at once.** A turn of OVER with step 1 held called the set-lock routine (index 0x43,
  values 0 and 0xa00), and `PatternParamLocks::vfunc_17` (return `0x40040cbe`) called the lane writer `0x400dc94e` for index 67 and
  track 0 into `0x409ae29c`, which is A01's lanes in the working copy (`0x4099d588 + 0x310 + 0x10a04`). Its entry there read
  `4a 00`: id 74, OVER's save table position. The planted lanes, which sent no notification, were not in the working copy.
- **The sound save of a held trig takes every lock of the trig.** The PRESET key with step 1 held opens SAVE P-LOCK AS PRESET (the
  +Drive slots); YES on a slot reached the NameView `0x40070688`, which called the snapshot `0x40047d00` for track 0 and step 0, and
  the snapshot's lock store `0x40047ea8` ran 4 times: OVER and lanes 0, 69 and 70. That save goes through the Sound writer, whose
  table has no position for 69 and 70, so the send amounts cannot leak through it; the saved Sound's RATTLE values should be the
  trig's (plan step 4f).
- **Clearing a held trig's locks takes RATTLE's lanes with the others.** The page key and PLAY with step 1 held (on the extension
  page, then on page 1 after planting again) cleared OVER and lanes 0, 69 and 70 of step 1 alike ("CLEAR LOCKS").
- **No SRC cell locks index 0.** Turning the eight encoders of the SAMPLE machine's SRC page with step 5 held called the set-lock
  routine with indices 25, 26, 28, 31, 32, 33 and 34; the empty cell called nothing.
- **Step 1's event is built at STOP.** A lane planted while the sequencer stood still (no notification) was not in step 1's event of
  the next PLAY, only from the PLAY after a further PLAY and STOP; step 5 had it at once. The test therefore plays and stops once
  before each run.

## For the design

- Lanes 0, 69 and 70 hold: at playback they reach the mirror and the smoother but not the DSP, the PCM, MIDI or a Sound's 69 and
  70; the stock's own lock clear, held-trig lock paths and sound save treat them as locks. The lane-0-only fallback is not needed
  on these grounds.
- RATTLE must convert its lanes in both lane writers, `0x400dc94e` (the working copy at every lock change) and `0x400dc804` (the
  serializer, and the working copy's whole-pattern updates), not only in the pattern serializer's hook: unconverted, a lane of 70
  reloads as an LFO1 SPEED lock and a lane of 69 as a second lane of 0.
- The frame tail's writer at the next send carries a due event's result in the same frame as the stock values (plan step 4e).
- The sound save of a held trig needs RATTLE's values in the saved Sound (the snapshot's return, plan step 4f).

## Open [O]

- Hardware.
- A set of a lane of 69 or 70 through the stock routine, as RATTLE will do it, was not driven: its notification goes to
  `PatternParamLocks::vfunc_17` (the lane writer, above) and `FUN_40041002`, which calls `FUN_400d7244` (not read).
- The frame itself: a PC probe that read track 1's part of the TX frame (`0x80005348 + 0xd8` on) at the send gave the same words in
  every run, the OVER run included, so it measured nothing and was dropped; the PCM is the evidence.
- MIDI with CC output turned on (no lock sent MIDI with the card's settings).
- Whether a lock set through the stock routine while stopped reaches step 1 of the next PLAY.
- A pool save of a held trig's sound, if the firmware has one.
