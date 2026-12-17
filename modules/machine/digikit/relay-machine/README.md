# Relay

Relay is a stereo live looper for Digitakt II OS 1.17. It records up to one pattern from MAIN, EXT, or one
track. The first SRC page is the WAVE timeline. Its top pointer marks the write head and its bottom pointer
marks the play head, even while stopped. Turn a knob to see its value or hold SRC to see them together.

On either SRC page, turn C clockwise to arm WRITE or counterclockwise to disarm it. Press E to toggle.
**STOP ends the pass and keeps your arm setting.** For playback only, turn C counterclockwise before PLAY.
Changing modes with B on SETUP selects the new mode’s default. The arm setting stays local to the session.

Mute the RELAY track to silence its loop and dry monitor. The tape keeps moving and an active pass
keeps writing. Unmute to hear it in time. The source track still follows its own mute and routing.
With WRITE open, turn FDBK below 100 to fade old audio on each pass. WAVE shows the new peaks as the
write head crosses the tape. Close WRITE to keep the loop as it is.

- **RESET starts disarmed.** Arm and press PLAY to record. REC stays on as the heads wrap at LEN and
  overdub each lap. If the source track starts muted, unmute it on any lap to capture its next sounds.
  Disarm to keep listening or press STOP to park the tape. Both keep what you recorded, even part of
  the first lap. After STOP, press PLAY to resume overdubbing if WRITE is still armed.
- **THROW starts armed.** Press PLAY. The first note trig on the RELAY track claims the shared recorder.
  Each note lets the selected input through for its duration.
  After STOP then PLAY, the armed track waits for another note. Only one track can record at a time.

Turn G on WAVE to set LEN. Both modes wrap the heads and their cues within LEN from the first pass.
The tape keeps room for the full pattern. Increase LEN to hear more of it. Unwritten steps are silent.
Turn E to move WRITE and set its start. Turn F to do the same for PLAY. Press F to set PLAY to zero.
STOP parks both heads at their own starts. PLAY begins there, and a RESET trig returns them there
even during an overdub. THROW trigs admit input while the heads keep moving.
On blank tape, PLAY previews both heads from their cues at the selected rate. STOP returns the preview to the cues.
Shortening a recorded loop sends each head outside the new length to the start. A head inside the new loop continues
from its current position.

Tap SRC for SETUP. A trims the input from MUTE through −18 to +6 dB, B selects RESET or THROW for note trigs,
and D sets feedback TONE. GAIN defaults to 0 dB and applies to the dry monitor and new recordings. LEVEL/DATA
sets the track's output level. To start over, close WRITE and press G (**CLEAR**). The prompt names the track.
YES clears its tape from RAM. NO cancels. Samples already saved on the +Drive remain available.

## After a restart

Save the project once with RELAY assigned to the track. DigiKit then remembers the last edited
settings for each RELAY track, including the input, LEN and both head starts. Give it a few seconds
after the last edit before powering off. Start up in the same saved project and kit to recover them.
RELAY checks the project in memory when the kit loads. If it cannot confirm a match yet,
it waits for the card listing. Turning a control or changing the Sound takes priority over
a pending restore.
WRITE follows the mode's normal startup behavior. RESET starts disarmed and THROW starts armed.

The working copy leaves your saved project alone. **Unsaved audio is lost on restart.** To keep
a new recording, close WRITE and save the Sound or project. When **SAVE SOUND AGAIN** appears,
repeat the same save to store the sample reference.

Relay requires the DigiKit Relay track adapter (`core/relay-track`).

[Controls and signal flow](../../../../docs/design/relay-live-looper.md)
