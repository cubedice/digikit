# Shared DTII track keyboard

The DTII OS 1.17 adapter adds ARP and KEYS after the original TRIG pages of
every audio and MIDI track. It is part of the fork's hardware image
(`canopy-overloop-prism`) and of any image built with `core/track-keyboard`.
The image keeps the pattern storage, the hook sites and the chord and
arpeggiator engine (`track-keyboard.c`) so the service file fits the
runtime's staging buffer. The player runs from
`services/track-keyboard.dks`. The image requests the service at boot
and starts it on its first tick after loading. It plays through
`core/keyboard-panel`, the KEYBOARD view handler.
Without the file on the card the DT2 keeps its stock TRIG pages. It uses
the stock pattern keyboard and track routing for panel, USB and DIN input.
The arpeggiator follows the selected pattern tempo when the sequencer is stopped
or playing. MIDI tracks use the configured output channel.

## Find the right keyboard

| What you want to play or edit | Where to go |
| --- | --- |
| The selected track | **KEYBOARD** to play, **FUNC + KEYBOARD** for the stock keyboard settings and Fold |
| Two tracks at once | **TRK + KEYBOARD** for [Split](#play-and-record-two-tracks-with-split) |
| One live chord across several tracks | **TRK + KEYBOARD**, then **PAGE** twice for [LINKS](#link-live-parts-across-tracks) |
| The chords shared by this pattern | **PTN + KEYBOARD** for [Pattern Chords](#share-a-pattern-chord-progression). Enter a chord on **KEYS** or explore nearby chords on **MAP**. |
| A chord you can transpose by playing different roots | Choose **BUILD** with H on ARP or KEYS and press H for [Chord Builder](#build-chords) |
| A set of notes with your own order and velocities | Press H in PLAY or USER and choose [LEARN NOTES](#learn-notes-for-one-track-or-trig) |
| The chord on one trig | Hold the step in grid recording and press **FUNC + H** on ARP or KEYS |

**KEYS** on TRIG is a settings page for one track. **KEYS** inside
Pattern Chords is a layout for playing the chord at the selected step.
**BUILD** controls what a root key plays on one track. Use **LINKS** to
have other tracks play parts of that chord.

### Choose the notes and motion

Press the **TRIG** page key to cycle through the two stock pages, ARP
and KEYS. The two added pages share **H (CHRD)**, including its trig
locks. Turn H to browse, or press and turn to jump between groups.
The focus line identifies a live, fixed, track or pattern choice.
Note names use the stock NOTE octave numbering, so MIDI note 60 is C5.

| Encoder | ARP · 3/4 | KEYS · 4/4 |
| --- | --- | --- |
| A | ARP on/off | POLY on/off |
| B | ORDR, press for Rhythm | MAX voices, press for the voice pool |
| C | GATE | VOIC, or INV for BUILD |
| D | RATE | STRM time, press for Strum |
| E | OCTS spread | OCT for PROG, ROOT or TONE |
| F | SWNG | Keyboard display |
| G | RST | Keyboard display |
| H | CHRD | CHRD |

H moves from PLAY through the fixed shapes, BUILD, USER, then PROG,
ROOT, TONE and SCALE. Press H for the editor associated with that
choice. For a fixed shape, hold a root and press H to inspect its notes
in the selected voicing. With no held note, **REF** uses C in the current
keyboard octave. The preview leaves the saved USER recipe alone. Choose
**LEARN NOTES** to record a new one or press NO to return.
**FUNC + H** opens Pattern Chords from either page when no
trig is held. Hold the TRIG page key to see dial values. The keyboard
on KEYS spans E–G, or F–G when E shows OCT. It marks sounding notes
and dots the held keys.

Turn **A** on **ARP** to enable the arpeggiator. Turn **B (ORDR)** to
choose **ASPL** (as played), UP, DOWN, UPDN, RAND or **PATT**.
PATT recalls your last
16-step rhythm, starting with BRKN on a new track. Choose any other order
to play normally while keeping the rhythm and its edits. Press B to edit
the rhythm. The remaining controls set note gate, rate, signed octave
spread, swing and restart behavior. Changes
to gate, rate, spread or order apply from the next onset and preserve an
open gate. A sequenced phrase keeps any of those values locked by its seed.
Holding a pad in stock RETRIGS mode pauses generated arp notes for the
selected audio track. CANOPY plays the native repeat pulses, including while
transport is stopped. Releasing the pad ends the held retrig and allows the
arp to resume at its next onset. On a sequenced CANOPY trig, stock RTRG repeats
the direct phrase with its Sound and locks. An enabled arp owns its own repeats.

### Set the voice limit

On KEYS, **B (MAX)** sets the maximum number of voices.
For ONESHOT, WERP, STRETCH, REPITCH, GRID and SLICE, turn POLY on
and play. AUTO uses the selected track for the first voice and borrows
eligible empty audio tracks for the extra pitches, with transport running
or stopped. Each borrowed track returns to the pool after its release
tail finishes. With POLY or ARP on, a TRIG press outside KEYBOARD (the
audition of the key's track) plays through the track keyboard as well, so
it sounds the chord or the arpeggio. With both off the stock one-note
audition plays.

A chord of up to four notes without strum plays on the track's own voice
on ONESHOT, WERP, REPITCH, GRID and SLICE. The track keyboard sends its
first note, and the DSP plays the other notes as copies of that voice, so
the chord borrows no track. The notes share the track's filter and amp
envelope. STRETCH, strummed chords, chords of more notes and user chords
with their own velocities still take a voice per note
(docs/findings/375-stock-voice-chords.md). The keyboard on KEYS marks
every note that sounds, a chord's copies included, and dots the held keys.

On the same machines a track also has three hidden voices for further
keys. A key that no track of the group can take while the track's own
note sounds plays on a hidden voice, so the track plays up to four keys
by itself. A saved group's helpers still come first, and keys that
arrive together still let AUTO borrow tracks. Each hidden note fades in and out with its own key,
but the track's filter and amp envelope shape them all. The envelope
opens with the first key and releases after the last. Each hidden
note plays at the level its velocity gives a stock note on the track's
velocity curve (up to 8 times the first key's level).

Press **B (MAX)** on KEYS to see the voice pool. On sample tracks the
two rows match TRIGs 1–16. The underlined track owns the group. In AUTO
the highlights show its current helpers. A line through a number marks an
unavailable track. Tap that TRIG to see why.

To pin a group, stop transport, tap the numbered TRIGs and press **YES**.
The grid now highlights your selection. On the panel, blue marks the
owner, white marks selected helpers and dim lights mark available tracks.
**NO** discards the draft. Clear every selection and press **YES** to
return to AUTO. RELAY can borrow one helper when a second tape voice is
available.
MIDI tracks show their configured channel, output routes and transmit
budgets. CANOPY shows its internal voice limit.

### Learn notes for one track or trig

In PLAY or USER, press **H (CHRD)** on ARP or KEYS and choose **LEARN NOTES**.
Play up to 16 notes on the DTII in KEYBOARD mode or on a routed MIDI keyboard.
The grid fills from left to right in the order you play, including repeated
notes. The latest note is highlighted and the underline marks the next slot.
The header shows the track, step when applicable, and note count.

Press **YES** to save this USER phrase or **NO** to discard it. The first
note sets the reference pitch. The phrase keeps the intervals and velocities
you played. The [Rhythm editor](#rhythm) sets when to play them.
Identical entries can share one pitch when the arp selects notes.
To edit before saving, click **H** again. Open a
note row to edit its interval or velocity, then choose APPLY USER.
Use RIGHT to insert, move or remove
an entry, choose a reference note, clear the recipe or configure a silent
chord selector for a track. The APPLY row identifies the track and step
when editing a step recipe. In grid recording,
hold a step and press **FUNC + H** on ARP or KEYS to edit its private
recipe. A saved chord or single played note opens the keyboard editor.
Other steps open the detailed NOTES list. In NOTES, RIGHT then EDIT STEP
lights the existing note trigs.
Tap a lit TRIG to edit its step. PAGE moves through banks of 16 steps.
You can also select a step with the arrow keys or LEVEL/DATA, then press YES.
In PLAY, read-only rows show absolute note names from the saved recording,
the native trig, or the held input. The NOTES title shows the track or step
being edited and the sounding arpeggiated note. USER rows show intervals
and velocities.
Apply or cancel an edited draft before selecting another step. Choosing a
step leaves the pattern unchanged until you apply its recipe. Turning an
encoder with steps held sets a lock. Clicking an
encoder without turning clears its lock. For example, hold a step and
press **H** alone to clear its chord lock. The stock recorder chooses the
step for played notes. The extension keeps up to 16 ordered pitches and
their individual timing within each of 32 captured steps per pattern.
A track allocates its temporary recording history on its first recorded
note and reuses that memory across patterns.

### Build chords

Select **BUILD** with **H (CHRD)** on KEYS or ARP, then press H to open
Chord Builder. Turn A for the track's **KEY**, B for **TYPE**, C for
**EXT** and D for **INV**. Pattern Chords uses the same B–D positions.
Its A sets the root of a single chord. In the Builder, you play the root.

TRIG 1–12 play C through B and
UP/DOWN change the root octave. TRIG 13–16 select DIM, MIN, MAJ and SUS.
The middle line shows the chord and its pitches. The next two lines
separate encoder shortcuts from the four TRIG pads.
Click **E, F, G, H** for **6, 7, M7, 9**. Click the same encoder again
to clear that extension. Turning C also reaches ADD9. For example,
choose C major, play D and click F to hear Dm7. Press MAJ to hear D7.
With BUILD selected, the regular KEYBOARD mode uses the same twelve root
pads, scale lights, and four chord-type pads. Available type pads are dim
white and the selected pad is bright white. With no type selected on a
track with a KEY, the pad of the last chord's quality is bright (A in C
major lights MIN). Both views use the track's
keyboard octave, including when step recording.
Turn **KB FOLD** on in **FUNC + KEYBOARD** to play individual notes on all
16 pads of the regular keyboard. TRIG 9 starts at the tonic. The lower row
walks through the notes, and the upper row starts an octave higher. With
automatic chord quality, the selected **KEY** supplies the scale. A recalled
memory or a fixed chord quality supplies the chord tones around the last
BUILD root. Playing those tones keeps that root in place. Record the folded
notes from the regular keyboard in live or step recording.
To follow the scale of each chord in the pattern, choose **SCALE** on
**TRIG → KEYS → H (CHRD)**. See [Fold to the current chord](#fold-to-the-current-chord).
Use **Chord Builder** to play full chords or reach the four quality pads while Fold
is on.
The track's existing MIDI input also plays roots. In BUILD, the first four
semitones of a configured silent selector octave or channel select the
same four types. The next four (E through G) are the extension shortcuts.
With KEY on, hold one quality and one extension together. The most recent
press in each group wins until released. The reserved range stays silent.

Use TYPE and EXT to assemble the shape, and INV to turn the chord through
inversions. Set KEY to a major or natural minor key to derive the chord
from the chosen root. EXT 7 then stacks the diatonic seventh. With KEY
set, press a panel type pad to latch that type for the current track
and pattern. Press the same pad again to return to the scale, or a
different pad to replace the selection. MIDI selector notes override
the type while held.
Change TYPE, EXT, INV or KEY while holding a root to revoice the chord.
The shared pitches sustain and new pitches start as the removed pitches
release. STRM applies to the initial attack. ARP keeps its current gate
and uses the new pitches on its existing beat grid. NO returns to the
TRIG page and RIGHT opens NOTES.

Turn INV past +3 to select **AUTO**. The first chord starts in root
position when its pitches fit. Each following root tries to keep exact
pitches in common with the last voicing, then uses the smallest total
pitch movement to choose between equally good matches. It remembers the
previous chord even after you lift its root. Overlapping roots keep
common pitches sounding. A recorded trig saves the inversion chosen at
its onset. A grid trig without a captured voicing uses root position.

The audio-track panel recorder uses the native KEYBOARD mode. External
MIDI can record roots on audio and MIDI tracks. A recorded root keeps a
private USER recipe for the opening voicing and strum. Release the root
to finish recording a held chord. Each change that lands on a free grid
step becomes an editable trig of its own, with its original native
microtiming and a LEN lock up to the next change or the root release.
Changes inside one step stay on its timeline. If the destination already
contains a trig or the keyboard's recording slots are full, the change
stays on the earlier timeline. Older recordings still play from their
original timeline. Their captured hold covers late changes when they
inherit a shorter track LEN. Direct notes shared by adjacent recorded
chords stay held during playback when the backend has voices for them.
In step recording, hold KEYBOARD to use the BUILD root pads, scale
lights, and chord-type pads. The chord-type pads set the voicing for
the next root without placing a trig. Each recorded root stores its
opening voicing. ARP can traverse the full chord on a one-voice track.

The step keyboard shows the track, step, and selected voicing. **CHORD**
labels a single voicing, **CHANGES** labels a step with timed voicings,
and **LINKED** labels a chord recorded across separate trigs. **FROM** and
**TO** show the linked step numbers in both KEYS and MORE. A step can
contain timed changes and link to another trig.
Open the keyboard from a held step or from the NOTES step picker. TRIG 1–12
edit pitches in the active octave, starting at C. Play a routed MIDI note
to edit the same draft.
Every step opens in GRID, with 16 positions in the same order as LEARN
NOTES. The selected note is inverted and the next free slot is underlined.
Press **C (KEYS)** for the piano and **C (GRID)** to return.
Both views edit the same draft.
UP and DOWN change the octave. LEFT and RIGHT select the opening chord or a
timed change. Press B for MORE, then use UP/DOWN to select a note and
LEFT/RIGHT to edit it. The panel or MIDI keyboard replaces the selected
pitch in MORE. Press C to select velocity or change timing when available.
Press B again to return to the previous view. A named chord opens with its actual inversion.
Saving pitch edits makes it a USER recipe on that step. In PLAY recordings,
moving a pitch preserves its attack time, velocity and release. Press A to hear the selected voicing
while transport is stopped. YES saves from either view, and NO discards the
draft. Starting and stopping transport leaves the draft open on the same step.

From a recorded step's NOTES view, open **CHORD CHANGES** to see its
opening chord and timed voicings. Select START to audition the opening
chord, or open a later row to audition, move it in 1/64-note increments,
change its pitches, or delete it. Use LEFT and RIGHT on a value row.
Use ACCEPT CHANGE to stage an edit
and APPLY CHANGES to save the timeline. NO backs out of a draft.
Audition is available while transport is stopped.

Press LEFT in Chord Builder to show **MEMORY**. Press LEFT again for the
quality pads. Play a chord, then hold FUNC and
press TRIG 13–16 to save its voicing to M1–M4. Tap a populated pad to
recall it. The saved intervals transpose with the root, including when
playing from external MIDI. Recall while holding a root to revoice it
and capture the change during live recording. The slot names preview
each voicing at the last root or, before playing, at the key's tonic
(C with KEY off). USER means the shape has no short name.

Change TYPE, EXT or INV on a recalled chord to try a variation. ORIG
keeps the saved quality or extension. Tap the active slot to undo a
variation, then tap again to return to BUILD. Saving with FUNC + a pad
is the only way to replace a slot. The four slots belong to this track
in this pattern. Changing KEY updates the track and keeps the slot.

On the stock **MOD** page, **Chord Memory** and **Key** are LFO destinations
for BUILD.
Chord Memory steps through BUILD and M1–M4 relative to the
selected slot. An empty slot falls back to the saved selection. Key moves
the BUILD tonic in semitones and preserves major or minor. KEY OFF and
recalled chord intervals are unaffected by Key modulation. Use **DEPTH**
to set the range and direction. LFOs assigned to the same destination
combine before the result is rounded.

Held BUILD chords revoice as the destination changes. Sequenced BUILD
chords take the new setting at their next trig. Modulation leaves the
saved slot, key and previously recorded chord notes intact.

Stock sample tracks use individually gated voices for live BUILD. If a
four-note revoicing moves the stock voice, three held notes can retain
its envelope. An available helper plays the replacement pitch. When
the pattern has no available helper, those three pitches keep sounding.

### Perform a chord

Open each detail from its own encoder. **NO** returns to the original
TRIG page. Each track has its own settings in the pattern.

#### Strum

Press **D (STRM) on KEYS**. D still controls the total attack time in
milliseconds, including a held trig's TIME lock. Zero plays the notes
together and stays zero when you change style. The bars show each
attack from low pitch at the bottom to high pitch at the top. For
chords of up to four known pitches, the notes appear beside the bars.
Before you play a root, unlabelled bars illustrate the gesture.

A selects UP, DOWN, ALT (alternate direction), SLOP, HARP or ROLL.
SLOP keeps the first attack on the beat. B (JITR) varies timing and
C (VEL) varies velocity. HARP repeats chord notes up to three octaves
higher with B (SPAN). ROLL shuffles the notes. The same voicing gives
the same shuffle. The track's available voices still limit playback.
The cue when you turn D explains when the arp controls timing, played
notes supply their own timing, or only the CANOPY pad layer uses strum.

#### Rhythm

Press **B (ORDR) on ARP**. A rhythm plays 16 steps at the track's ARP rate, swing, gate
and octave spread. Enable ARP on the main page. A is unused in the editor.
Opening the editor leaves the current order playing. The strip shows
the saved rhythm even while parked. If B shows **ORDR**,
press it to recall the last rhythm (BRKN the first time), or turn it to
choose a preset or USER. The main ARP page now shows **ORDR PATT**.
Press B in the editor again to hear the previous ordinary order. Press
once more to bring back the rhythm, rotation and edits.

Try PCKT for syncopated
chord stabs, PULS for repeated chords, PICK for alternating bass and
upper notes, or BLM for a chord that builds one voice at a time.
The other rhythms are BRKN, CASC, WLTZ and SKIP.

- Short bars show attacks, a line extends a note and a dot marks a rest.
  The underline stays on the step you're editing during playback.
- C rotates the rhythm. D selects the step. With KEYBOARD off, TRIG 1–16
  also select steps. Blue pads attack, green pads tie and white marks the
  selected step. Turn KEYBOARD on to play notes with the editor open.
  An empty USER rhythm is silent until you add a note.
- Turn **E (NOTE)** clockwise from REST for 1ST through 16TH, counting
  from the lowest pitch in the voicing. When pitches are known, the
  bottom-right corner shows the resulting note. For Dm7 in root
  position, 3RD gives A. If you select 5TH and play a
  triad, you hear its highest note. Turn the other way for TIE, TOP
  (highest), ALL (up to four voices), ADD2, ADD3 and ADD4. ADD builds
  up to that many voices while sustaining shared notes.
- TIE extends a sounding step, including from step 16 to step 1. E skips
  TIE after silence. Changing a note to REST also clears its trailing ties.
- F sets velocity on notes (INH uses the incoming velocity). G sets
  probability from 1 to 100 percent on notes and ties. REST hides both.
  Editing a preset copies it to USER. If USER
  already has steps, YES replaces it and NO cancels.
- The **Arp pattern** MOD destination moves B relative to the stored
  rhythm on audio and MIDI tracks. Return depth to zero to hear the
  saved rhythm. The LFO leaves the USER steps untouched.

### Play and record two tracks with Split

From a parameter page, hold **TRK**, press **KEYBOARD** and release **TRK**.
The KEYBOARD button lights up and both rows are ready to play.
Press **PAGE** or **RIGHT** to cycle through **ROWS**, **MIDI** and
**[LINKS](#link-live-parts-across-tracks)**. **LEFT** goes back one page.
The first three page lights show which page is open.

- Press **KEYBOARD** once to leave Split and play the selected track across
  the whole keyboard. Press it again to leave keyboard mode.
- Press **NO** to close the editor without changing the Split switch.
  If Split is on and the KEYBOARD light is off, press **KEYBOARD** to
  play the two rows. From there, **KEYBOARD** returns to the single-track
  keyboard. During track assignment or MIDI key capture, NO cancels the
  prompt first.
- **YES** switches Split off or back on without leaving the editor.
  **TRK + KEYBOARD** reopens Split with this pattern's saved assignments,
  even if another track is selected. **PTN + KEYBOARD** still opens CHORDS.

The upper row (TRIG 1–8) lights white and the lower row (TRIG 9–16)
lights blue. Held pads turn red in both the editor and KEYBOARD view.
The **ROWS** page mirrors the two banks of eight pads. Above each row
are its destination track, mode, octave shift and velocity. Hold **FUNC**
to see the labels for both rows at once. Release it to see the values.
Turning a knob also shows its name and row in the title.

- Each pad has its own box. Longer chords wrap onto two lines. A root with `*` has a
  custom voicing, and a dash means the pad has no playable assignment.
- A held key is inverted. An underline marks the pad supplying the
  linked harmony. A short tab at the top marks a repeat of the row's
  first pitch in a higher octave for KEY, TONES, BUILD and MEM.
- With a linked chord, the title shows its name. Try holding a chord
  on one row and changing it while you sustain notes on the other.
  Unpressed pads update to the new harmony. Held pads show what you
  actually played until you lift them.

On a new pattern, open Split from T01. Hold **TRIG 10** for
D minor on T01. Play **TRIG 1, 2, 3** for D, F and A an octave higher on
T02. Change the upper MODE to KEY to play C, D and E instead.

| ROWS | Track | Mode | Panel octave | Velocity |
| --- | --- | --- | --- | --- |
| Upper, TRIG 1–8 | A | B | C | D |
| Lower, TRIG 9–16 | E | F | G | H |

Turn A or E, or press it and tap a TRIG at **TRIG?** to assign the destination.
Choosing the other row’s track swaps the tracks. Each keeps its own sound,
voice limit and arpeggiator. INH uses the incoming velocity (100 on the
pads). OCT shifts the track’s keyboard octave by up to three octaves.

| MODE | What the pads play |
| --- | --- |
| CHRM | Eight consecutive semitones starting on C |
| KEY | Eight degrees of the track’s key, defaulting to C major |
| TONES | Individual tones of the linked chord, pattern chord or tonic chord |
| BUILD | Chords on eight scale degrees using the destination’s Builder settings |
| PROG | The first eight saved progression changes in order, wrapping for shorter progressions |
| ROOT | Linked chord root in two registers, otherwise progression roots or scale degrees |
| MEM | Track memories 1–4 on the tonic, then the same four an octave up |
| DRUM | Eight adjacent pitches starting at MIDI 36 before the octave shift |

Press **RIGHT** from ROWS for **MIDI**, or **LEFT** to return to ROWS.

- **A, MIDI** sets the first note of the upper part. Press A, then play
  one key at **PLAY A MIDI KEY** to set it silently. OFF leaves external
  MIDI on its ordinary routes.
  The Auto Channel and the selected track’s unshared input channel play
  the split. Other dedicated channels stay independent.
- **B, HARM** lets TONES and ROOT follow the last chord played on the other
  row. Releasing the chord leaves that harmony available for a melody.
  You still play the melody yourself.
- **C and D, UP and LO**, transpose external input by −3 to +3 octaves
  after choosing the row. Keyboard pitches play directly in CHRM, DRUM and
  BUILD. KEY and TONES round up to a matching pitch. PROG and unlinked ROOT
  use the current progression change. MEM uses repeating groups of four keys.
- **E, REC** selects BOTH, UP or LOW. Either part stays playable while
  recording just the other.

For **live recording**, use RECORD + PLAY. Each row writes to its own
track at that track’s current position, including velocity and microtiming.
Release each note to set its LEN. A voiced chord is stored with the trig,
so it still plays with Split off. For **step recording**, use RECORD + STOP,
then hold KEYBOARD and press keys from both rows. They share the selected
track’s cursor. Release the last key to advance once. The selected track
receives notes only when assigned to a row.

Existing trigs and locks are protected. STEP UNAVAILABLE means the step
could not be written, for example because it is occupied, outside the
destination’s length, or has no free lock space. Clear an occupied step
before replacing it. Live placement requires a regular grid.

Patterns with a configured Split use TKPT v8. The two rows, MIDI settings
and record choice take eight bytes together. Patterns without a Split
retain the earlier storage format. Update the image and the matching
`services/track-keyboard.dks` together.

#### Link live parts across tracks

Open **TRK + KEYBOARD** and press **PAGE** twice for **LINKS**. A linked
track plays automatically when you play its source. Links work independently
of the two rows. To use the whole keyboard, press **YES** until the header
shows **SPL OFF**, then **NO** to close the editor.

- **A, DEST** selects the track that will sound. LINKS opens on the
  selected track. Each destination has its own settings in this pattern.
- **B, FROM** chooses the track to follow. **OFF** removes the link and
  leaves the destination's own keyboard and MIDI input available. The
  list skips the destination itself and any route that would form a loop.
- **C–F** appear when FROM has a source. **C, ROLE** selects the root,
  lowest or highest voiced note, full chord, upper voices, fifth above
  the root, second or third voice. **D, OCT** shifts the result by −3 to
  +3 octaves. **E, VEL** sets velocity or inherits it with INH. **F, LGTO**
  sustains common notes across changes.
- **H, ZONE** appears whenever DEST uses BUILD, even with FROM off. It
  reserves one octave of the incoming MIDI keyboard for chord roots.
  C5 makes notes 60–71 roots. Other octaves play single notes, even over
  an arpeggiated chord. The silent selector range keeps priority. OFF
  restores full-range roots.

**Which ROOT?** For a bass line with its own rhythm, turn H (CHRD)
to ROOT on the bass track's KEYS or ARP page. Its trigs follow the
saved pattern chords. For bass that comes in whenever you play a chord
live on another track, set FROM to that track and ROLE to ROOT.

**ROOT or LOW?** In BUILD, play a C major chord in first inversion
(E–G–C). ROOT follows the C you used to build the chord. LOW follows E,
the lowest note you hear. The follower uses the original root key, so
playing three independent notes does not ask it to guess a chord.

Try T01 in BUILD with C major. Set DEST T02, FROM T01, ROLE ROOT and
OCT −2. Then set DEST T03, FROM T01, ROLE UPPR and LGTO ON. Play Dm7 on
T01 to hear a low D on T02 and F, A, C on T03.

Each destination uses its own sound, voice limit, strum and arpeggiator.
Assigning a source turns on POLY if both POLY and ARP were off. Playing
the destination directly takes priority until you release its keys.
FROM follows live playing only. For sequenced parts use the shared
progression below.

### Share a pattern chord progression

From a parameter page, hold **PTN** and press **KEYBOARD** to open
**Pattern Chords**. This works with POLY off and with any CHRD setting.
The header shows the pattern, step and audition track. Use **TRK + TRIG
1–16** to change sounds without moving the cursor or saving the chord
in hand. Press **A** to hear one chord while stopped. Hold **FUNC** and
press **A** to hear the whole progression once.

On either TRIG **KEYS** or **ARP**, press **FUNC + H (CHRD)** to open a
compact view of the same progression. A track with CHRD set to **PROG**,
**ROOT**, **TONE** or **SCALE** opens the same editor with a plain encoder press.
CHORDS stores up to 16 changes within the first 128 steps. Each chord
applies from its saved step up to the next change or the end of the
pattern. Steps before the first saved chord use their played or sequenced
pitch. A chord stores a root and a voicing. Each following track supplies
its own octave.

#### Choose a step and enter a chord

The top row is **ROOT**, **TYPE**, **EXT** and **INV** on A–D. An asterisk
marks an edited draft. In KEYS step selection the full page shows the
chord and its notes in the middle. The compact TRIG view shows the notes
on a piano. In MAP, both views keep the map visible as you select steps.
Turn a knob to see its value or hold the
TRIG page key in that view to see all four.

E–H are **MODE**, **MEM**, **REC** and **FILL**. Turn **E** to choose
**KEYS** or **MAP**. Press E or **KEYBOARD** to give the TRIG pads to
the chosen layout. Press again to select steps. Switching between
KEYS and MAP with E keeps the step, chord and unsaved edits. Stop
chord REC before switching.

| Layout | TRIG 1–12 | TRIG 13–16 | What you hear |
| --- | --- | --- | --- |
| KEYS | Play a root or capture up to four notes together | DIM, MIN, MAJ, SUS | Your chord for this step |
| [MAP](#write-chords-by-ear-with-map) | Choose a new root and home | Three related chords and home | A move from the chord in hand |

Both layouts edit the same pattern chord. To enter a longer ordered
set for just one track, use [LEARN NOTES](#learn-notes-for-one-track-or-trig).

1. Tap a TRIG to select a step. PAGE goes round the pattern's pages of
   16 steps, and LEFT and RIGHT move one step at a time. Yellow pads mark
   saved changes and the white pad marks the selected step. While the
   sequencer runs, its red step light passes over them. The page LEDs
   work as in GRID RECORDING, marking the page shown and the pattern's
   other pages. The playing page blinks.
   With KEYS selected, tapping a step also
   previews its chord. An empty step starts with the chord in effect there.
   Before the first change it starts with a major triad, or with the
   tonic chord when the track has a **KEY** (set in BUILD).
2. Turn A–D to set ROOT, TYPE, EXT and INV. A saved chord opens with the
   TYPE, EXT and INV that give its notes, so the knobs go on from it. A
   voicing that no TYPE gives shows **USER**. ROOT goes round the twelve
   notes. On a track with a KEY, ROOT on a new step goes round the scale
   and TYPE **AUTO** gives each root the chord of its degree. On a saved
   chord ROOT transposes it.
3. To capture your own voicing, select **KEYS** on **E (MODE)**,
   press E or **KEYBOARD** and play up to four
   notes together on TRIG 1–12 or a routed MIDI keyboard. The chord keeps
   the pitches you played and is named from its root. A single key
   builds a chord on that root, as in Chord Builder. With a KEY it uses
   the scale degree (D in C major gives D minor). With no KEY it starts
   from major. The displayed EXT and INV apply. With chord REC off, you hear
   the generated chord on the first key. Add another key to hear the
   exact notes you played. Releasing the last key ends the preview early.
   During playback, KEYS uses the same short live preview as MAP.
4. Press **A** to audition the chord. **YES** saves the chord.
   In the full Pattern Chords editor, YES returns from KEYS or MAP to
   step selection. **NO** cancels that draft and returns to step
   selection. Press NO again to leave. In the compact TRIG editor,
   NO closes the editor. Moving to another step saves an edited chord.
   **FUNC + NO** removes the selected step's change.

The KEYS display mirrors TRIG 1–8 above 9–16. The root is inverted.
Underlines mark the chord tones and current type. Tapping a type pad
latches that quality for this chord and subsequent roots. Its label
inverts. Tap again to return to the track key. As in Chord Builder,
the scale notes light on TRIG 1–12 and the current type lights brightly
on TRIG 13–16. In C major an A root lights MIN.

Turn **F** to recall M1–M4 from the audition track or press F to
recall the displayed slot. With BUILD selected, play a chord and open
CHORDS with **FUNC + H** to bring in the held or last played voicing.

#### Audition and record

To audition the sequence in **KEYS** or **MAP**, stop the transport and
turn off chord **REC**. Hold **FUNC** and press **A**. The selected track
plays from step 1 to the end of the pattern at its current tempo and scale.
Steps before the first chord are silent. Each change holds until the next
one, including a draft (`*`) at its edited step. You can listen before
using FILL, without writing any chords or trigs.

In **KEYS** the piano shows the sounding notes. In **MAP** the map follows
the progression. A shared edge folds, a nearby chord slides into view, and
a distant jump zooms out and back in. In the wide view the filled triangle
is sounding and the outline marks the destination. From C major the map
folds to Am, pans to G major, or zooms to F# minor. The map starts moving
before the change. The name and audio switch together on the new step.
The trip across the map plays no extra chords.

Changing just the extension keeps the triangle in place. For a chord
without a clear major or minor triad, MAP highlights its notes on a
twelve-note lattice. Shorter chords get shorter moves, with an immediate
cut for very fast changes.

Marks under the timeline show the changes, and the red TRIG light follows
the playing step. Press **A** or **NO** to stop early. Playback returns
to the same layout, step and draft. Press **B** to see the change list
and the **FUNC+A PLAY** shortcut.

Record a progression by playing it. Press **G (REC)** and start the
pattern. Each chord you play on TRIG 1–12 or a routed MIDI keyboard is
saved at the playing step, moved to the nearest line of the record grid,
so a chord played a little early still changes on the beat. Turn **G** to
set the grid to 1, 2, 4, 8 or 16 steps (4 at first). Notes played within
0.3 s form one chord. A later chord on the same step replaces it. One
key records the chord it builds, using that scale degree on a track with a
KEY or a major chord without one. The
notes sound on the editor's track while you record. Following tracks
take each chord as soon as it is saved. Press G again to end chord
recording. KEYS returns to step selection. MAP stays open for edits.

#### Edit the whole progression

- Press **B** to list every change with its step and chord name. In the
  list, LEFT and RIGHT step from change to change.
- **UP** and **DOWN** transpose every chord by a semitone, round the
  twelve notes.
- **FUNC + LEFT** and **FUNC + RIGHT** move the selected change by one
  step. **FUNC + UP** and **FUNC + DOWN** move every change later or
  earlier by the record grid, around the pattern length.
- Press **C** to copy the progression and **D** to paste it from the
  selected step. Paste at step 1 of another pattern to reuse it, or a bar
  later to repeat it. A paste that would exceed 16 changes is refused.

#### Follow the changes on a track

Choose **H (CHRD)** on ARP or KEYS for each audio or MIDI track.

- **PROG** plays the whole chord. It needs **POLY**
  (choosing it switches POLY on) or **ARP**. FILL writes its trigs in
  the track's keyboard octave, and **A** auditions there.
- **ROOT** plays the chord's root alone, for a bass line.
- **TONE** plays one note of the chord. The key or trig pitch counts chord
  notes up from C. C is the root, C# the next chord note, and so on into
  the next octave. A line recorded this way follows later chord changes
  and edits of the progression.
- **SCALE** lets you play a melody on the regular folded keyboard. Each
  chord supplies its own seven-note scale. Recorded notes keep their pitch.

ROOT, TONE and SCALE play with POLY on or off. On KEYS, ROOT and TONE
show **OCT**. SCALE shows the current chord and the **KB FOLD** setting.
It uses the regular keyboard octave. The voice and strum controls on
the top row are hidden in these single-note modes.

For PROG, ROOT and TONE, set the octave with
**OCT**, encoder E on KEYS. At **NOTE** the key or trig gives the octave,
as before. A number puts the track in that octave whatever note its keys
and trigs have. OCT 5 starts at MIDI note 60, shown as C5 to match the
stock NOTE parameter. FILL's trigs and the **A**
audition then sound there too. Hold a step and turn E to lock another
octave on that trig, for a bass line that jumps an octave on some steps.
A pad of the folded keyboard keeps its own octave.

The **Euclidean sequencer** (FUNC + AMP) drives a following track as the
grid does. Each of its trigs sounds the chord at its place in the bar, so
a ROOT track with OCT set needs no notes on the grid at all. The nth
Euclidean trig takes what step n holds. A chord recorded on step 3, or
a lock there, OCT included, belongs to the third trig. A following track
sounds on every Euclidean trig, including when the corresponding grid
step holds only parameter locks. FILL and recording chords onto the grid still need a track
that is not in Euclidean mode.

Sequenced notes use the chord active at their onset. A **CHRD parameter
lock** supplies that trig's mode. Tracks apply their own VOIC and STRM
settings to the shared chords. VOIC **LEAD** keeps each chord inside the
octave above the played key or trig pitch. Trigs of one pitch then change
chords with the smallest movement of each voice, and a higher key gives
another inversion.

#### Fold to the current chord

1. Enter a progression in **PTN + KEYBOARD**. On the melody track, open
   **TRIG → KEYS** and turn **H (CHRD)** past TONE to **SCALE**.
2. Open **FUNC + KEYBOARD**, turn **H (KB FOLD)** on, then press **NO**.
   Play the regular keyboard with Split off.
3. **TRIG 9** starts on the current chord root. **TRIG 10** plays the
   second degree, **TRIG 11** the third, and **TRIG 1** starts the next
   octave. The root is blue, other chord tones are white and the remaining
   scale notes are dim blue.

For example, Dm7 gives D E F G A B♭ C. When D7 arrives, TRIG 11 changes
from F to F♯ and TRIG 14 changes from B♭ to B. C stays natural. A major
chord selects major, a minor chord natural minor, and a dominant seventh
Mixolydian. For other voicings SCALE chooses a compatible scale, keeping
all chord tones even for custom shapes. It ignores the track's BUILD key.
With no saved chords the pads are chromatic.

During playback the pads follow the pattern. When stopped they preview
the last step selected in CHORDS. Step recording follows the stock step
cursor. Held notes keep sounding at the original pitch. Live and step
recording save the pitches you played. With Fold off the regular keyboard
plays normally. External MIDI notes and sequenced notes keep their pitches.

For just the chord tones, choose **PROG** or **ROOT** with **KB FOLD**
on and BUILD's **KEY** off. If KEY is set, those modes start at its tonic
and add any out-of-key chord notes to that scale, which can shift the pads.
Turning Fold off restores the full chord on PROG and the root on ROOT.

During ordinary **PLAY**, the KEYS keyboard and Chord Builder show the
current pattern chord, even between trigs. On the unfolded BUILD pads the
root is blue, the other chord tones are white and the rest of the scale
is dim blue. Playing keys takes priority on screen. The pads still play
their usual notes, and the modifier keys keep their assignments.

With the sequencer stopped, return to step selection and press **H (FILL)**
in CHORDS to place regular note trigs on the selected track. Turn **H**
to place trigs at saved changes (**CHNG**), or also on every bar (**BAR**)
or every beat (**BEAT**). A track that does not
follow yet is set to PROG. ROOT, TONE and SCALE keep their modes. Each new
trig lasts to the next trig, change or pattern end. On a LEAD track every
trig gets the first chord's root as its pitch. Existing trigs and step
recipes are preserved. Fill needs the track's grid to align with the
progression and its cycle to match the pattern's.

### Write chords by ear with MAP

Open **PTN + KEYBOARD**, select a step, turn **E (MODE)** to **MAP** and
press E. If the KEYS pads are already active, turn E to move straight
to the map. This is the Tonnetz view of the chord you are editing.
The heading shows the step, chord name, notes and an asterisk for a draft.

Press **PLAY** with MAP selected to follow the saved progression. This
works with either step selection or the MAP pads active. The map folds,
pans or zooms toward the next chord, including the return to step 1.
Editing briefly brings back your draft. **STOP** restores the selected
step and draft. Watching the map plays no extra notes.

For a major or minor triad, the three highlighted notes on the left
form a triangle. It points up for major and down for minor.
Each neighbouring triangle shares two of
those notes. Its number matches a TRIG and the chord beside it on the
right. From C, **13** keeps C and G and moves E to D# for Cm. **15**
keeps C and E and moves G to A for Am. **16** returns home.

Press **13–15** to hear the new chord immediately. The triangle folds
across the two highlighted notes the chords share. The fold takes about
a fifth of a second. Press another pad at any point to start the next
move. **16** jumps straight home.

The full page keeps STEP in the header. On the compact TRIG page the
step appears beside the track badge. The chord name includes extensions.
The map shows the basic triad when there is one. Otherwise it shows all
twelve note names and highlights the chord tones. While editing with the
MAP pads, both editors keep the map on the left and the four destinations
on the right, even while you hold **FUNC**.

Try this on a fresh 16-step pattern with C major at step 1 and **SNAP**
at 4 ST. Listen to each move before pressing **H (NEXT)**.

| Step | Play | Hear | Press H to save |
| --- | --- | --- | --- |
| 1 | Press A to audition | C | Move to 5 |
| 5 | TRIG 15 | Am | Move to 9 |
| 9 | TRIG 14 | F | Move to 13 |
| 13 | TRIG 13 | Fm | Stay on 13 at the end |

H saves even an unchanged chord. It advances by the spacing on G, loads
the chord in effect at that step and makes it home. It never wraps over
step 1. If all 16 changes are in use and the write fails, the cursor and
draft stay put. **YES** saves without advancing. Moving the cursor with
the arrows also saves an edit. In the full editor, YES and NO return to
step selection. NO discards the current draft.

| TRIG | Tap from C | Hold FUNC and tap from C |
| --- | --- | --- |
| 13 | Cm, parallel | G, up a fifth |
| 14 | Em, leading-tone exchange | F, down a fifth |
| 15 | Am, relative | D, up a whole step |
| 16 | Return home (HOME or house icon) | A#, down a whole step |

Hold **FUNC** to preview the alternate chords and their lights. These
moves transpose the full voicing. Release FUNC to restore the normal pads.
Pressing the same normal move (13–15) twice restores the original notes,
including custom voicings. Major and minor triads, maj7/m7 and add9/madd9
retain their inversion. On sixths, dominant sevenths and ninths the third
moves and the extension stays. Suspended or ambiguous chords can move
to a triad. White indicates chords in the track key, green marks home.

- TRIG **1–12** or a routed MIDI key sets a new root and home.
- Turn **A–D** to edit ROOT, TYPE, EXT and INV. On the map these controls
  briefly replace the heading. The destinations stay visible. Turning A sets home.
  Press A for one chord or FUNC + A for the whole sequence. Press B to list,
  C to copy or D to paste.
- Turn **E** to switch between KEYS and MAP. Press E or **KEYBOARD** to
  return to step selection. H then returns to FILL.
- Turn **F (MEM)** to recall a chord memory on the current root, or press
  F to recall the displayed slot.
- Turn **G (SNAP)** to choose 1, 2, 4, 8 or 16 steps. For live recording,
  press G and play with the running pattern. Each pad records a whole
  chord on the nearest grid line. The last press on a line wins.
  Press G again to resume stepping with H.

Existing patterns retain their written chords and spacing. Older Tonnetz
LFO settings are ignored during playback. The former MOD destination
appears as None. No changes are generated between written chords.

### Pattern storage and playback

Copy an entire pattern to copy its progression. Copy a track to carry
its trigs, memories, locks and following mode. A pasted following track
follows the progression in the destination pattern.

The pattern extension also carries track defaults, helper requests and
sparse step locks. It is saved alongside the stock pattern and follows
pattern copy and undo. About two seconds after an edit it is also written
into the firmware's working copy of the project, which a power cycle
brings back, so the settings survive one without a project save
(finding 374). Native grid track copy, paste, clear and undo also
preserve the corresponding track settings, locks and recorded notes.
Track paste reports CHORD STEPS FULL and keeps the destination intact when
the keyboard's saved step slots cannot fit the source.
Hold a trig in grid recording and press RECORD, STOP or PLAY to copy,
paste or clear its locks and recipe. Repeat paste or clear on the same
trig within four seconds to undo a shared edit. A clipboard operation that
would exceed recipe capacity leaves the destination intact. The extension
uses the v4 record tail and data space in unused native lock records. The
native writer refuses a save if the extension cannot fit alongside the
current native lock count or if another format owns the record tail.

While switching patterns, the scheduler prepares compatible destination tracks
before the first note is due. It uses that pattern's step settings and notes,
including for early steps with negative microtiming. Held keyboard input
retains ownership across ordinary pattern changes.

Stock skips an audio track's trigs while a key holds the track. The track
keyboard allows each sequenced trig to play even when its predecessor
is still sounding. A key that the player holds on the track still silences
its trigs, as in stock. CANOPY tracks were unchanged.

CANOPY tracks join in while CANOPY is loaded (its host runs from
`services/instrument.dks`). Without it the track keyboard treats every
track as a stock track. An inherited
sound continues to use its legacy performer. Its effective controls appear
on TRIG and go into the pattern on the first performance edit. CANOPY's
SOURCE page retains MIX and its native TUNE and LEVEL/DATA handling.
Wavetable and FM sources add their respective TONE and ENV pages.
Enabling ARP on a pad-only Sound (MIX 0) switches POLY off so the arp
is audible. With POLY off, PATT can use all four CANOPY voices for chord
hits. Turn POLY back on for a blend. With both enabled, MIX balances the
four pad voices and one separately timed arp voice. The shared note scheduler keeps the
legacy 5/Q and 7/Q rates and the original swing percentage on migration.
Packed CANOPY trig locks travel with the generated phrase. Chord, timing and
blend locks apply to the shared scheduler, and timbre locks reach the DSP
before native modulation. The next unlocked phrase uses the Sound's base
values. Native AMP, filter and FX parameter locks still go through the stock
track. A native Sound lock can recall another CANOPY preset from the project
pool for the generated phrase, including its source family and TUNE. Trig
locks still take precedence. Tracks that reference a Sound without a
supported CANOPY record use legacy performance routing.

RELAY 0.5.1 supports shared ARP and KEYS. Enable POLY to play two pitches
when an empty stock sample track is available. AUTO borrows it for the
second note. The playback heads read the owner's committed stereo take
from its start, pitched relative to C5.
They follow the tape's RATE and MIX, and only the recorded signal goes
through the grouped voices. The recorder still owns punch, undo, and
the manual tape controls. While recording, the heads read the last
committed MAIN. A new take, an undo, or a take change retires the old notes.
Released heads relinquish their helper after the finite native AMP tail.
Earlier RELAY builds retain their own motor and recorder. POOL requires
RELAY 0.5.1, its matching firmware, and the updated DTII machine service.

The full design and release checks are in the
[proposal](../../../docs/design/dt2-track-arpeggiator.md). CANOPY uses its internal
voices. RELAY is the
only qualified dynamic machine that can borrow an empty stock track.
Physical DIN, heavy MIDI load, isolated USB audio, routing and DSP
measurements are recorded in the [native output findings](../../../docs/findings/369-track-keyboard-native-output.md).

## Verification

- The host keyboard and sequencer tests cover MIDI ownership, sustain,
  ordered notes, strum, timing, pattern records, Tonnetz moves and pool
  assignment.
- The manual DTII device tests exercise panel controls and capture native
  firmware frames, test simultaneous USB/DIN routing and USB live
  recording, verify that stock audio locks reach generated notes, and
  cover cold project reload, track clipboard and helper reservations.
- CANOPY's SHARC tests check four held pad voices and a separate
  arpeggiated voice with the original blend across pad, wavetable and FM.
