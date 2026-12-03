# 384. RATTLE values per pattern (step 4)

Step 4 of the [RATTLE plan](../plans/rattle-track-fx.md): the seven values of a track (DRIVE, TONE, SAG, CAB, OUT, ROUT,
RAT) belong to the pattern's track, as a stock parameter of the track does, and travel with the project. Digitakt II OS
1.17, 2026-12-02. Tested on the host and in the emulator with the SHARC core; nothing here ran on hardware. Marks as in
`docs/FINDINGS.md`: every result is **[D]** unless it is marked otherwise.

## Where the values are kept

**The choice.** A typed entry, `RTTL`, in the extension of the pattern's record: the bytes of the v4 pattern record that the
stock loader skips (the tail and the payloads of the unused lock entries, [finding 371](371-track-keyboard-pattern-storage.md)),
where the track keyboard already keeps its settings. The other places do not hold per-pattern project data:
- The settings record is device scope and holds 8 KiB ([finding 63](63-settings-store.md)).
- The project service's `.dkp` ([digikit-project](../plans/digikit-project.md)) is not on the device. It keeps module settings of
  at most 1 KiB a value, and has no working copy.
- The record extension is per pattern. It goes with the project save and load, the pattern reload, the firmware's working copy,
  and every stock path the track keyboard already follows.

**The plan's "no RATTLE byte goes into an Elektron file"** is read as: no byte in a field the stock format defines, and nothing in
a Sound record or a Sound file. The entry's bytes do lie in the project's pattern records: stock firmware skips them on load and
drops them on its own save, so a project opened on stock firmware loses RATTLE and otherwise loads **[O]**: the owner decides
whether that reading stands.

**The container** (core/track-keyboard `src/track-record.c`). The extension is one stream: the tail's 302 bytes, then 256 bytes
of each lock entry the stock writer marks unused, in their order.
- The tail's header is `TKR1` and the length of the track keyboard's `TKPT` record, which opens the stream. The length is now 0
  when the keyboard has nothing for the pattern.
- Typed entries follow the TKPT record: a 4-byte tag, a big-endian 2-byte length, the payload. Every write ends them with a zero
  tag, so the older bytes of a lock payload are not read as an entry.
- A track keyboard of an earlier image reads the length the header gives and nothing after it. It takes a length of 0 as no
  record, so a pattern with RATTLE values alone takes none of its heap. Its own save clears the tail when it has nothing, which
  drops RATTLE's entry. When it rewrites a TKPT record of the same length, an entry in a lock payload after it stays: the values
  RATTLE saved last.

**The entry** (core/rattle `src/cf/store.c`): version 1, the mask of the tracks with values (u16), 7 bytes for each such track,
a CRC-16/CCITT. A track at the initial values is not in it. One track is 18 bytes with tag and length, all 16 are 123.

**Capacity.** A pattern whose 80 lock entries are all in use (the densest) leaves the tail: 302 bytes. The largest entry fits
beside a keyboard record of up to 179 bytes. When the two do not fit, the keyboard's record is kept and RATTLE's entry is left out
of that save (`tk_entry_info[1]`); the keyboard's own refusal when its record alone does not fit is unchanged. Host test
`native_record_entries` (track-keyboard) checks a dense record: the largest entry beside 179 bytes, the refusal at 200, the
native locks untouched.

## In memory

`rattle_store`: one block of the firmware heap, 18,692 bytes, taken at the first value that is not the initial one (an image
whose project has no RATTLE values takes none): 128 patterns of 16 tracks of 8 bytes, and 16 temporaries.

The values follow the stock operations through the paths the track keyboard uses:

| Stock operation | Path | RATTLE |
| --- | --- | --- |
| a copy of a whole pattern or track (paste, undo, clipboard, swap) | core/copy-watch, memcpy of 0x1db8c or 0x6a5 bytes | carries the values; a copy into memory that is no pattern of the project keeps them in a temporary sealed with a hash of the copied bytes |
| a fill of a pattern (clear) | core/copy-watch, memset and bzero | none |
| the native pattern reset | core/track-keyboard's reset hook (`tk_pattern_fw_reset_hook`) | none |
| the native track clear | core/track-keyboard's track clear hook (`tk_pattern_fw_track_clear_hook`) | the track has none |
| the record writer (project save, working copy) | core/track-keyboard's save hook | writes the entry (`rattle_pattern_entry`) |
| the record loader (project load, pattern reload, the working copy at boot) | core/track-keyboard's load hook | takes the entry, or none (`rattle_pattern_load`) |

