# Relay

Relay is a stereo live looper for Digitakt II OS 1.17. It records a pattern-length take from MAIN, EXT, or one
track. The first SRC page is the WAVE timeline. Its top pointer marks the write head and its bottom pointer
marks the play head, even while stopped. Turn a knob to see its value or hold SRC to see them together.
The transport’s PLAY key starts recorded tapes and STOP stops them. C shows the transport or recorder state on both SRC pages.
On either SRC page, turn C clockwise to arm WRITE or counterclockwise to cancel or close it. Pressing E still toggles WRITE.
Press F to return the playback head to the start. Turn E or F to move the corresponding head.
With the transport stopped, WRITE waits for PLAY. On blank tape, PLAY previews both heads from their cues
at the selected rate. No audio is recorded until WRITE opens. STOP returns the preview to the cues.
Turn G on WAVE to choose the loop length. In RESET, the first take records a complete pattern.
Turn E to cue the writer anywhere in the pattern and F to cue the reader within LEN.
In THROW, both heads loop within LEN from the start. Press E during playback to arm immediately.
A note trig on the RELAY track lets the selected input through for the note's duration.
Press E again or STOP to keep the recording.
Shortening a recorded loop sends each head outside the new length to the start. A head inside the new loop continues
from its current position.

Tap SRC for SETUP. A trims the input from MUTE through −18 to +6 dB, B selects RESET or THROW for note trigs,
and D sets feedback TONE. GAIN defaults to 0 dB and applies to the dry monitor and new recordings. LEVEL/DATA
sets the track's output level. To start over, close WRITE and press G (**CLEAR**). The prompt names the track.
YES clears its tape from RAM. NO cancels. Samples already saved on the +Drive remain available.

Relay requires the DigiKit Relay track adapter (`core/relay-track`).

[Controls and signal flow](../../../../docs/design/relay-live-looper.md)
