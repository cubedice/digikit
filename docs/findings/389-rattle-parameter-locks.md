# 389. RATTLE step 4f: parameter locks in stock lock lanes

Step 4f of the [RATTLE plan](../plans/rattle-track-fx.md): every RATTLE control takes a lock on a trig, as a stock knob does, and the
lock plays in the frame of the trig's stock locks. In RAM the locks are stock lock lanes of the track, which hold RATTLE's codes; on
the card they are not lanes but a typed entry `RTLK` in core/track-keyboard's record stream. Digitakt II OS 1.17, 2026-12-03. Marks as
in `docs/FINDINGS.md`: **[D]** read in this branch's sources or the firmware database, or measured once on the host or in the emulator;
nothing here ran on hardware.

## The codes [D]

A track's RATTLE locks take at most three of its lanes (finding 385: the stock lane of an index is per track), each with two or three
controls in one 15-bit code. A field is 0 when its control is not locked, else the value from the control's low end plus 1.

| Lane (index) | Controls | The number `n` | Largest `n` |
| --- | --- | --- | ---: |
| 0 | RAT, DRIVE | RAT * 129 + DRIVE | 16,640 |
| 69 | TONE, SAG | TONE * 129 + SAG | 16,640 |
| 70 | CAB (3 choices), OUT (25 values), ROUT (2) | (CAB * 26 + OUT) * 3 + ROUT | 311 |

- `n` = 0 is no lock: the step's value stays -1. Else the code is `(n - 1) / 255` in the high byte and `(n - 1) % 255 + 1` in the low
  byte, which is never 0. A stock value is `x << 8` (finding 385), so a stock lock of index 0 never reads as RATTLE's, and the largest
  code is 0x4141: positive, as the stock's "no lock" is -1.
- A lane of index 0 is RATTLE's when every step is -1 or a RATTLE code (`ours`, `src/cf/lock.c`); one with a stock value stays a stock
  lane everywhere below. Indices 69 and 70 have no stock lock on an audio track's Sound (finding 385), so their lanes are RATTLE's on
  tracks 1 to 16.
- `src/cf/lock.c` holds the codecs; `tests/lock-codes.ts` is their TypeScript twin, which the device tests read lanes with. The host
  harness checks every field combination of the three lanes.

## Recording and clearing [D]

- **A turn with trigs held** (`ui.c` `lock_turn`, on the extension page's H and on every cell of the detail view) starts from the first
  held trig's value (its lock over the Sound's value) and writes the turned value as a lock on every held step, through the stock
  wrapper `0x40054ad4(editor, step, index, value)` (clear: `0x40054b1a`); the editor is `0x4003f304(0x400428ea(project), track)`.
  `rattle_lock_edit` checks first that the track has the lane of the index or that one of the pattern's 80 lanes is free, and rolls
  back what it wrote when a stock write fails; a refusal shows the stock text "Lock mem full!" and changes nothing. The Sound keeps its
  values. The held step is marked edited, as a stock lock edit marks it, so its release does not toggle the trig.
- **Live recording** (RECORD + PLAY) follows the stock, measured on OVER in the emulator: a turn changes the Sound and records a lock of
  the new value on the track's current step (the sequencer state's byte +0x15b + track), whether or not that step has a trig.
- **Clear**: an encoder pressed and released with trigs held and not turned clears that control's lock on the held steps, as a stock
  encoder's release does (on the extension page H clears RAT; a press and turn is the coarse step).
- **Everything else is stock**: trig, track and pattern copy, paste and undo, trig delete, the lock counts and the trig LEDs carry the
  lanes as any lock (the device test checks each against stock OVER on the same trigs).

## Playback [D]

The stock due events carry a trig's locks to the frame handler (event +0x54: a list of `{u16 index, s16 value, u32}` entries). follow.c's
due client (step 4e, finding 388) now decodes RATTLE's codes from that list at both due sites: at a note trig the track plays its Sound's
values (kept without locks, `rt_base`) with the trig's locks over them, so the next trig without a lock restores the Sound; at a trigless
lock trig (`0x4002e358`) the locks go over the values the track plays and hold until its next note trig, as a stock trigless lock does.
A step's change goes into the frame where OVER's lock goes (the emulator test finds both in the same TX frame). A sound lock plays the
pool Sound's RATTLE values (step 4c) with the trig's locks over them.

## On the card [D]