The pattern reload of the PATTERN menu (`FUN_400481d6`) reads the record from the card and calls the loader `0x400dc702`, the
hooked site (static reading; not driven in the emulator **[O]**). Page reload (the page key and NO) and the track sound reload
restore Sound parameters; RATTLE is pattern data and they leave it.

## Following the patterns

A track plays the values of its pattern (`rattle_track_pattern`): while the sequencer runs, the pattern of the track's current step
(the stock tick's playing table, `cf.pattern.site.playing_lit`); stopped, the scheduled pattern. `rattle_follow` runs at the start
of each link tick and sends every track whose pattern's values differ from those it sent last. That covers a pattern change, a queued switch
(each track when its first step of the new pattern becomes current), a paste, a clear, an undo and a load. A view edit sends at
once.

**A queued switch.** The stock tick moves a track to the new pattern when it schedules the track's first step of it, ahead of
the audio. The record follows that move within a UI pass: in the emulator it changed 34 to 43 blocks (23 to 29 ms, four runs,
sampled every 6 ms) before the boundary core/pattern-position commits, which belongs to the frame that carries the new pattern's
first step. So the first note of the new pattern starts with the new values, and the last 25 ms or so of the old pattern's sound
take them as well. The records are not staged ahead: the DSP has no notion of the switch. A switch applies like a fast knob turn: the kernel ramps RAT,
CAB and ROUT crossfade, and DRIVE, TONE, SAG and OUT step at a block boundary, which is the click risk of a switch between very
different values.

The views show the values of the pattern the track plays, so H and the detail view show the new pattern's after a change.

**The working copy.** The firmware writes a pattern's record into its working copy only when it sees a change of its own data
([finding 374](374-track-keyboard-working-copy.md)), and a RATTLE change is none. In the emulator, A03's record there still had no
extension after a paste onto it, a clear, an undo and a project save, so its pasted values did not come back after a restart.
Every change of a pattern's values but a load (an edit, a paste, a clear, an undo, a reset) now marks the pattern
(`rattle_unwritten`); two seconds after the last change `rattle_follow` writes the marked patterns there, one a UI pass, with
`tk_pattern_fw_work_write`. Whether the stock data of such a paste reaches the working copy before a power-off is the firmware's
matter and is not checked here **[O]**.

The Track FX page's operations carry H: the FX key held and RECORD copies the track's RAT, STOP pastes it (again: undo), PLAY sets
it to 0 (again: undo); the stock handler then runs its own operation on the page's stock parameters. Randomize (the page key and
YES) does not reach H.

## Stock reference: a queued switch and its ramp

What a stock Track FX parameter does at a queued pattern switch, measured for OVER (Sound mirror index 67, finding 02) on the
emulated DTII 1.17 with the SHARC core; the reference for RATTLE's own link. RATTLE's timing above is unchanged by this section.

**The path to the SHARC [D]** (static reading, checked against memory in the emulator):
- The frame handler (`vector_191_handler` `0x4002dd0c`) keeps a raw mirror of each track's Sound parameters at `0x80003362 + 0x8e t`
  (Sound + 0x14, 0x8e bytes, index i at + 2i). It copies a track's Sound there at a trig with `FUN_4002d438` (calls at `0x4002e50c`
  and `0x4002e574`), and only when the Sound differs from the one in its table at `0x8000470c + 4 t` (the table finding 02 names)
  or the table holds 0. Otherwise the trig applies only the parameters marked changed (`FUN_400d9210`). An edit of the live kit's
  Sound writes the mirror at once.
- A per-frame smoother (`FUN_400d9406`) runs over the mirrors and returns `0x80005b50`: track t's index i is halfword 17 + 71 t + i.
- The SPI2 TX frame's track page (`0x80005348 + 0x60 t`) takes four runs of the smoother's output: + 0xda indices 25 to 34, + 0xfa 35
  to 48, + 0x116 49 to 61, + 0x130 64 to 68. So BR (64) is at + 0x130, SRR (65) at + 0x132 and OVER (67) at + 0x136. **[C]** Finding
  04 reads the page as index 25 onward without gaps; that holds only for its first run (the sample slot, index 28, at + 0xe0).
