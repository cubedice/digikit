# Track Keyboard gate edits and keyboard octave

## ARP GATE [D]

Changing track GATE only reconfigured held input. A phrase triggered by the
sequencer retained the gate it resolved at its most recent seed. GATE now
uses the phase-preserving update shared by RATE, ORDER, and OCT. The open
note keeps its release deadline and subsequent notes use the new gate.
Track Keyboard and CANOPY gate locks on the seed still take precedence.

At 120 BPM and 1/16, a host regression changes GATE from 50% to 80% during
a note. The open note still releases at 62.5 ms and the next note starts
on the original 125 ms grid. Its duration is 100 ms with the track default
and 62.5 ms with a step lock. The sequenced default case failed on the old
code and passes with the fix.

The DTII emulator changed GATE from 1% to 61% during a single seeded
phrase on track 10. Native audio note-offs moved with the control and all
32 onsets remained on their original 1/32 subdivisions.

## Chord Builder octave [D]

BUILD had a private C–B base pitch. The regular DTII keyboard's octave
setting therefore did not transpose those pads. Both BUILD views and panel
recording now read the stock octave of the selected pattern's track editor.
Chord Builder UP and DOWN call the same stock octave step operation used
by KEYBOARD. The stock range is 0–9, with a default of 5. Incoming MIDI
continues to supply absolute pitches.

On the DTII emulator, KEYBOARD + UP raised a Dm7 from MIDI pitches
62/65/69/72 to 74/77/81/84. Chord Builder played the same higher voicing
when reopened. A USB D at pitch 62 still played the original voicing.

The service uses four stock function bindings. These add four 12-byte
entries to the shared firmware name table. The Digitone II table marks
the four entries as absent. The host boot snapshots record the 48-byte
table increase on both devices.