The stock writes a lane as its save table's id byte (the low byte of the entry for its index at `0x40213a50`, the FX track's at
`0x40213880`): 0 for index 69, which loads back as a second lane of index 0, and 1 for index 70, which loads as an LFO1 SPEED lock. So
RATTLE's lanes are converted in both stock lane writers:

| Writer | Callers | Hook |
| --- | --- | --- |
| one lane `0x400dc94e(dest, src, -, index, track)` | the working copy at every lock change (`vfunc_17` `0x40040c3c`) | `cf.project.hook.lanes_write_one` at its entry (8 bytes): RATTLE's lane becomes an unused entry (ff ff) and the stock code is skipped; any other lane runs the stock code (replayed prologue) |
| all lanes `0x400dc804(dest, src)` | the pattern serializer `0x400dc894`, the working copy's whole updates | `cf.project.hook.lanes_write_all` (8 bytes): replaced by `rattle_lanes_write`, the stock loop with RATTLE's lanes written as unused entries |

- **The payloads stay**: an unused entry's 256 bytes belong to core/track-keyboard's record stream (`track-record.c`: the TKR1 tail,
  then the payloads of the ff ff entries in order), so both writers leave them alone and write only the two header bytes.
- **`RTLK`** is a typed entry of that stream after the TKPT record (`rattle_lock_entry`, the track keyboard's writers ask for it through
  a weak symbol with interrupts masked): version 1, the lane count, then per lane its position (0..79), `track | kind << 4 | dense << 7`
  and either a count and that many (step, code) triples (sparse, up to 79 locks) or the 128 codes in 15 bits each, MSB first (dense, 240
  bytes); a CRC-16 (CCITT, init 0xffff) closes it. A lane costs at most 242 bytes and frees 256, so `RTLK` always fits; the largest
  entry (48 dense lanes) is 11,626 bytes, the size of its static buffer.
- **The load** (`rattle_lock_load`, called by `tk_pattern_fw_load` before the track keyboard reads its stream) rebuilds each lane at its
  saved position when that entry of the record is unused and the track has no lane of the index (else the first free lane; a stale entry
  that a stock firmware saved its own lane over is dropped), and sets the lane map and the lock counts.
- **The working copy**: a lane write into a working-copy record that touches RATTLE (or a record with an `RTLK` to drop) marks the
  pattern for the track keyboard's working-copy rewrite (`tk_pattern_fw_dirty`), which writes the stream with `RTLK` two seconds later.
- **Without core/rattle** the stock loader skips the unused entries: no lock of index 70 comes back as LFO1 SPEED, and the RATTLE locks
  are not played (as the RATTLE values of a Sound are not, step 4c).

## The preset save of a held trig [D]

SAVE P-LOCK AS PRESET calls `0x40047d00(result, project, track, step)`, which writes every index 0..70 of the trig into the saved Sound:
RATTLE's codes in indices 0, 69 and 70. A hook at its entry (`cf.track_steps.hook.lock_snapshot`, 6 bytes; `lock.s`) runs the stock
code, then `rattle_lock_snapshot` gives the new Sound back the source Sound's indices 0, 69 and 70 and, as its RATTLE values, the
source's values with the trig's locks over them. The source is the last Sound the firmware copied whole (the 0x450 copy that
`rattle_copied` sees) when it is the track's, else the track's Sound in the live kit.

## Tests [D]

- Host (`tests/cf.test.ts`, the `lock` cases of `cf_harness.c`): the codes of every field combination of the three lanes and the
  values no code reads; the due event's locks; both lane writers (RATTLE's lanes as unused entries, their payloads untouched, the
  stock lanes with their save ids); `RTLK` sparse and dense round trips and its CRC (the check value of CRC-16/CCITT-FALSE, and the
  nibble table against the bitwise form); the rebuild (a position taken, a stale entry dropped, a track that has the lane already, 48
  dense lanes into an empty pattern); the capacity bound; the preset snapshot; the due client (a note's lock, the restore at the next
  note, a trigless lock held until the next note, an edit over a playing lock) and a sound lock (the pool Sound's values, the trig's
  lock over them, the kit Sound back at the next trig).
