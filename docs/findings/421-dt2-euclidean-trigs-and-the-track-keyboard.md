# Digitakt II Euclidean trigs and the Track Keyboard

Measured on the Digitakt II emulator (**[D]**), each state once, from a
temporary block at the end of the Track Keyboard MIDI device test. The
track was its MIDI track; the notes are the note-ons read from `midi.out`.
The pattern had 128 steps (eight pages) at 102 BPM. The later sections
add reads of one pattern on the hardware and of the stock builders.

## The page [D]

**FUNC + AMP** opens a parameter page titled `Euclidean`: `PL1`, `PL2`,
`LEN`, `EUC` on encoders A to D and `RO1`, `RO2`, `TRO`, `OP` on E to H.
The key combination is the one the public Digitakt II manual gives.

Driven through the acknowledged panel helper (1 to 30 detents a turn):

- `EUC` stayed off after turns of 4 and 8 detents on D. It was on after a
  press of D and two turns of 30 detents.
- `PL1` read 30 after four rounds of a press of A, 400 ms of emulated
  time and a turn of 30 detents.
- Turns sent right after the page opened, while the title still showed
  the page name, changed nothing.

## Where the trigs are [D]

With `EUC` on and `PL1` at 30, the track sounded at steps 1, 6 and 10 of
the first page. Its grid trigs on steps 3, 5 and 7, which sounded before,
did not. GRID RECORDING lit Euclidean trigs `0x41` on the pages read, the
fifth and sixth: steps 1, 6, 10 and 14 of the fifth, 3, 7, 11 and 15 of
the sixth. The first page's lights were not read with `EUC` on.

## How they reach the Track Keyboard [D]

- They pass the same stage and due hooks as grid trigs. For three trigs
  the counters of `tk_sequence_midi_info` (scheduled, due, matched,
  enabled, decoded) rose by 2, 3, 3, 3, 3. On an audio track set to ROOT,
  `tk_sequence_audio_hits` rose by 2 while two trigs sounded.
- The step in the event is the number of the trig, not its place. The
  third trig sounded at step 10 and played the four-note chord recorded
  on step 3 (62, 65, 69, 72). The first two, with nothing on steps 1 and
  2, followed the track's CHRD.
- The chord is the one at the trig's place. On a ROOT track with OCT at
  octave 2, C major on step 1 and D major on steps 5 to 10, the trig at
  step 1 played 36 and the trig at step 6 played 38. The position comes
  from `pp_step_for_onset`, the transport's step, as for grid trigs.

## The track record [D]

Read on the hardware (PEEK of the selected pattern, image `e11c8c94`,
five tracks with `EUC` on, eleven with it off) and on the emulator. Offsets
are in a track's 0x6a5-byte record of the pattern.

| Offset | Content |
| --- | --- |
| `0x482` | The trig types of a step that sets none itself, a 16-bit word (`0x0780` on every track read). |
| `0x498` | 1 with `EUC` on, else 0. |
| `0x49a` | `PL1` (8, 32, 8, 6 and 16 on the five tracks, as their pages showed). |
| `0x4a4` | 128 signed 16-bit entries: for each place in the track, the number of the Euclidean trig there, or -1. |

The step word (2 bytes a step, from offset 0): bit 0 is the trig, `0x80`
the note, `0x7800` say that the step sets the four trig types itself.
`0x0381` is a note trig, `0x7811` and `0x7801` a lock trig (a trig that
sets its types, with none on), `0x0010` an empty step.

Byte `0x5a4` read 0 on all five tracks with `EUC` on, and on the
emulator's tracks with `EUC` on (`0x498` 1, `0x49a` 30). It is not the
Euclidean flag. **[C]** The capture and FILL code of the Track Keyboard
tested this byte, as `TRACK_EUCLIDEAN_COUNT`, to refuse a Euclidean
track. It did not see `EUC`: on the emulator FILL on a Euclidean audio
track showed `FILLED EMPTY STEPS` and wrote note trigs on steps 1, 5 and
15 of the 32 read. Both places now refuse a track with `0x498` at 1 or
`0x5a4` not 0 (`steps_are_places`); the same FILL then showed its
refusal and left the 32 step words as they were. Live capture was not
run on a Euclidean track. **[O]** What `0x5a4` counts: the builders
below take a non-zero value as the length of a second map at `0x5a5`.

