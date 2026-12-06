# 406. Show recorded chord structure in the step editor

The DigiKit step editor displays CHORD for a single voicing, CHANGES
for timed voicings in the selected trig, and LINKED for a segment
recorded across separate trigs. When browsing a timed change, the
header shows its offset in beats. KEYS and MORE show FROM and TO step
numbers for each link that points back to the current step and still has
an active native note trig. A linked segment may also contain timed
changes.

## DTII 1.17 emulator [D]

The MIDI fixture uses observed sequencer positions to record and replay
Dm7, D7, and Dm7 on three separate steps. On the middle step it compares
the link row between the piano view and the note details. The frame
captures show the link numbers alongside the pitch editor. The piano
view leaves a blank row between the octave labels and the link text.
