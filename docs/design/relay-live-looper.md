# RELAY · Digitakt II stereo tape loop

**DTII OS 1.17.** Each RELAY track loops from one step to a full pattern of stereo audio. Its record and playback heads share a motor and can move independently. Move the playback head behind WRITE for an echo, turn up feedback to record the echo back to tape, or place note trigs to reset the phrase. SRC opens on the WAVE timeline. Tap SRC again for SETUP. The transport starts and stops playback.

## What you hear

```mermaid
flowchart LR
    S["MAIN, EXT or one track"] --> G["Input gain"]
    G -->|dry for EXT and tracks| M["Dry / wet mix"]
    G --> SUM((" + "))
    SUM --> W["Record head · WRITE"]
    W --> T["Stereo tape · up to one pattern"]
    T --> R["Playback head · PLAY"]
    R -->|wet| M
    R --> F["Feedback"]
    F --> SUM
    M --> O["RELAY track · filter, AMP, level, sends"]
```

WRITE opens the record head. As each piece of tape passes, the head **replaces** it with input plus feedback from the playback head. The dry path lets you monitor EXT and selected track sources immediately. MIX changes what you hear at the track output. FDBK changes what will be on the tape the next time it passes. The feedback tap is before MIX, the track filter, AMP, level and sends. The two stereo channels follow the same route independently. This routing follows the two-head drawing in the jroo manual. [Signal-flow diagram, p. 3](https://jroo.co/s/jroo-loop-documentation-latest.pdf#page=3)

### Three ways to play it

- **Layer a phrase.** In RESET, pick EXT LR, set LEN to 8 steps, RATE to +1× and FDBK to 100%. Turn C clockwise and press PLAY. Sing a phrase for eight steps, then sing a harmony over it on the next lap. Turn C counterclockwise to keep both layers and listen.
- **Make a dotted echo.** On a recorded 16-step tape at 120 BPM, turn F three steps behind WRITE. Set FDBK and MIX to 50%, open WRITE and play one hit. The dry hit is immediate, and the first wet hit follows 375 ms later.
- **Play the tape with trigs.** Record a phrase in RESET, disarm WRITE and place note trigs on steps 1 and 9. Each trig resets the tape. Turn RATE negative to hear it backwards, or turn LEN down to repeat the start of the take.

### Arming and transport

**STOP ends the current pass and keeps WRITE armed or disarmed.** On either SRC page, turn C clockwise to arm, counterclockwise to disarm, or press E to toggle. For playback only, disarm before pressing PLAY.

| Mode | Default | What PLAY does with WRITE armed |
|---|---|---|
| RESET | Off | Records continuously and overdubs each lap until you disarm or stop. No note trig is needed. |
| THROW | On | Waits for a note on the RELAY track. The recorder stays available to other tracks until that first note. |

Changing modes selects the new mode’s default. Each track remembers its arm setting during the session. Recalling a saved Sound restores its TRIG mode and applies that mode’s arm default.

## SRC controls

| Encoder | WAVE · timeline | SETUP |
|---|---|---|
| A | **INPT** selects EXT LR, EXT L, EXT R, another track or MAIN. Hold A and tap a TRIG to pick its track. | **GAIN** trims the selected input. Turn from MUTE through −18 to +6 dB in 1 dB steps. Default 0 dB. |
| B | **RATE** runs both heads from −2× to +2× in 0.01× steps. Hold and turn for 0.001× steps. Press once to restore +1×. | **TRIG** selects RESET counterclockwise or THROW clockwise. Close WRITE before changing modes. |
| C | **WRITE**. Turn clockwise to arm or counterclockwise to disarm. Shows PLAY, STOP, ARMED, REC or IN. | Same WRITE control, with a transport symbol. |
| D | **FDBK** sets how much playback returns to the record head, from 0 to 100%. | **TONE** filters the feedback. Turn down for progressively darker repeats or up to OPEN for unfiltered repeats. |
| E | **WRITE**. On blank tape, turn to cue the writer within LEN. On recorded tape, turn to move it by steps. Press to toggle the arm setting. | Same. |
| F | **HOME**. On blank tape, turn to cue the reader within LEN. On recorded tape, turn to move it by steps. Press once to return it to the beginning. | Same. |
| G | **LEN** sets where the heads wrap, from one step to a full pattern. You can choose it before the first take, during capture or on recorded tape. | **CLEAR**. Press to open a confirmation for this track. YES clears its tape from RAM. NO cancels. |
| H | **MIX** blends the monitored source and tape. With MAIN selected, it sets the tape playback level. Default 100%. | Same. |

The top pointer points down at the write head, and the bottom pointer points up at the play head. On empty tape, PLAY previews their travel against the master pattern at the selected RATE, even with WRITE closed. STOP returns the preview to the cues. Hold SRC to check for **EMPTY**. The preview neither creates a take nor changes the cues. Once the tape starts recording, WAVE follows the actual audio positions.

When the two heads align, the pointers face each other at the same spot. A dashed line marks a shortened loop’s end. WAVE shows the whole take unless the heads loop over less than a quarter of it. In that case the display zooms in so even a one-step loop on a long pattern has visible motion. Increasing LEN brings the rest of the take back into view.

Turn a timeline knob to see its value in its own cell. The caption or graphic returns when the stock encoder focus expires. Hold SRC to see all values together. E and F show the offsets you set, in seconds from the loop start. These values stay fixed as the pointers move. SETUP brings input gain, trig mode and feedback tone together. LEVEL/DATA controls the final track level. [Digitakt II OS 1.17 manual, Appendix A](https://www.elektron.se/media/2026/10/Digitakt-2-User-Manual_ENG_OS1.17_260930.pdf)

Cell C follows the tape. **ARMED** means WRITE is waiting for PLAY, a recording boundary or the first THROW note. **REC** indicates an open writer and **IN** lights when a THROW admits the source. Recorder and file errors appear as brief messages. Recalling a sound over a changed tape prompts for a choice.

GAIN acts before recording and before the dry monitor. At 0 dB it passes the source at unity. At +6 dB a quiet source reaches almost twice its original amplitude. Turning GAIN after recording affects future writes and monitoring. Existing Sounds keep their saved input level, including mute.

Each overview column keeps 8-bit minimum and maximum peaks. The display scales all columns together against the strongest visible peak for clearer quiet material. The scaling adds up to 30 dB to the drawing.

### Stock MOD destinations

On the stock MOD page, turn DEST and choose a RELAY target in the SRC group. DEP adds a bipolar offset to the track's setting. Returning DEP to zero restores the stored value. The stock LFO routing and depth save with the Sound. The waveform pointer follows the modulated playback position.

| Destination | What moves |
|---|---|
| Tape rate (RATE) | Both heads' speed and direction, bounded to −2× through +2×. |
| Head spacing (HEAD) | The distance behind the writer, from zero to a full lap. |
| Feedback (FDBK) | The amount of played tape printed during WRITE, from 0 to 100%. |
| Tape mix (MIX) | The dry-to-tape output blend, from 0 to 100%. |
| Input gain (GAIN) | Modulates input amplitude between silence and +6 dB for recording and for monitoring EXT and track inputs. At zero depth it follows SETUP GAIN exactly. |
| Play position (POS) | A bipolar offset from the current playback head, wrapping around the loop. The writer keeps its position and the motor keeps its speed. |

### Tape length, motion and reset

**First take in RESET.** On blank tape, turn C clockwise to arm the first recording. With the transport stopped, press PLAY to begin on master step 1. With the sequencer already running, recording begins at the next master step 1. The master step count, scale and tempo at that boundary determine the full tape capacity. On a 32-step pattern at 120 BPM, 1× scale and RATE +1×, a lap takes one second at LEN 8 or four seconds at LEN 32. Infinite or unavailable master length displays SET PAT LEN. Insufficient room displays RAM FULL and the available seconds. Either refusal leaves existing audio intact. [Playing-pattern timing](../findings/365-loop-transport-and-playing-pattern.md)

**LEN sets the loop from the start.** In RESET and THROW, both heads and their cues wrap inside LEN, including during the first recording. In RESET, **REC** stays on across every wrap. If you start with T09 muted as the input, you can let several silent laps pass, unmute T09 and capture its next sounds without touching WRITE or the transport.

Turn G on WAVE to change LEN live. A shorter loop returns each out-of-range head to frame zero. Each head still inside the new loop keeps its phase. The tape retains the full pattern’s capacity. Increasing LEN exposes any audio already there, and unwritten frames are silent. At half speed one lap takes twice as long and sounds an octave lower.

**Two heads, one motor.** Turn E to move the write head or F to move the playback head. Each wraps at the current loop length in either direction. RATE 0 parks both heads, fades wet output and suspends writes. The dry monitor remains active for EXT and track sources. Leaving zero resumes the prior write gate. Turn C counterclockwise to close the writer and keep listening.

**Zero and FULL sound different while writing.** At zero spacing the wet monitor hears the newly written frame. Feed back the preceding wet output sample at this endpoint to keep the feedback path causal. At FULL, read the old tape frame before replacing it. With unity feedback, this gives ordinary sound-on-sound overdubbing. At 0% feedback, a write replaces the old material with the new input. During playback with WRITE closed, zero and FULL address the same recorded position. Use bounded stereo writes and interpolate fractional positions. When running faster than 1×, write the complete stretch of tape traversed by the head in either direction.

**RESET trigs return both heads to their cues.** Set WRITE with E and PLAY with F, before recording or while the tape is moving. Each turn moves that head and adjusts its start by the same amount. Press F to home the reader and set its start to zero. A fired sequencer note or manual note trig returns both heads to those starts. For example, with E on step 5 and F on step 2, a trig plays from step 2 and writes from step 5 if WRITE is open. The record gate stays open. A brief transition suppresses reset clicks. [jroo alt-reset, p. 23](https://jroo.co/s/jroo-loop-documentation-latest.pdf#page=23)

**Ending a RESET recording.** Turn C counterclockwise or press E to disarm and hear the loop repeat unchanged. Press STOP to park both heads at their cues and keep WRITE armed. Either action keeps the audio already written, even partway through the first lap. PLAY starts at the two cues and resumes overdubbing if WRITE is still armed.

Rests, skipped notes, lock-only steps and note releases keep phase. Stock AMP still shapes audibility. A pattern change with the same RELAY sound preserves phase until a trig fires. Transport PLAY starts populated RELAY tracks together at frame zero, including tracks without note trigs. Selecting another track preserves the tape position, write gate and playback level. Completed waveforms stay available until the tape changes.

### Sources and monitoring

EXT L and EXT R duplicate the selected channel. Isolated track sources keep their own mixer route. RELAY allows another RELAY track as a source and rejects self-routing and live cycles between tracks. MAIN records the finished stereo mix, including audible tracks and effects. The direct monitor is muted for MAIN to avoid feeding the mix back into itself. A MAIN overdub can record tape playback already audible in the mix.

A punch can span many laps. To start over, close WRITE, open SETUP and press G (**CLEAR**). The prompt identifies the track, for example **CLEAR T13? Y/N**. YES clears that track's tape from RAM. NO, changing pages or selecting another track cancels. Other tracks keep their audio, and saved samples remain available on the +Drive.

### Trig-controlled input throws

On SETUP, turn B clockwise to **THROW**. That arms WRITE. Press PLAY to start the heads moving, even on a blank track. Both heads loop within **SRC LEN** from the first lap. Turning G on WAVE changes that span while WRITE is open. The underlying tape still has room for the whole pattern.

Hold a note on the RELAY track to admit its selected source. A fired sequencer note admits it for the stock note gate, including microtiming, conditions, retrigs and **TRIG LEN**. The playhead keeps its phase when the note fires. For example, set INPT to T01 and SRC LEN to four steps on an eight-step pattern. At +1× with both heads at the start, a RELAY note on step 5 records the T01 sound into the beginning of the loop. With MIX and FDBK at 100%, listen for it four steps later.

Once the first throw starts, feedback continues between notes. The dry monitor follows MIX throughout. STOP keeps the tape and stops the motor. If WRITE is armed, the next PLAY waits for a fresh note. Without a note, the previous take stays intact. Turn C counterclockwise to keep the loop playing through further trigs without recording them. **RESET** and **TONE OPEN** are the defaults for older Sounds.

At 120 BPM, put snare hits on steps 5 and 13 of a 16-step pattern. Use the snare track as the source and set RELAY to 100% wet, 50% feedback and +1×. Turn F three steps behind WRITE. Place a RELAY trig on step 13 and give it enough note length to catch the snare. Its first echo lands on step 16. Lower TONE on SETUP to darken later repeats.

## Saving and memory

| Action | Result |
|---|---|
| Save preset or project | Store the entire take, its recorded step count and panel settings, including LEN and TRIG mode. Save changed audio as a new stereo revision before publishing its reference. On recall, WRITE uses the mode’s default. Two tracks can share a saved revision and edit independently. |
| Replace a dirty tape | Offer SAVE / DISCARD / CANCEL, default CANCEL. Stage the incoming sample before swapping. Failed saves, missing samples or insufficient RAM leave the current tape recoverable. |
| Load an older take | Preserve the exact stored frames. If its grid is missing, use the destination’s finite master step count, or one step if unavailable. Initialize new controls to their defaults. Preserve the grid on the next save. |
| Clear a track | Release its tape from the shared RAM pool. Save the Sound or project to retain the empty tape assignment. |

**Restart recovery.** After a panel edit, RELAY keeps one settings record per track in DigiKit settings under `relay/work/v1`. Wait a few seconds for the delayed card write. Only the first matching RELAY Sound during startup can recover it. The match includes the project slot, name, save stamp and kit Sound slot. A later project or Sound load uses its own controls. The stock project remains unchanged. The working copy has no audio or sample reference. WRITE starts at the mode default and E/F start positions carry over as fractions even when the tape is empty.

**Saving a fresh recording.** Close WRITE and use the stock Sound or project Save command. RELAY writes the stereo sample and shows **SAVE SOUND AGAIN**. Repeat the original save to store its reference. Panel changes such as RATE, LEN and MIX reuse the recorded sample. [Native sample format](../../packages/dksample/src/lib.rs)

The shared tape pool provides 8,372,224 stereo PCM16 frames at 48 kHz, about 174 seconds. Multiple tracks can play together while one records. If another track owns the recorder, RELAY shows **REC ON Txx**. A punch creates a private writable revision. Tracks sharing a saved revision keep their own audio when one of them records or clears its tape. [Pool layout](../../runtime/platform/relay-storage/README.md)

## Acceptance on DTII OS 1.17

1. With LEN set to the full pattern, record a one-bar tape with distinct hits on steps 1, 5, 9 and 13. Repeat on a 32-step master with an eight-step RELAY track. Verify two and four seconds respectively at 120 BPM and 1× scale. Test armed pattern change, arming while stopped, capture on PLAY, cancellation, infinite pattern and insufficient RAM.
2. Feed one impulse into a cleared 16-step tape at 120 BPM, with WRITE open, PLAY three steps behind WRITE, RATE +1× and FDBK 50%. Measure wet peaks at 375, 750 and 1,125 ms in a 1:0.5:0.25 ratio. Change MIX and track level between equivalent runs and compare the stored tapes. Test each stereo channel independently.
3. With the heads aligned at full-lap spacing, 100% feedback and unity rate, overdub a second phrase across two laps. Verify that the first phrase survives. Repeat with silent input and 0% feedback to verify the traversed region is erased. Open CLEAR and cancel with NO, then reopen it and press YES. Verify that only the selected track loses its tape.
4. Verify half-speed pitch and duration, reverse order, equal echo spacing in reverse, and silence on the wet path at RATE zero. Park and resume mid-punch. Compare untouched tape frames and check for gaps during fast forward and reverse writes.
5. Reset at steps 1 and 9, then repeat with a PLAY offset, microtimed notes and retrigs. Inspect both pointers and recorded transients. A trig while writing must revisit the same tape region. Rests, skipped trigs and note releases keep phase. Compare two tracks sharing a sample and confirm independent resets and edits.
6. Record EXT, isolated tracks and MAIN. Verify that MAIN captures the final stereo mix and that its dry monitor is silent. Check self-routing and circular route refusal.
7. Switch pages and tracks during a punch. On a stopped tape, move each head separately and verify both pointers remain visible. Turn E, F, G and H and check each cell shows its value, then returns to its caption. Shorten LEN with just one head outside its new length, verify that head returns to the start and the other keeps its phase, then restore the full take. Use transport PLAY and STOP with the RELAY track selected and with another track selected. Check the C status and press F to home the reader in both states. Check monitoring and new recording at 0 dB and +6 dB.
8. Save, reboot and load onto another track in a different-length pattern. Verify the full take, recorded step grid and selected loop length.
9. In RESET, start a new take and press STOP partway through the first lap. Verify that the recorded audio survives and PLAY resumes overdubbing. Repeat with C to disarm mid-lap and verify playback continues. Switch to THROW and check that only the first fired note claims the recorder on each run. In both modes, disarm with C, cycle STOP and PLAY and verify the tape stays unchanged. Press E to rearm.
10. On a 16-step pattern at 120 BPM and +1×, set LEN 4. Check that both blank-tape cues wrap after four steps in both modes. In RESET on T13, start recording with T09 selected as the input and muted. Verify REC stays on through multiple 500 ms laps. Unmute T09, play a hit, disarm and verify the hit repeats on T13 alone. Increase LEN to 16 and check that the remaining twelve steps are silent.

[Track machine source](../../modules/machine/digikit/relay-machine/src/module.c)
