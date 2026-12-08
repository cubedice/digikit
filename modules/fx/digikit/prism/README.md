# PRISM

PRISM is a stereo repeater on one tape: a delay whose time is picked in eight zones, with repeats, a colour filter and a
diffusion network inside the repeat path, a skew between the two sides, reverse and hold. It is modelled on how the Make
Noise Mimeophon behaves; whether it sounds like one is for ears to decide, not for a test.

It is a send effect of the effect framework: it hears the tracks you choose on its page (hold G and press their TRIG keys),
PRISM's output is added to the FX return, and the dry tracks are not touched. With Overloop it plays a transition: it hears
Overloop's loop instead of the tracks (INPT), and Overloop's crossfader and ARM are on its page. Steps 1 to 4 of
[the redesign](../../../../docs/plans/prism-overloop-redesign.md) are built: the engine
([finding 358](../../../../docs/findings/358-prism-repeater-engine.md); COLR as it is now is
[finding 373](../../../../docs/findings/373-prism-colour-table.md)), the send path with the one page
([finding 359](../../../../docs/findings/359-prism-send-effect-and-page.md)), and the loop as its input with the transition on
its page ([finding 361](../../../../docs/findings/361-prism-loop-input-and-return.md)), proven on the SHARC-only rig and the
emulated Digitakt II; the tracks chosen with the TRIG keys in place of the PRS send amounts are
[finding 362](../../../../docs/findings/362-prism-track-select.md). The track choice has not run on hardware, and nobody has
listened.

The first target is Digitakt II OS 1.17. The engine contains no firmware address: its audio comes from the effect
framework, its controls from the control mailbox it imports, its tape from the storage lease it imports.

## Where the sound comes from and goes