- Finding 04's ColdFire addresses (read on 1.16) hold on 1.17: the literals `0x80003362`, `0x80005348`, `0x80005b50` and
  `0x80003cd0` are in 1.17's frame code, and the values read back as the kit's.

**A queued switch [D]** (five runs of an image with core/rattle, core/pattern-position and core/health, one of them with
core/track-keyboard as well; A01 OVER 72 to 108, A02 OVER 0; track 1 with trigs on steps 1, 5, 9 and 13 of both patterns, track 2 with none; sampled
every 23 to 26 frames):
- The live kit (`*0x80004704`, finding 61) moves to A02's kit in the boundary frame that core/pattern-position commits. In the same
  sample the table entry of track 1 goes to 0.
- Track 1's OVER reached the TX frame 588 frames (392 ms) after the boundary in four runs and 591 in the first. In the same sample
  the table took A02's track 1 Sound, so the change was a trig's copy. It was not the trig on the new pattern's first step but a later
  one (with the table at 0 the frame handler copies the live kit's Sound at the next trig). Why the first step's trig did not copy
  is **[O]**: probably it is handled before the live kit moves in the same frame.
- Track 2 (no trig) kept A01's OVER for the whole run (60 samples after the boundary, about 1.5 s): stock changes a track's Track FX
  at a pattern switch only at a trig of that track.
- With and without core/track-keyboard the same, to the frame.
- Stopped, selecting another pattern does not change the mirror. A trig (a TRIG key) copies the new Sound. An encoder turn writes the
  mirror at once.

**Step or smooth at a switch [D]:**
- The trig's copy steps. TX went from 18432 to 0 within one sample (25 frames). The smoother's glide would still be above 8,000
  there. `FUN_400d9210` and `FUN_400d9348` write the smoother's state with the value; `FUN_400d9164`, which `FUN_4002d438` calls
  after its copy, was not read.
- On the SHARC the overdrive stage (`dsp.voice.fn.overdrive`, `0x1cb3d8`) reads each block's target and moves from the last one
  linearly across the block (32 samples) [D static]. So a switch is a one-block linear ramp at the trig.
- BR (stage `0x1cdd8b`) and SRR (`0x1cdecb`) take the same ColdFire path (indices 64 and 65). Whether their stages also ramp
  within the block was not read **[O]**.
- An encoder turn glides. The smoother is a one-pole of about 0.97 a frame: 51, 36, 25, 18, 13 at about 11.5-frame steps, a time
  constant of about 33 frames (22 ms).

**Against RATTLE today [D]:**
- RATTLE's record changes 23 to 29 ms before the boundary, on every track with or without a trig.
- At the change RAT ramps by at most 1/15 a block, DRIVE moves half way a block, and TONE, SAG and OUT step at a block boundary.
- Stock's reference for a new link: a track takes the new pattern's values in the frame of its first trig that copies the new
  pattern's Sound. A track with no trig keeps the old values. The value steps, and the DSP stage ramps it across that one block.
  An edit glides with a time constant of about 22 ms.

## Stock reloads: where they read the saved state [D]

Static reading of DTII 1.17; only the pattern reload's loader was run in the emulator (through the project load, not the menu).
- **Sources.** Every stock reload reads the card, through the file system's slot read `FUN_4012f23a`. It reads either the project's
  slot ("Proj") or slot 0x80 ("Temp"). The slot must exist (`FUN_4012f106` answers 5). Temp must also carry the project's save stamp
  (`FUN_4012f16a` against `FUN_40041c66`), else "Prj must be re-saved". The RAM arena (the working copy, finding 374) is not Temp,
  so the working-copy writes of the track keyboard and RATTLE do not change what a reload restores.
- **Temp is written** by the project save (the project's slot, then 0x80), after a project load, by the temp save `FUN_40047fe6`
  ("Ptn/Kit/Seq. saved to Temp Area" or "Proj"), and after a reload from Proj (the reloaded pattern and kit go to Temp:
  `FUN_40047ee0`, `FUN_400437a2`).
- **The PATTERN menu's reloads** (`FUN_400482f4`, from `MainScreenView` and the menu's actions):
  - a sequence reload (`FUN_400481d6`) reads pattern record k (sector `(k * 0x15c00 + 0x200) >> 9`, 0x15c00 bytes) into a buffer
    and loads it with `0x400dc702`, the loader core/track-keyboard hooks;
  - a kit reload (`FUN_40044536`) reads kit record k (sector `(k * 0x5800 + 0xae0200) >> 9`, 0x5800 bytes; kit 0x80 when project
    setting + 0x114 bit 0 is set) into `0x409908e4` and loads it into the live kit with `FUN_400db898`;
  - "Ptn" reloads both, "Seq." the sequence alone, "Kit" the kit alone.
- **The page reload and the track sound reload** both use `FUN_400484dc(project, Temp, kit k, track t, parameters)`:
  - the page reload is the page key with NO (`FUN_40069e36` via `FUN_40048778`; FilterPageView and SourcePageView have their own
    callers); the track sound reload comes from `TrackSelectionView` via `FUN_400487e2`;
  - `FUN_400484dc` reads kit record k from Temp into a heap buffer and loads it into a temporary kit;
  - with no parameter list it copies the track's whole Sound (0x450 bytes) with the hooked memcpy ("Track sound reloaded");
  - with a list (a page) it copies the listed parameters one halfword at a time ("Params reloaded").
- **Consequence for RATTLE in the pattern record.** Its entry follows a sequence reload, which stock Track FX does not. It does not
  follow a kit, sound or page reload, which stock Track FX does. Values kept with the track's Sound would follow those reloads
  with the Sound.

## Cost

| Object | text | data | bss |
| --- | --- | --- | --- |
| core/rattle ColdFire | +4,720 | 0 | +239 |
| core/track-keyboard image | +796 | +9 | +408 |
| core/copy-watch | +84 | | |

About 6.3 KB of `cf.expansion`, and the heap block of 18,692 bytes once a project has RATTLE values. No arena change and no
seam change: `rattle_fx` stays version 1, the track keyboard's seam table and `services/fx.dks` and `services/track-keyboard.dks`
are unchanged, so the image installs alone.

## Proof

- **Host.**
  - `tests/cf.test.ts` (14 pass), the store cases of `tests/cf_harness.c`: the initial values take no store; the entry's round
    trip, CRC, version and length checks, and values past their ranges stored as their limits; save and load between patterns;
    pattern and track copies between patterns and through clipboards (a changed clipboard no longer matches its seal), an undo
    buffer, the native track clear, pattern reset and fill, 16 temporaries and the 17th, a load into a buffer copied on.
  - The track keyboard's host tests: `native_record_entries` (the dense record, a length of 0, another owner's entry before
    RATTLE's, entries in the free locks' payloads, every write ending the entries).
