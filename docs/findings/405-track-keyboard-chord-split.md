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
