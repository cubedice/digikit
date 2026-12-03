# Relay

Relay is a stereo live looper for Digitakt II OS 1.17. It records a pattern-length take from MAIN, EXT, or one
track. The first SRC page is the WAVE timeline. Its top pointer marks the write head and its bottom pointer
marks the play head, even while paused. Turn a knob to see its value or hold SRC to see them together.
Tap SRC for SETUP. On either page, press C to play or pause, E to write, and F to return the playback head to
the start. Turn E or F to move the corresponding head.
Before the first take, turn G on WAVE to choose the playback length. Turn E to cue the writer anywhere in
the pattern and F to cue the reader within that length. The first take still records a complete pattern.

On SETUP, A trims the input from MUTE through −18 to +6 dB, B selects RESET or THROW for note trigs, and D
sets feedback TONE. GAIN defaults to 0 dB and applies to the dry monitor and new recordings. LEVEL/DATA sets
the track's output level.

Relay requires the DigiKit Relay track adapter (`core/relay-track`).

[Controls and signal flow](../../../../docs/design/relay-live-looper.md)