- **Emulator** (`tests/rattle-persist.device.test.ts`, one session with core/rattle, core/track-keyboard and core/health, and a
  cold boot; `out/rattle-persist/`):
  - The boot project (no RATTLE entries): no store, nothing loaded.
  - A01 track 1 RAT 100 and DRIVE 90, A02 track 1 RAT 30: each pattern keeps its own; the DSP has the selected one's.
  - The queued switch A01 to A02 while playing: the published record took A02's values 34 to 43 blocks before the committed
    boundary (the stock tick's move, above); no transfer refused, the PCM finite, its peak 0.36.
  - Pattern copy and paste A01 onto A03, undo, paste again, clear, undo: A03's values each time, the DSP following.
  - Track copy and paste in grid recording, undo, track clear, undo.
  - The Track FX page: copy on track 1, paste on track 3 (RAT only), undo; clear on track 1 (RAT 0, DRIVE kept), undo;
    randomize leaves the values.
  - The project save wrote the entries (`tk_entry_info`); A01's record in the working copy holds `TKR1`, length 0, `RTTL` of 12
    bytes.
  - The working copy: RAT 77 on A01 track 4 without a save; every marked pattern written; a restart that writes the boot record
    alone: A01's tracks 1 and 4, A02's track 1 and A03's pasted track 1 came back.
  - The cold boot from the saved card and the stock project load: 3 entries loaded, all 12 pattern tracks checked as saved, the
    edit after the save absent; the DSP has A01's values.
- **The owner's image set** (`patchkit apply` with the modules of the installed images and core/rattle) fits: `cf.expansion`
  519,304 of 1,396,736 bytes used (844302b3a: 513,048, so +6,256), container 452.8 KB free (844302b3a: 455.8 KB).

## Open **[O]**

- Hardware.
- The reading of "no RATTLE byte goes into an Elektron file" (above).
- A pattern too dense for both records saves without RATTLE's entry and says nothing on the panel.
- The pattern reload, driven in the emulator.
- The heap block is never given back.