- **In:** the tracks PRISM hears, each at full send (the send route's amount 127, gain 1); the others not at all. Choose
  them on PRISM's page: hold **G** and the 16 TRIG keys light up, bright for a track PRISM hears and dim for one it does
  not; a TRIG key turns its track on or off. While G is held the TRIG keys play no note, enter no step and change no
  pattern; when G is released they are the Digitakt's again. While G is held, FUNC + FX shows in the INPT cell how many
  tracks PRISM hears (`5 TRK`); INPT's caption says `NO TRK` while there is none. The choice is one for the whole device, like PRISM's other values: kept in digikit's settings on the +Drive
  with them (`phrase/digikit/prism`), not in kits, patterns or projects, and the same after a restart. A device with
  nothing stored starts with no track, so PRISM is silent until one is chosen. On a device that had PRS send amounts
  (`fx/send/digikit/prism`, from before the TRIG keys chose the tracks), every track with an amount above 0 is heard at
  first. There is no PRS cell on the second page of the track's FX key any more.
- **In, with INPT at LOOP:** Overloop's loop, at the level its crossfader gives it, times a fixed trim of -6 dB
  (`PRISM_LOOP_TRIM` in `src/prism.h`, to be set by ear); the track sends do not reach PRISM then. Without Overloop or
  without a loop that side is silence.
- **Out:** the wet signal times MIX, added to the FX return. **While Overloop is loaded, PRISM's output goes to Overloop
  instead**, which adds it after its crossfader at the same level, so PRISM is heard in full at every position of the
  crossfader, and the loop does not record it (a loop that held PRISM's echoes would play them twice). In plain words: with
  Overloop on the card, PRISM's echoes do not pass through the Digitakt's master compressor, its master overdrive or the clip
  of the master stage, also when no loop is playing; the master volume still applies to them. Without Overloop they go
  through the master as any send effect's return does.
- PRISM uses no cell of the send page on the track's FX key: both of the Digitakt II's cells stay for other digikit send
  effects, and none of them can keep PRISM from running. The stock delay, reverb and chorus keep their sends on the first
  page.

## The page

FUNC + FX opens the FX pages. PRISM's page is laid out as the stock send effects' pages: the stock header (pattern, kit and
tempo, with the `PRISM (4/5)` title for a moment on arrival), the `PRS` tab at the top left and the VOL strip under it
(PRISM's MIX, the level of its wet return: LEVEL turns it), the page indicator on the right, and eight encoder cells at the
stock places with captions below their graphics. As on the stock pages, a turned cell's caption shows its value for a
moment, and holding FUNC + FX shows every value (release FX to return to the captions). RATE's graphic is its value, the
delay time or the sync ratio; its caption then shows the time SYNC gives, or `FREE`.

RPTS adds horizontal dashes and shows ∞ at unity, above unity, or in HOLD. COLR grows from a solid square to an
outline at the uncoloured point, three quarters of the way up. HALO starts with one visible ring. The other rings move away from the center as you turn it
up and converge when you turn it down.

A switch that is on takes its cell's caption, inverted as the stock pages mark one: `FLIP` (ZONE), `HOLD` (RPTS), `ARMD`
(XFAD); SKEW's caption shows `PONG` or `SWAP`. INPT's caption says when PRISM hears nothing: `NO TRK` with no track chosen,
`SILENT` at LOOP before a capture. Changing a track selection from that state returns INPT to LIVE and shows the selected
tracks. Before a capture XFAD's slider has no knob. `NO LINK` in RATE's graphic: the engine does not report.

The LIVE input graphic shows tracks 1–8 on top and 9–16 below. Selected tracks are larger dots. With G held, INPT's
caption is `TRIGS`, inverted: the TRIG keys are editing the LIVE routing. Hold FUNC + FX to see the count. The LOOP input
graphic closes once captured audio is available. In LOOP, new echoes come from the tracks that were sent to PRISM during
the captured pattern. You can prepare a different LIVE selection with G + TRIG while the loop plays.

| Control | Does |
| --- | --- |
| LEVEL | MIX (the VOL strip), 0 to 127 |
| A | ZONE, four ticks a zone. With SYNC each zone is an octave of the synced time (below). Press: FLIP (`FLIP` under the zone name, inverted) |
| B | RATE. Free: the time in milliseconds, a coarse step a tick; with FUNC held a fine step (1016 of them across the zone). Press: SYNC on or off (`SYNC` or `FREE`); with SYNC the encoder steps through thirteen ratios of the zone's 1/1, four ticks each, from `/2` (shortest) to `X2` (longest), `1/1` in the middle |
| C | RPTS, 0 to 127; 96 holds a repeat at its level. Press: HOLD (`INF` and `HOLD`, inverted) |
| D | COLR. Three quarters of the way up the repeats are uncoloured: 0 on screen, and where a device without stored values starts. Turning down from there goes through tape, a BBD's mid-range crunch and a warm BBD to an oil can, each darker; turning up thins and brightens the repeats. The number is the distance from the uncoloured point, `-` below it and `+` above |
| E | HALO, 0 to 127. Spreads the repeats in stereo and adds a darker reverb tail. The upper half adds slow movement to the tail |
| F | Press to cycle through `SKEW`, `PONG` and `SWAP`. Turn to change the offset in SKEW or SWAP. Hold FUNC + FX to show the offset. |
| G | INPT, a two-position switch turned by the knob, four ticks each way: right is LOOP (PRISM hears Overloop's loop), left is LIVE (PRISM hears the tracks it is given). The switch crossfades over 5 ms. Hold G and use TRIG keys to choose tracks. Changing the selection switches silent LOOP to LIVE when there is no capture. INPT goes to LOOP at an armed change that takes a loop, and to LIVE when the loop is dropped or Overloop stops reporting for a while. |
| H | XFAD, Overloop's crossfader. The slider shows the applied position. Turns only while there is a loop. Press to arm or disarm. With FUNC + FX held, the caption shows `LIVE`, a number, or `LOOP`. Before the first loop, it reveals how many steps the next change keeps |
| FUNC + NO | Drop the loop |

With SYNC on, holding FUNC + FX shows the actual playback time under the ratio already shown in RATE. The values are kept in
digikit's settings (`phrase/digikit/prism`), the same for every kit and project; HOLD is not kept. Use UP, DOWN or tap
FUNC + FX to move between effects.

MIX is this page's and only this page's: the effect row's own MIX of the framework stays at unity, and a kit holds no
PRISM value. INPT, XFAD and ARM are not kept anywhere: after a restart there is no loop, INPT is LIVE and the crossfader at
LIVE; a pattern change does not move them. The loop's step count and duration (`LOOP 16 ST 2.00 S`) are on Overloop's page.

## Performing a transition

At the Digitakt, with PRISM and Overloop loaded, PRISM's page open (FUNC + FX until it shows) and the tracks you want PRISM
to hear chosen (hold G, press their TRIG keys, release G):

1. The pattern plays; PRISM echoes it. Press **H**: the XFAD cell's caption says `ARMD`, inverted.
2. Choose the next pattern the usual way (PTN and a TRIG key). At the end of the playing pattern the loop takes over:
   XFAD goes to `LOOP`, INPT goes to `LOOP` by itself (its graphic closes). You hear the old pattern go on with
   its echoes; the new pattern runs underneath, unheard.
3. Play PRISM on the old pattern: ZONE, RATE, RPTS, COLR, HALO, MIX, press C to hold. The new pattern does not reach PRISM.
4. Turn **H** toward LIVE. The new pattern comes in dry; the loop and PRISM's feed fade together, and what PRISM holds rings
   on as RPTS lets it.
5. At LIVE: the new pattern alone, with the last echoes of the old one. Set PRISM up for the new pattern; hold **G** and
   choose the tracks of the new pattern PRISM shall hear. The choice does not switch INPT, and PRISM goes on hearing nothing
   new until step 6.
6. Turn **G** to the left: INPT goes to LIVE and PRISM works on the chosen tracks of the new pattern.

The loop stays until the next armed change or **FUNC + NO**; when it is dropped INPT goes to LIVE. If you put INPT at LIVE while the
crossfader still stands at LOOP, PRISM hears the chosen tracks of the new pattern and you hear its echoes over the loop:
allowed, but the new pattern then reaches the output through PRISM before you turn H.

## SYNC, after the Mimeophon

With SYNC the repeats follow the pattern's tempo the way the Make Noise Mimeophon's do with its Tempo input: ZONE scales
the synced time by octaves, and RATE picks a ratio inside the zone ([finding 364](../../../../docs/findings/364-prism-sync-zones.md)).

- **The 1/1.** The beat (a quarter note at the pattern's tempo) is the 1/1 of the zone that fits it best: the zone whose
  centre, the geometric mean of its free range, lies nearest the beat in log terms. Each zone above doubles the 1/1, each
  below halves it. At 96 BPM the beat (625 ms) is ECHO's 1/1, SLAP's is an eighth note and LONG's a half note; at 60 BPM
  (1 s) the beat is LONG's 1/1; at 120 and 180 BPM ECHO's; above 253 BPM SLAP's; below 34.2 BPM PHRS's.
- **The ratio.** RATE with SYNC steps through 13 ratios of the 1/1, four ticks each: `/2`, `/1.75`, `/1.67`, `/1.5`,
  `/1.33`, `/1.25`, `1/1`, `X1.25`, `X1.33`, `X1.5`, `X1.67`, `X1.75`, `X2` (1/2, 4/7, 3/5, 2/3, 3/4, 4/5, 1, 5/4, 4/3,
  3/2, 5/3, 7/4, 2 of the 1/1). As in free mode, a turn to the right is a longer time: `X2` is the longest, `/2` the
  shortest. This is the reverse of the Mimeophon's Rate knob, which PRISM does not copy here.
- **The time** is beat * 2 ^ (zone - the beat's zone) * ratio frames, at most 10.7 s (the top zone's high end), computed in
  integers by `core/phrase-control` once a block from the tempo of the position suffix; without a tempo the last one
  stays. At slow tempos the top zone reaches that bound and the longest ratios give the same 10.7 s: while the beat is
  LONG's 1/1 (34.2 to 89.4 BPM) LOOP's `X2` below 44.9 BPM, `X1.75` below 39.3 BPM and `X1.67` below 37.4 BPM; just above
  89.4 BPM (the beat ECHO's) LOOP's `X2` by up to 40 ms. Nothing else reaches it.
- A zone or ratio change, or a new tempo, changes the time once: the engine crossfades to it, with no pitch bend.
- The ratio is the saved value that was the note length before: a stored note above 12 is 12 (`X2`); without a stored
  value it is the 1/1.

## Controls of the engine

The engine reads control words (`sdk/dsp/contract/dk_phrase.inc` has the layout, `src/prism.h` the constants that can be
tuned); `core/phrase-control` fills them from the page's values.

| Control | Range | What it does |
| --- | --- | --- |
| ZONE | 1..8 | Picks the time range: 1 to 10 ms, 5 to 40 ms, 20 to 120 ms, 60 to 350 ms, 150 ms to 1 s, 0.5 to 2.7 s, 1.3 to 5.4 s, 2.7 to 10.7 s. A change crossfades to the new time; the pitch does not bend. |
| RATE | 0..1 | The time inside the zone, `low * (high / low) ^ RATE`. A change glides: the pitch of what is on the tape bends, like tape (at most an octave down or a fifth up). |
| SYNC | on, off | On: the time is the frames the control provider gives (a ratio of the zone's 1/1 at the tempo, below); ZONE and RATE are then not read. Each change crossfades; the pitch does not bend. |
| RPTS | 0..1 | Repeats. 0 is one echo; 0.75 holds a repeat at its level for ever; above it the level grows by up to 1.1 a repeat until the limiter holds it. |
| COLR | -1..1 | Colour of the repeats, after the Mimeophon's Color. 0.5: uncoloured. Below it every repeat passes a low pass, a high pass and a saturation whose settings follow a table: tape (0.25: 8 kHz), a mid-range crunch (-0.25: 350 Hz to 2.8 kHz, the most saturation), a warm BBD (-0.5: 2 kHz), an oil can (-1: 150 to 600 Hz), with more slow pitch drift the further down. Above it every repeat loses lows (up to a high pass at 900 Hz) and its top is lifted a little. |
| HALO | 0..1 | Spreads each repeat and brings up a damped stereo reverb, audible with RPTS at 0. Above halfway, two slow motions vary the diffusion. 0 is an exact bypass |
| SKEW | -1..1 | Above 0 the left side is shorter and the right longer by the same ratio (up to 1.5). Below 0 the reverse applies. A change glides. |
| Feedback route | SKEW, PONG, SWAP | In SKEW, feedback stays on its side. PONG sums the input to mono and sends equal-time echoes alternating left and right. SWAP crosses the stereo feedback paths and uses the stored skew offset. Both the route and the skew offset are saved. |
| FLIP | on, off | The repeats play backwards: each stretch of the time is read from its end to its start. |
| HOLD | on, off | The input is closed and what is on the tape repeats without loss. ZONE, RATE and FLIP then pick a part of the held sound and leave the tape as it is. Releasing records again. |
| MIX | 0..1 | Level of the wet signal. The engine writes the wet signal only. |

Every jump of the read position (a zone change, a SYNC step, FLIP, HOLD, the seam of a reverse stretch or of a held loop)
is a crossfade of 20 ms between two read heads with equal power.

## The engine

```
 input (the tracks it hears, at full send) ──────────┐
                                                     ▼
 tape ──► two heads a side ──► COLR ──► HALO ──┬──► + HALO reverb ──► x MIX ──► FX return
  ▲                                            │
  └───── + ◄──── limiter ◄──── x gain of RPTS ◄┘
```

- `src/dsp/prism.s`: the entry, the checks of the mailbox and the lease, the capture of the selected send before it
  enters the repeater, the plan of a block (times, hold state, each side's head program), and the status.
- `src/dsp/heads.s`: the read heads: glide, crossfade, reverse segments, the held loop.
- `src/dsp/loop.s`: the colour filter (its high pass is the DC blocker where the repeats are uncoloured) and its
  table; the output, the limiter and the write to the tape.
- `src/dsp/halo.s` spreads the repeats through four lattice all-pass lines of 97, 137, 191, and 251 frames. Two damped,
  cross-coupled lines at half rate add a longer stereo reverb to the wet return. The same HALO knob controls both stages.

The tape is the first bank of the storage lease, 1,032,192 stereo float frames on the device (21.5 s); the longest time
is half of it. Each pass through the tape adds COLR and the early HALO diffusion. The late reverb feeds the wet return.
HOLD freezes the tape, and COLR and HALO continue to shape the output. See finding 358 for the tape design.

**Rest.** While nothing sounds the engine does not run its block
([finding 378](../../../../docs/findings/378-prism-rest.md)). It rests once the whole written tape holds silence (under
2^-40; one length of the tape after the last sound it wrote, 21.5 s on the device), the wet signal was silent for 4096
frames after that (4.8 s with HALO up, for its late network), and nothing is left to finish: no crossfade, no HOLD being
taken or released, both sides playing. So HOLD on a sounding tape and repeats at unity never rest. A resting block checks
the link, the controls and the input, writes silence to the tape and the output and publishes the same status as ever; it
costs about a third of the lightest block that plays (1334 rig instructions against 3577). A sound at the input (the tracks, or the loop at INPT LOOP) or a
turned control runs the block in full again, from silence: the filters, HALO's lines and the late network were emptied,
RPTS, COLR, HALO and MIX take their values at once, and a time changed in silence is there without a glide. The slow drift
of the dark colours and the turn of a reverse segment go on from where they stood. While PRISM rests it puts nothing in
Overloop's mailbox, and Overloop skips adding it.

## Verification

```bash
pnpm nx:pilot run digikit/prism:test-dsp          # the engine on the SHARC-only rig, and PRISM coupled with Overloop, about 3 minutes
pnpm nx:pilot run core/phrase-control:test-host   # the control provider: values to control words, SYNC's zones and ratios, the transport
pnpm nx:pilot run core/phrase-ui:test-host        # the page: encoders, presses, the cells' texts, what is drawn
pnpm nx:pilot run digikit/prism:test-device       # the emulated Digitakt II: the page, the send path, beside CANOPY and Overloop, the transition
pnpm nx:pilot run digikit/prism:pack              # the package for the Digitakt II
```

`tests/engine.rig.test.ts` runs the assembled engine behind the production effect adapter, with stand-ins for the storage
descriptor and the two mailboxes (`tests/provider.s`, `tests/engine-rig.ts`). Each claim above has a number there: the
click measure at every kind of jump, the pitch during a glide and through a jump, the level from repeat to repeat, the
loss a repeat in three bands at the rows of COLR's table and between them, HALO at 0 against a build without it, the times of the two sides, the held loop turn
against turn and the bank's words while held. It prints the numbers at its end. Every block of every case is held to the
effect contract (the hook returns, the registers come back, no fault, finite output), the module's stores are held to
its state, its output, its bank and its words of the wet mailbox, and the heaviest block is the `dsp_cost_fx` of
`module.toml` (core/fx included; rig instructions, not a cycle count of the SHARC). The loop as the input and the route
have their cases there too; `tests/transition.rig.test.ts` couples PRISM and Overloop block by block (`tests/pair-rig.ts`):
the handover between the FX return and Overloop, the transition with PRISM sounding, INPT at LIVE over the loop.
`tests/rest.rig.test.ts` holds the rest: when it starts and when it must not, what wakes it, the status and the wet mailbox
while it lasts, and a note after it against the same engine kept awake. `tests/active-pins.rig.test.ts` pins the output, the
mailbox and the tape of five runs bit for bit, for changes that only shorten the path.
A block that plays a steady tone costs 3577 rig instructions with HALO off and 8070 with HALO 0.5 (6127 and 11449 before
finding 378), core/fx included; the dark colours cost about 5000 more, for the drift's glide.

The device tests run the patched firmware with the SHARC core. `tests/ui.device.test.ts`: the page opens, each encoder
and LEVEL moves its value, its control word and its cell, the three presses switch, FUNC + RATE is fine, G and H change
nothing. `tests/send.device.test.ts`: a note of a track with a PRS amount comes again after the engine's time at the gain
of the send law times MIX; a track with amount 0 is not heard by PRISM; with every amount at 0 the output is, sample for
sample, the one of the card without PRISM. `tests/coexistence.device.test.ts`: CANOPY, Overloop, PRISM and remote on one
card. `tests/transition.device.test.ts`: the transition of the plan's section 4 from PRISM's page with two patterns of the
test instrument, and the level of PRISM through Overloop against through the FX return.

### Listening

```bash
pnpm nx:pilot run-many -t build,cli -p sharc-rig patchkit               # the rig and patchkit binaries, once
node modules/fx/digikit/prism/tests/render-audio.ts out/runs/prism-audio        # every case: about 2.5 minutes, 210 MB
node modules/fx/digikit/prism/tests/render-audio.ts out/runs/prism-audio hold-moves zone5-burst   # or the named ones
```

writes `<name>.wav` (the input plus the wet signal, each at half level), `wet/<name>.wav` and, for a full run,
`README.txt` with each file's input, controls and changes: every zone with a plucked note and with a chord, RATE moved
free and in SYNC steps, zone changes, RPTS from 0 to 1, COLR at every row of its table, HALO in steps, SKEW, FLIP, and HOLD with
ZONE, RATE and FLIP moved. It prints one line a file (`hold-moves: 28.0 s of audio in 28 s`). The files are renders of the
rig, not recordings of a device, and are never committed.

```bash
node modules/fx/digikit/prism/tests/transition-audio.ts out/runs/prism-transition-audio   # a whole transition with Overloop: about five minutes
```

writes `transition-in.wav` (what the tracks play), `transition-out.wav` (what is heard) and a `README.txt` with the time of
every step: pattern A with PRISM, ARM, the change, PRISM played on the loop, the crossfader to LIVE over two bars, G. Both
engines run on the rig coupled as the device runs them (`tests/pair-rig.ts`); the master stage is its linear case.

## Limits and what is open

- At the armed change PRISM hears the new pattern for one block (0.7 ms): it runs before Overloop in a block and takes
  the loop from the next one. Its echo of that block is the only trace of the new pattern in PRISM.
- If PRISM is switched off (unloaded) while Overloop adds its output, that output stops without the framework's one-block
  fade.
- Nothing ran on hardware, and nobody has listened.
