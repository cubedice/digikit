# 405. Recover a refused Track Keyboard chord split

A live BUILD take starts as a single trig with its complete chord timeline.
Splitting at a free step creates a native trig and sets both native LEN locks.
The recorder now confirms both writes before publishing the linked chord
attachments in one batch. If the batch is refused, it restores the original
LEN and removes the new trig. A refused native LEN write also removes the
new trig. The original timeline remains available for playback and editing.

## Host regression [D]

The fixture records Dm7, holds MAJ to change to D7, releases MAJ to return
to Dm7, then releases the root. It injects three failures after the
destination trig is created: a refusal to set its LEN, a refusal to
shorten the original LEN, and exhaustion of the recorded-seed slots after
the initial capacity check. The old split leaves an orphan native trig
in all three cases. The repaired path preserves the original LEN and
both chord changes through save, reload, and playback. The competing
attachments in the capacity case also survive.

## DTII 1.17 emulator [D]

The Track Keyboard MIDI acceptance test recorded Dm7, D7, and Dm7 on three
separate grid steps. Playback changed the third in each direction, held the
common notes, and released the final chord.

## The hand-off on a late poll [D]

A linked trig's seed outlasts its LEN by 1/32 of a quarter note (15.6 ms at
120 BPM), and the next trig takes the held notes over only while that seed
is still there. The service's poll ticked the seeds before it drained the
trig queue. On the DTII 1.17 emulator that poll runs 31 to 33 ms apart while
a pattern plays (37 ms at most in 24 runs of the MIDI acceptance test), so
the hold is shorter than one poll: at 144 hand-offs it had between 55 ms and
0.2 ms left. In 2 of about 116 loaded runs it had none: the seed ended in
the tick, and the trig that the same poll delivered released and restruck
the common notes (13 note events for 12).

The poll now reports the trigs whose note hit is queued before it ticks
(`tk_sequence_due`), and a seed linked to one of them keeps its clock for
that poll (`tk_service_seed_due`), as a seed waiting for a voice does. With
no hit queued (the next trig removed, or not played) the seed ends with its
hold. Host cases in `tests/track-keyboard.c` and `tests/track-sequence.c`
tick a linked seed past its hold with and without the queued hit; both fail
on the old order. On the emulator the hold engaged at each of 96 hand-offs
in 24 runs of the acceptance test, and all 96 were made. The old order with
that poll made 80 ms late released all four notes at the first change.