- Emulator (seven files `tests/rattle-locks-*.device.test.ts`, which Nx runs in parallel, on a rig of their own, `tests/locks-rig.ts`;
  DT2 1.17, with the SHARC core for `-held`, `-copies`, `-live`, and `-canopy`; track 1
  the card's 220 Hz sine with trigs on steps 1, 5, 9 and 13, the card's project has a trig on step 6). Each file makes the locks its
  sections need with the held turns and the live recording of `-held` and `-live`:
  - `-held`: a held turn of H on step 5 records RAT 100 in lane 0 beside a stock OVER lock on that trig; at playback a PC probe at
    core/dsp-link's `dl_forward_frame` finds RATTLE's step to RAT 100 in the very TX frame whose OVER is the lock's, and the
    restore at the next trig (step 6) in the frame where OVER is restored;
  - `-held`: a trigless lock trig on step 3 with DRIVE 100 holds until the note of step 5; steps 9 and 13 held together take TONE 10 (lane 69);
    an encoder released with step 13 held clears its TONE and step 9 keeps it;
  - `-copies`: the stock trig copy and paste carries the RATTLE lock as it carries OVER's (and the repeated paste leaves both, as stock does);
    `-pattern`: track copy, paste and undo, and pattern copy, paste and undo carry the lanes and take them back;
  - `-live`: live recording (RECORD + PLAY) on track 3: OVER's turns record locks on the playing steps and change the Sound, and so do RAT's;
  - `-store`: SAVE P-LOCK AS PRESET of held step 5, loaded onto track 4: RAT 100 with the Sound's other values, and the Sound's parameter 0
    as it was (no lane code saved into it);
  - `-store`: the working copy after the lock changes: track 1's RATTLE entries unused, `RTLK` in the record's stream; DigiKit's restart with
    the boot record writer alone (`DKRT_SAVE_MODE` 2) brings the locks back (3 lanes rebuilt);
  - `-live`: all 80 lanes taken: a held turn of ROUT is refused ("Lock mem full!") and nothing changes;
  - `-cold`: a project save, a fresh emulator on the written card and the stock project load: the lanes rebuilt, track 3's live-recorded lock
    back, track 1's lanes of indices 0, 67 (OVER) and 69 and no other (no LFO1 SPEED lock from a lane of 70), and the saved
    record's entries of track 1 OVER's alone;
  - `-canopy`: beside CANOPY on a CANOPY track: CANOPY's packed COLOR lock (index 26) and RAT 100 on step 5 in one trig; at playback CANOPY's
    capture takes its packed lock without error and RATTLE's update carries RAT 100; CLEAR LOCKS (FX + PLAY with the trig held) takes
    both; the pattern reload from Temp brings both back. In one merge-gate run (2026-12-12) the stock reload did not run after
    FUNC + NO, though the decoder took all four key edges; 49 runs since, 11 at once, reloaded. The test now records the steps of
    the stock reload that ran (finding 122) and photographs its toast.
- **Not in the emulator: a sound lock.** The stock PRESET POOL list that a held trig's LEVEL turn opens took none of the test's
  panel turns or keys (it stayed on "(NO PRESET LOCK)"), so the test makes none; the host case above covers RATTLE's part (a sound
  lock is the firmware's mirror copy of the pool Sound at the trig, finding 385).

## Cost [D]

The owner's image set (`patchkit apply`, then `preflight`: OK): cf.expansion 571,572 of 1,396,736 bytes (553,892 on main
`3833e5c8b`: +17,680, of which `RTLK`'s buffer is 11,626 of bss); container 1,642,656 bytes (443.3 KB free); `dsp.l1` 4,560 and
`dsp.l2` 658,968 bytes (no DSP code changed). core/rattle's object: text 18,234, rodata 251, data 18, bss 36,710 bytes (main: 12,808,
170, 17, 24,791); core/track-keyboard's +236 bytes of text. No seam changed.

## Differs from the plan

- **Live recording changes the Sound**: the plan's "live recording on the playing step" is the stock behaviour measured in the emulator,
  which also changes the Sound; RATTLE does both, as OVER.
- **The clear is the encoder's release**, not its press: the stock clears a lock when the pressed encoder is released without a turn.
- **The source of the preset save** is the last whole Sound copy the firmware made, not a lookup: `0x40047d00` gets only the track and
  the step.
- **`RTLK` is built with interrupts masked**, inside the track keyboard's writers (its save hook masks them throughout, its
  working-copy writer for the record write), because the save task can interleave with the UI task and the entry's buffer is shared.
  The scans test a code without dividing and the CRC goes a nibble at a time. Superseded in step 4h
  ([finding 391](391-rattle-lock-cost.md)): a dense pattern's build took about a million instructions, so both writers now build it
  with interrupts enabled, each in a buffer of its own.
- **A sound lock** is tested on the host only (above).