## The builders [D]

The stock step builders (DTII 1.17 `0x400d6982` audio, `0x400d6e88` MIDI,
read in the decompilation) use the record as follows.

- With `0x498` at 1 the place is looked up in the map at `0x4a4`. The
  result is the trig's number n; conditions, locks, the note record and
  the sound lock are those of step n.
- The trig word is that of step n without its swing bit, with bit 0 set
  and the swing bit (`0x10`) of the place.
- A type that the word does not set itself (`0x800` for the note,
  `0x1000` to `0x4000` for the others) comes from the word at `0x482`.

So step n's lock trig, which sets the note type off, gives the nth
Euclidean trig no note. **[C]** This answers the open question of the
first version of this finding: step n's trig and locks belong to trig n.

## A lock trig silences its Euclidean trig [D]

Emulator, MIDI track on ROOT, `PL1` 30, trigs at steps 1, 6, 10, 14 and
19. With `0x7811` written to steps 2 and 4 the note-ons came at steps 1
and 10 only, and the counters of `tk_sequence_midi_info` rose by
3, 2, 2, 2, 2: stock made no note event for trigs 2 and 4.

Hardware, read only: track 9 (ROOT, `PL1` 8 over 32 steps) had note trigs
on steps 1, 5, 9, 13, 15, 17, 21, 25 and 28 and lock trigs on every other
step. Its Euclidean trigs take steps 1 to 8, so only trigs 1 and 5 had a
note. The lock trigs' note records were empty (`ff ff ff`).

The pattern's parameter lock records (80 of `0x102` bytes at pattern +
`0x17e50`: parameter, track, then a 16-bit value a step) had ten in use,
all of track 9, for ten parameters. Their values change from step to
step over runs of steps (`5687 57c2 583b 3681` on steps 1 to 4 of one),
as recorded knob movements do. So the lock trigs come from the stock
recorder, not from the Track Keyboard. **[O]** Which movements, and
whether `EUC` was on when they were recorded.

The other four tracks with `EUC` on (1, 6, 14, 15) had no lock trig on a
step that a Euclidean trig takes. Track 1 (PROG, POLY on, `PL1` 8) has a
note on each of its eight trigs.

The Track Keyboard now gives such a trig the trig types of `0x482` when
its track follows the pattern's chords (`sound_euclidean_trig`, in the
stage hook, before stock queues the event). After the change the same
emulator run gave note-ons at steps 1, 6, 10, 14 and 19.

## A held Track Keyboard note masked the track's trigs [D]

The stock audio callback (`0x4002dd0c`) keeps, for each track, the source
of the note that holds it (`0x47db4310`, word 5 of the event: 1 for the
pattern, 2 for a key). A note-on stores its source. A note-off of the
same source and pitch clears it. At `0x4002e284` an event whose source is
below the stored one is skipped: a held key silences the track's trigs.

The Track Keyboard sends its notes for a trig with source 2
(`tk_native_try_seed_send`). Emulator, audio track on ROOT, note length
`0x4e` (16 steps), Euclidean trigs at steps 1, 6, 10, 14 and 19: the stage
hook ran for every trig, but only the trigs at steps 1 and 19 reached the
due hook, each followed by the Track Keyboard's note-on and note-off.
`tk_sequence_audio_hits` rose by 2 for the 5 trigs. By the code read, the
check does not depend on Euclidean mode or on the chord mode; grid trigs
under a long note were not measured.

The due hook now sits on the check (the site is the 16 bytes from
`0x4002e284`). Its stub replays the comparison and tells the service
whether stock would skip the event. The service lets a masked pattern
event go on while the holder is its own note on its own track
(`seed_hold`, kept from the keyboard events that pass the same hook).
After the change the run above gave 5 hits for the 5 trigs, also with
lock trigs on steps 2 and 4.

## Not checked [O]

- Hardware with the two changes. The device's Euclidean page and lights
  were not read either.
- CANOPY tracks. Their notes take another path (`try_audio_send`) and
  were left as they are.
- MIDI tracks with notes longer than the gap between trigs.
