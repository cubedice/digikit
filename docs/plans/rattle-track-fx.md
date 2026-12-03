# RATTLE track FX

Target Digitakt II OS 1.17. RATTLE is an insert on each audio track. Its
three-letter display code is `RAT`. It takes its sound direction from the
Tiny Amp Destroyer's mid-forward small-amp breakup, from edge-of-breakup drive
to compressed, boxy saturation. [JAM Pedals' Tiny Amp Destroyer](https://www.jampedals.com/products/tiny-amp-destroyer)

## Track FX and detail controls

The stock Track FX page already uses encoders A–H. Put `RAT` on H of the
existing Track FX extension page, the second page of the FX key. The custom
send amounts keep cells A and B. That page exists today only while a send
effect is routed, so the FX key's page list (`fxp_keylist`) must also offer it
when RATTLE is admitted, including with zero custom sends. Set that condition
before the main screen view is built, as the send count is set, or the page
appears only after a restart. Keep the stock Track FX page and global
send-page navigation available through their current gestures.
[Track FX extension finding](../findings/64-fx-send-page.md)

H is a cell that RATTLE's hooks own, not a native parameter row. The send
cells use Sound indices 69 and 70, the only indices no stock parameter uses,
so no Sound index is left for `RAT`. The seven values belong to the track's
Sound, as the stock Track FX parameters do (owner, 2026-12-02: "Make it work
similarly to other track fx", then "Sounds and parameter locks"). They travel
with Sound save and load, the sound pool, sound locks, the copies of tracks,
kits and patterns, and the stock reloads. Each control takes parameter locks
as OVER does: a turn with trigs held records a lock on each held trig, live
recording records one on the playing step, the cells show a held trig's
locked values, pressing the encoder with the trig held clears it, and the
stock copies, pastes and clears of trigs, tracks and patterns carry the locks.
The DSP takes a Sound's values and a trig's locks where and when it takes
OVER's (step 4e). `RAT` takes no LFO and no MIDI CC (not requested). Press-and-
turn keeps its coarse step. Page copy and paste carry H with the page, page
reload restores it from the saved Sound, and randomize leaves H alone so it
cannot jump into full breakup.

Turning H changes `RAT` from 0 to 127. Zero bypasses the insert. At 127 the
selected insert point receives the full wet signal. Intermediate values blend
the insert's dry input and wet output. The track FX cell shows the amount
using the page's existing value-display convention.

Pressing H opens the **RATTLE** detail view for the selected audio track.
Encoders A–F and H edit the values directly. H repeats `RAT`, so the blend
and the drive can be set together. Edits apply as the encoders turn. **NO**
returns to the same Track FX page. Like a stock parameter page, the view
follows a track change and shows that track's values. It also shows the new
values after a pattern change. Selecting a track that cannot use RATTLE, or
leaving the page, closes the view. The view header identifies the track and
shows PRE or POST.

| Encoder | Label | Function | Initial value |
| --- | --- | --- | --- |
| A | DRIVE | Sets the gain into the breakup stages | 40 |
| B | TONE | Balances dark and bright breakup around a neutral midpoint | 64 |
| C | SAG | Deepens the gain droop and recovery under loud input | 20 |
| D | CAB | Selects OPEN, BOX, or RADIO cabinet voicing | BOX |
| E | OUT | Trims the wet signal from −18 to +6 dB | 0 dB |
| F | ROUT | Places RATTLE before or after the filter machine | PRE |
| H | RAT | Sets the blend, the same value as the Track FX cell | 0 |

DRIVE, TONE, and SAG use 0–127. Try BOX with low `RAT` and moderate DRIVE on
drums for parallel grit. Turn DRIVE and SAG up on a sample with loud attacks
and gaps between hits to hear the gain recover. SAG follows the sample's own
level, not the AMP envelope (see Routing and audio).

Implement the page through the track `ParameterPageView` adapter. Use the
existing FX extension key-list and page descriptor machinery to participate
in page cycling. The native CHRD overlay is the model for owning encoder
turns, a short click on release, and view focus. Treat H release as a click
only when the encoder stayed still during the press.
[FX page table](../../services/fx/src/fxpage/table.rs) ·
[FX page hooks](../../services/fx/dks/src/hooks.rs) ·
[CHRD view](../../runtime/platform/track-keyboard/src/trig-view.c)

## Routing and audio

Each audio track owns two mono voice blocks, 2t and 2t + 1. A mono sample
plays in both, and each is half of what reaches both output channels; a stereo
sample puts L in 2t and R in 2t + 1 (step 1b). The stock chain driver
runs each stage over all 32 blocks before the next stage. Both insert sites
run once a block over all 32 blocks: PRE right after the pre-filter overdrive
scan and POST right after the post-filter one, each before its side's SRR and
base-width filter (BW.RT picks the side) and both before the AMP envelope and
pan (steps 1a and 1b, finding 380).
[Stock DSP chain](../findings/53-stock-dsp-shape.md) ·
[Stock voice chords](../findings/375-stock-voice-chords.md) ·
[Insert sites](../findings/380-rattle-insert-sites.md)

**PRE** places RATTLE before the filter machine so the filter shapes the
harmonics RATTLE adds. **POST** places it after the filter machine so resonant
peaks can drive the breakup. `ROUT` is independent of the stock OD.RT setting.
Use the same boundaries around the filter machine that OD.RT exposes.
[Digitakt II manual, FX page](https://www.elektron.se/media/2026/10/Digitakt-2-User-Manual_ENG_OS1.17_260930.pdf#page=58)

```text
PRE    block → BR → [OVER] → RATTLE → [SRR] → filter machine
             → [OVER] → [SRR] → AMP → pan → sends
POST   block → BR → [OVER] → [SRR] → filter machine
             → [OVER] → RATTLE → [SRR] → AMP → pan → sends
```

OVER and SRR run on the side of the filter that OD.RT and SR.RT choose; each
runs once. On both routes RATTLE comes after the overdrive of its side and
before the SRR of its side. Because both sites precede AMP, DRIVE and SAG react to the sample's own level,
and the AMP envelope then shapes the broken-up signal, as it does for the
stock overdrive.

Chord copies and hidden voices are summed into the owner's voice block before
the track's filter, so RATTLE breaks up a chord as one signal, as an amp
would. A borrowed helper track runs its own chain; it uses the owner's RATTLE
record for the notes it plays for the owner, so a chord sounds the same across
helpers.

The blend runs at the selected insert point. Inside that block the output is
`dry + amount * (wet - dry)` with the amount normalized to 0–1. OUT scales
the wet branch. Add makeup gain linked to DRIVE so the wet branch stays near
the dry level at OUT 0 dB; `RAT` then blends tone rather than loudness, and
OUT trims. Ramp continuous controls. A CAB change crossfades the old and new
cabinet outputs over one ramp. For a live routing change, ramp the blend to
dry, switch the active hook at a block boundary, reset the RATTLE state, and
ramp back. The stock filter continues processing through the transition.

Prototype a small pre-emphasis filter feeding two bounded, mildly asymmetric
drive stages. A shared envelope detector lowers gain on peaks and recovers
between hits. Follow the shaper with DC removal, a tone tilt, and fixed
minimum-phase cabinet filters. OPEN uses the broadest bandwidth, BOX gives
the strongest midrange focus, and RADIO narrows both ends. Keep a track's two
blocks separate and link their gain reduction: both arrive in the same call,
so both blocks get the same sag coefficient from the current block. The cabinet filters and DC removal shift the wet branch's
phase against the dry input, so a partial blend can cancel some frequencies:
check it with the blend sweep under Release checks.

Measure aliasing at the proven insert rate with a swept sine at maximum DRIVE,
against the stock overdrive at maximum. Pass when RATTLE aliases no more than
stock OVER. The cycle share below is unlikely to fit 2× oversampling, so start
from shapers that alias less (smooth polynomial curves, first-order
antiderivative antialiasing) and add oversampling only if they fail.

Keep each block's filter history with its track and precompute drive and tone
coefficients outside the sample loop. At settled zero mix, skip RATTLE's
sample loop. Also skip a block whose input is silent once RATTLE's own
tail has decayed; an inactive stock voice arrives as a zero-filled block.
A mono sample gives both blocks the same signal (a stereo sample does not);
step 2 measures whether reusing the first block's result for the second saves
enough to keep. Confirm
both insert sites use the same track identity even when a machine or filter
takes an alternate stock path.

## DSP budget

The device has little headroom. On the owner's pattern with CANOPY ARP and
POLY, the largest block cost 95–103 % of a block before the CANOPY load
budget, and single blocks still reach 97–98 % with it. Stock tracks start
losing note-ons, without any overrun, somewhere between 91 % and 95 %. The
stock tracks of that pattern alone cost about 603,000 cycles (90.5 %).
[CANOPY DSP load budget](../findings/377-canopy-dsp-load-budget.md)

A block is 666,667 cycles at the assumed 1 GHz: 32 samples at 48 kHz. The
provisional ceiling of five percentage points with all 16 tracks engaged is
about 33,300 cycles a block. That is about 1,040 cycles for each of the 32
voice blocks, or about 32 cycles a sample. Each site is one call a block over
all 32 blocks, so the call overhead is paid once and a track's two blocks
can be processed together.

RATTLE cannot shed load without an audible dropout, so other work pays for
it. Its cycles land in the block handler's cost, which both the CANOPY budget
(`_iv_budget_limit`, 615,000) and the chord-copy budget (`_cs_limit`,
560,000) read. Engaged inserts therefore push CANOPY into pressure sooner and
drop chord copies sooner. On the owner's pattern, 33,300 more cycles of
stock-track load passes 615,000 on its own, and finding 377 notes that
CANOPY then sits at high pressure, mostly silent. Choose before release:
accept that order, or cap the number of engaged tracks.

Measure early, on hardware. The emulator's cycle counts have no hardware load
model. Step 1 runs a fixed-cost dummy insert on the DTII with the owner's
pattern, and step 2 records the real kernel's cycles per voice block in the
SHARC rig against the 1,040-cycle share. Neither waits for the UI.

## Implementation sequence

1. **Prove both insert sites.** The payoff is a playable insert that also
   works around the native filter. Confidence in the stage order is good.
   Confidence in the patch contracts is provisional until measured.
   [Stock DSP chain](../findings/53-stock-dsp-shape.md) ·
   [Filter dispatch](../findings/148-filter-machines.md) ·
   [CANOPY native track processing](../findings/343-canopy-post-fx-amp.md)
   - **1a, done in the emulator (finding 380).** The candidate joins
     `0x1c6b9d` and `0x1c6edc` are loop-counter steps inside the overdrive
     scans and cannot hold a 48-bit hook. The sites are the first 48-bit
     instructions after each scan, `0x1c6bab` (PRE) and `0x1c6ee8` (POST),
     declared in `ports/fw/dsp/voice.toml` as hashed anchors with `.next`
     resume sites. The fixture `test/rattle-probe` and its device test prove:
     once a block over the 32 voice blocks; track t is blocks 2t and 2t + 1;
     PRE between the two overdrive scans (OVER driven, both OD.RT ends); PRE
     before and POST after the filter (a bias through a highpass; confounded,
     and proved again in 1b). Still open
     from 1a: the fixed-cost dummy insert on the DTII (DSP budget), and a
     paired bit-exact bypass render against an image without the probe.
   - **1b, done in the emulator (finding 380, step 1b).** Every filter type
     and the filter skip, every sample machine including STRETCH, a stereo
     sample (block 2t is L, 2t + 1 is R), a chord's copies, hidden voices and
     CANOPY keep track t in its two blocks at both sites. A helper track's
     notes are in the helper's own blocks; the DSP pool map
     (`_tk_pool_mask`, `_tk_pool_owners_low` and `_high`) names its owner,
     whose record the helper's blocks must take. A bias step proves the
     filter sits between PRE and POST; the step 1a highpass proof was
     confounded by the base-width filter (stage `0x1ccbd8`, BW.RT), which
     sits after PRE when routed PRE FLTR. The track keyboard and CANOPY
     cases ran on main's services: on this branch
     `services/track-keyboard.dks` is 1,860 bytes over the staging buffer.
   - **Fallback.** If one site fails, ship the other without `ROUT`. If both
     fail, use H2 at the sends-driver entry, which sees each track's stereo
     bus after AMP, level, and pan. One call there can process every track
     with L and R paired in SIMD, the stereo link is direct, and SAG follows
     the AMP envelope, but `ROUT` is lost. H2 is already RELAY's input anchor
     (`dsp.fx.fn.relay_input`), so RATTLE must chain with RELAY there and
     decide whether RELAY records RATTLE's output.
   A verified site, or the chosen fallback, comes before the UI work.
2. **Build the processor and control link.** Put the DSP kernel behind a
   track-scoped insert adapter. Feed it a complete, versioned per-track
   control record. Publish changes at block boundaries and reject stale
   track or pattern ownership. A cleared or absent record resolves to
   zero mix. Prove the shaper, sag recovery, cabinet response, aliasing, and
   gain staging in the SHARC rig before connecting the editor, and record
   the kernel's cycles per voice block. Name the artifact RATTLE ships as and
   its seam version. When the seam changes, install the image and the
   service file together.
   - **Done, first version (finding 381).** `core/rattle`
     (`runtime/platform/rattle`): the DSP kernel at both sites, 16-word
     versioned records with an owner word and head and tail sequence words,
     published from `_rt_stage` once a block. A torn, repeated or misdirected
     record waits; an absent or cleared record is zero mix. Rig tests cover
     bypass bit-exactness and registers, the ramps, bounds and DC, sag,
     cabinets, crossfade, route change and publish. In the emulator, a staged
     record breaks up track 1 at PRE and at POST, and a cleared one returns
     it to dry. The artifact is a core module with no seam yet.
   - **Done, the control link (finding 382).** core/dsp-link window 5, the
     module buffers: a module sends into a DSP buffer it exports itself
     (a `link_buffers` entry of field kind `own`, `dl_send_buf`). core/rattle's
     image tick cooks the 7 settings into records, with a makeup gain linked
     to DRIVE, and sends them into `_rt_stage`. In the emulator, DRIVE 40 sits
     +5.1 dB over the dry level of a quiet sine (+22 dB before the makeup).
     Historical: 4e replaced this link, and window 5 and the `own` kind were
     removed from core/dsp-link and patchkit on 2026-12-02.
   - **Still open.** A helper track's blocks take the owner's record (step 1b:
     the kernel reads the track keyboard's pool map at PRE, which needs its
     words exported). The makeup's reference level (a block peak of 0.25) for
     the listening review. Aliasing (finding 383): from DRIVE 64 up RATTLE
     aliases 9 to 49 dB more than stock OVER at its maximum, which also
     saturates far less; first-order ADAA would take 14 to 19 dB off for about
     +350 instructions a voice block, 2x oversampling less for more. The
     owner chose option 1: the DRIVE top eased to x32 and pre-emphasis
     falling with DRIVE (done). DRIVE 64 is now at stock's level on a quiet
     tone; DRIVE 127 stays 26 to 43 dB over: ADAA, or accepting it, after
     the listening review.
   - **Done, the cost (finding 383).** A track's two blocks run as the SIMD
     lanes and the passes are pipelined: 582 instructions a voice block at
     full mix, 859 at worst (a cabinet crossfade), against 1,737 before and
     the 1,040 share. On the DTII (bench build, 2026-12-02), all 16 tracks
     engaged cost +2.2 points of a block with the sequencer stopped and
     +2.4 playing: silent tracks dominate, so the silent path now tests the
     input in place and skips the rest, and RATTLE counts its own cycles in
     DSP stats rows 12 to 15. Read from those rows on the device (finding
     383, "Cycles on the device"):
     - a silent track: 253 cycles (was about 925);
     - a track on the full path: 3,645 cycles, about 1,820 a voice block,
       1.75 times the share;
     - the idle call: about 3,960 cycles a block.
     All 16 tracks sounding would take about 9.3 % of a block against the
     5 % budget, so the budget order decision stands.
   - **Done, the idle early-out (finding 383).** The publish runs only after
     a chunk of the link, and the scan only while a track has work ahead.
     An idle block now costs 65 + 57 instructions at the two sites, against
     478 + 297. On the device that is about 321 cycles a block (was 3,958).
   - **Measured, L1.** A measurement build with RATTLE's records and state in
     L1 block 2 (RATTLE_L1) cut a track on the full path to 2,605 cycles (was
     3,645), so all 16 tracks sounding would take about 6.4 % of a block
     (finding 383, "The early-out and L1 on the device").
   - **Done, the L1 placement (finding 383).** The kernel's data is a second
     DSP object, `src/dsp/rattle-l1.s`, in the port's new `dsp.l1` region (L1
     block 2 below its cache), loaded by the boot stream as one FILL block.
     On the DTII it boots, and a track on the full path costs 2,595 cycles,
     as in the measurement build.
3. **Add the Track FX slot and submenu.** Expose H only for audio tracks and
   only when the adapter can apply RATTLE. Hook turn, draw, and click on the
   track page's native handlers. Test alone, beside one and two custom send
   controls, and while the global send menu is available. The click handler
   must return the user to the same page and selected track. Test that a
   trig-held turn sends no MIDI (and, until step 4f, records no lock), that the detail view
   follows a track change, and the page copy, paste, reload, and randomize
   rules above.
   - **Done in the emulator, first version.** The FX key's view is a plain
     `ParameterPageView` (table `0x401f879c` on 1.17, pages 12 and 36), not
     the FX view. core/fxview now owns its draw, key, turn and encoder slots
     too (`cf.page.site.param_page_*`) and calls core/rattle's page adapter
     there (`src/cf/ui.c`; the model of the controls is `src/cf/controls.c`).
     The fx service offers the extension page without a send effect through
     the seam **`rattle_fx`, version 1**: an image table of core/rattle that
     the service finds by name when it starts, before the main screen view is
     built, and into which it writes the page's code. core/rattle asks the
     boot for `services/fx.dks` itself (`boot_need_fx`). RATTLE ships as the
     image module core/rattle with `services/fx.dks`; install both together
     when the seam's version changes.
   - The cells turn through the stock encoder filter with the value class of
     a stock parameter, so the lead-in, the acceleration and the coarse
     press-and-turn step are the stock ones, and they draw that parameter's
     stock graphic: DRIVE as OVER, TONE as the filter's ENV depth (a knob with
     - and +), SAG, OUT and RAT as a plain knob (RESO, as the send knobs
     beside RAT), CAB and ROUT as OD.RT (CAB as text). The header shows `RATTLE=40`
     while H turns, as the stock title shows a turned parameter, and
     `RATTLE T01 PRE` in the detail view. A trig-held turn changes the
     amount, writes no lock (superseded: step 4f) and sends no MIDI; the held step is marked edited,
     as a stock lock edit marks it, so its release keeps the trig.
   - Tests: `runtime/platform/rattle/tests/rattle-ui.device.test.ts` (the cell
     alone, the click, the CAB and ROUT values, the record staged and
     published, a playing track breaking up, a track change, a MIDI track,
     NO, a trig-held turn against a held stock knob that does record a lock)
     and `rattle-ui-sends.device.test.ts` (beside one and two send cells, and
     the FX view of FUNC + FX); host tests in `tests/cf.test.ts` and
     `services/fx/tests/table.rs`.
   - Cost: cf.expansion about +3.4 KB (core/rattle's object +3.2 KB, core/fxview
     +0.2 KB); `fx.dks` +0.25 KB.
   - **Still open.** The display code `RAT` and the header name `RATTLE` are
     the constants `RATTLE_CODE` and `RATTLE_NAME` of `src/cf/rattle.h`. Page
     copy and paste, reload and randomize: step 4.
4. **Make the seven values Track FX of the Sound.** The owner's decision of
   2026-12-02 ("Make it work similarly to other track fx", then "Sounds and
   parameter locks") replaces this step's earlier rules (values per pattern
   and no lock). The values belong to the track's Sound: they go with Sound
   save and load, the sound pool, sound locks, track, kit and pattern copies,
   and the stock reloads. Every control takes parameter locks as OVER does.
   These rules stand: randomize leaves H alone; page copy and paste carry H
   with the page; no byte goes into a field of Elektron's formats that stock
   firmware reads or defines (stock-skipped or stock-zero-filled positions
   are allowed, as CANOPY uses them). LFO and MIDI CC are not part of it
   (see "LFO and MIDI CC" below). Owner (2026-12-02): "If there's no spare
   room it's fine" for presets of CANOPY and RELAY Sounds. A +Drive preset slot
   has 2,982 spare bytes (finding 385), so 4d carries their RATTLE values there;
   losing them is only the fallback (4d).
   [Sound persistence precedent](../findings/351-canopy-sound-persistence.md) ·
   [Trig locks precedent](../findings/347-canopy-trig-locks.md) ·
   [Stock reference and reloads](../findings/384-rattle-pattern-values.md) ·
   [Firmware facts](../findings/385-rattle-sound-and-lock-facts.md)
   - **Superseded: the values per pattern** ([finding 384](../findings/384-rattle-pattern-values.md),
     never installed, so no project holds them). A typed entry `RTTL` after the
     track keyboard's record in the pattern record's extension, an 18,692-byte
     heap store, the playing-table follow and a pattern working-copy write.
     Stock Track FX follow a kit, sound and page reload, which read the kit
     record; the pattern entry followed none of those and did follow a
     sequence reload, which stock Track FX do not. Step 4c removed it (the
     store, the `RTTL` entry and its writer and reader, the playing-table
     follow and the working-copy write); finding 384 stays as the record of it
     and of the stock reference.
   - **The design.**
     - *Values in RAM.* A store of the seven values for each kit-track Sound
       (129 kits of 16) and each pool Sound (128): 2,192 slots of 8 bytes and
       256 sealed temporaries for Sounds copied elsewhere (clipboards, undo,
       the reload's temporary kit), about 23 KB of bss. It follows CANOPY's
       association store: whole-Sound copies and fills (core/copy-watch), the
       Sound loader `0x400db3b2`, the Sound writer `0x400dba94` and the Sound
       initializer `0x400e65c8`, but not the machine-type write (stock keeps
       Track FX across a machine change).
     - *Values on the card.* A Sound whose record payload CANOPY and RELAY
       left zero takes a 14-byte RATTLE payload in record positions 4..28 step
       4 (`0xd2 'R' 'T' 'L'`, version, the seven values, CRC-16), which every
       container of Sound records then carries: kits, the pool, presets, the
       working copy. A CANOPY Sound has no position left (stock 69, CANOPY 20,
       position 32 reserved, CANOPY's formats 4 and 5 also 0 and 90), and RELAY's
       payload is under its own CRC, so their values go into the kit record's
       tail (`+0x573e..+0x5800`, 194 bytes: entry `RTKT`, at most 155 bytes for
       16 tracks with a seal each) and the project's gap after the pool
       (`0xdc8484..0xdc8600`, 380 bytes: entry `RTPL`, 37 Sounds). A +Drive
       preset uses 0x45a bytes of a 4 KiB slot; 2,982 bytes are neither written
       nor read, so two hooks on the preset writer's and reader's lengths carry
       a trailer for CANOPY and RELAY presets (4d, the owner's decision).
     - *Locks.* Stock lock lanes in RAM, so the stock set, clear, copy, paste,
       undo, trig delete, lock counts and trig LEDs serve them: lane (t, 0)
       RAT and DRIVE, (t, 69) TONE and SAG, (t, 70) CAB, OUT and ROUT, each a
       15-bit mixed-radix code with "unlocked" in each field (lane 0's codes
       never have a zero low byte, so a stock `x << 8` value is not taken for
       RATTLE's). A track uses one lane for RAT and DRIVE locks and at most
       three of the pattern's 80. The stock saves a lane's id as the low byte
       of its save table entry, which is 0 for index 69 and 1 (LFO1 SPEED) for
       index 70, both through the pattern serializer and through the working
       copy's update at every lock change (`PatternParamLocks::vfunc_17`
       `0x40040c3c` calls the lane writer `0x400dc94e`, or `0x400dc804` for all
       lanes). So RATTLE converts its lanes in both writers: their entries are
       written as unused (`ff ff`, which the stock loader skips) and their steps
       go into a typed entry `RTLK` in the track keyboard's record extension,
       which the freed 256 bytes of each such lane pay for; the pattern loader's
       hook rebuilds the lanes, the lane map and the counts. Fallback if a lane
       of 69 or 70 proves unsafe: lane 0 alone (one RATTLE control locked per
       trig), which stock saves and loads as id 0 with no conversion.
     - *The DSP follows the Sound as OVER does.* At a trig, the frame handler
       copies the trig's Sound into the track's parameter mirror when it is
       another Sound than the one in its table (`0x8000470c + 4t`, or the table
       holds 0), with `FUN_4002d438`; RATTLE takes that Sound's values at the
       same call, so it changes when and where OVER does: at the later trig of
       a queued switch that stock waits for, and not at all on a track without
       a trig (finding 384). At a trig with the same Sound the stock restores
       the parameters the last trig had locked; RATTLE restores its values. The
       due event's locks then apply on top (the second due site, `0x4002e5d2`);
       a trigless lock applies on top without a restore (the first,
       `0x4002e358`). An edit of the live kit's Sound, a reload, a load or a
       paste into it reaches the DSP at once, as the stock writes its mirror.
       After a pattern selection, before the track's next trig, the live kit's
       Sound is not the one the track plays: stock then writes only the turned
       parameter into the mirror, and RATTLE takes only the turned control
       (finding 388, owner 2026-12-02: "yes wait").
       Sound locks: the due event's Sound is the pool Sound (`+0x40`), so its
       values come from the pool slot.
     - *Ramps, as stock.* A change at a trig (another Sound, a lock, a lock's
       end) steps at the block boundary; the stock OVER stage then moves
       linearly across that one block, which RATTLE may copy for about 160
       instructions a track in such a block (optional). A change outside a
       trig glides with a one-pole of about 0.97 a block (about 22 ms), as the
       stock smoother glides an encoder turn. CAB keeps its crossfade and ROUT
       its pass through dry, at a trig as well (a route or cabinet cannot jump
       inside a block without a click).
     - *Timing.* The block interrupt handler sends the frame it built at the end
       of its previous run (`0x4002dd74`, offset 0x68, where core/dsp-link's
       `dl_frame_hook` writes the frame tail first), then applies the due events
       and builds the next frame from the smoother (`0x4002eb8c..`). RATTLE's
       update queued at a due site therefore goes out in the frame that carries
       the stock values of the same due event, written by its tail writer at the
       next send: a 2-word region of the frame tail, one track a block (tag,
       track, 36 bits of values, the step flag, a check), and a round-robin
       refresh of every track when idle (16 blocks). The kernel's receiver
       (pattern-position's early block hook, beside `_tk_pool_receive`) keeps
       the update and PRE cooks it (cook.c moved to the SHARC: about 150 cycles
       an update, at most one a block, 0.02 % of a block); window 5, `_rt_stage`
       and the ColdFire cook go. Cost: the link's chunk area shrinks from 16 to
       14 words a block, and its largest transfer from 131,072 to 114,688
       words; k tracks changing in one block reach the DSP over k blocks.
     - *Shared hooks.* core/sound-watch takes the Sound loader, writer,
       initializer and type-write entries from core/instrument-play and calls
       CANOPY's and RATTLE's clients; core/lock-watch takes the two due entries
       from CANOPY (`src-lock-capture.s`) and calls `ip_lock_capture` and
       `rattle_due`. CANOPY keeps its own store. RATTLE requires
       core/track-keyboard (the record extension and the pattern hooks).
     - *Reloads* (finding 384). Every stock reload reads the card: the
       project's slot or Temp (slot 0x80, which must carry the project's save
       stamp); the RAM working copy is not Temp. The PATTERN menu's kit reload
       reads kit record k into `0x409908e4` and loads it with `FUN_400db898`
       (the Sound loader, then the kit loader's return for `RTKT`); its
       sequence reload loads pattern record k with `0x400dc702` (the lanes and
       `RTLK`). The page reload and the track sound reload read kit record k
       from Temp into a temporary kit (`FUN_400484dc`), whose Sounds take their
       values as any kit load gives them (temporaries). The sound reload copies
       the whole Sound with the hooked memcpy, which carries the values; the
       page reload copies the page's parameters a halfword at a time, so
       RATTLE copies RAT (the extension page) or all seven (the detail view)
       from the temporary kit's Sound at the return of `FUN_400484dc`.
   - **4a. Settle the firmware facts.** The static facts are pinned in
     `tests/patchkit/test_rattle_sound_sites.py` (image bytes) and the
     emulator probes are `runtime/platform/rattle/tests/rattle-facts.device.test.ts`
     ([finding 385](../findings/385-rattle-sound-and-lock-facts.md)).
     - **Done in the emulator.** Lanes 0, 69 and 70 planted on two trigs:
       the stock applies them to the track's parameter mirror and the
       smoother, and the PCM is identical to a run without them (the floor
       between two plain runs is 0), no MIDI leaves, and nothing writes a
       Sound's 69 or 70; an OVER lock on the same trigs changes the PCM by
       12.6 dB. So the lanes 0, 69 and 70 plan holds; the lane-0 fallback is
       not needed on these grounds. The project save writes the lanes as ids
       0, 0 and 1, and a lock change reaches the working copy at once through
       `PatternParamLocks::vfunc_17` and the lane writer `0x400dc94e`: the
       conversion must sit in both lane writers (4f). A trigless lock takes
       the first due site, a note's locks the second. The handler sends its
       frame before the due events and builds the next one after them, so the
       frame tail written at the next send carries a due event's result with
       its stock values (4e). Clearing a held trig's locks (the page key and
       PLAY) takes the lanes with the others. The sound save of a held trig
       (SAVE P-LOCK AS PRESET) writes all of the trig's locks, the lanes
       included, into the saved Sound, which the Sound writer then drops for
       69 and 70 (4f gives it RATTLE's values). No SRC cell locks index 0. A
       +Drive preset uses 0x45a bytes of its 4 KiB slot (4d).
     - **Still open.** A set of a lane of 69 or 70 through the stock routine
       (its notification also reaches `FUN_400d7244`, not read); MIDI with CC
       output on; a pool save of a held trig's sound.
   - **4b. Share the Sound and due hooks.** core/sound-watch and
     core/lock-watch as above, CANOPY's behaviour unchanged. Tests: CANOPY's
     persistence, pattern-copy, copy-handoff, sound-transfer and plock device
     tests unchanged; host dispatch tests; patchkit claims. Risks: installed
     CANOPY code moves; keep the long-copy filter (finding 351: a store
     without it starved the boot); if the instrument seam changes, install the
     image and `services/instrument.dks` together.
     - **Done in the emulator** ([finding 386](../findings/386-rattle-sound-values.md)).
       `runtime/platform/sound-watch` (core/sound-watch) holds the four Sound
       entries (`sound-watch.s`) and their dispatch (`sound-watch.c`);
       `runtime/platform/lock-watch` (core/lock-watch) holds the two due
       entries and `lw_due`. Register use and replayed instructions are
       unchanged. The loader's frame keeps CANOPY's 48 payload bytes and adds 16
       for RATTLE. CANOPY's clients run first, in their old order, then
       RATTLE's (optional symbols; RATTLE has no machine-type client).
       `ip_lock_capture` gets the lock list as before, `rattle_due` the event
       record and the path (1 or 2). core/instrument-play requires both and
       keeps its C and its forwarders; the long-copy filter is unchanged
       (core/copy-watch and `sound-assoc.c`).
     - **The seam did not change.** `services/instrument/seam.toml` stays at
       version 8: the forwarders `ip_lock_capture`, `ip_sound_begin` and
       `ip_sound_end` stay in core/instrument-play's `seam.s` and are now called
       from the new modules. The image installs without a new
       `services/instrument.dks`.
     - Tests: host dispatch (`dispatch.test.ts` of both modules: both clients,
       each alone, none); the entries around the real stock loader and writer
       in the ColdFire emulator (`tests/patchkit/test_sound_watch_cf.py`: the
       stock result and bytes, a refused load, the clients' order, RATTLE's 16
       bytes intact); `runtime/platform/sound-watch/tests/watch.device.test.ts`
       (CANOPY's image part without services: trigs, a track Sound paste, a
       machine change, +Drive and pool saves and loads, a project save), with
       results identical to the image before the move; the owner's image set
       applies, with and without core/rattle.
     - **Not run: CANOPY's own device tests.** Persistence, pattern-copy,
       copy-handoff, sound-transfer and track-keyboard cannot run on this branch,
       before or after the move: the runtime refuses `canopy.dkm` because the
       track keyboard service does not load in its selection (boot detail
       E_MISSING, track-keyboard), with ARENA and STAGE room to spare.
       `canopy-plock` and `canopy-lock` need proof images that no longer exist.
   - **4c. The values with every Sound in RAM.** The store, its clients of
     core/copy-watch and core/sound-watch, the views on the live kit Sound
     (`*0x80004704 + 0x34 + 0x450t`); store.c's pattern store, the `RTTL`
     entry and the playing-table follow go. Tests: host (`tests/cf.test.ts`:
     slots, temporaries and seals, copies, fills, init, a type change keeps
     the values); emulator: track Sound copy and paste (TRK + TRIG + RECORD and
     STOP), pattern copy, paste and undo, pool save and load to a track, a
     machine change keeps RAT, a Sound init clears it.
     - **Done in the emulator** ([finding 386](../findings/386-rattle-sound-values.md)).
       `src/cf/store.c` keeps the values in bss: 2,192 slots of 8 bytes (the
       seven values and a set flag; all zero for the initial values) and 256
       temporaries of 20 bytes, sealed with the hash of the copied Sound's first
       0x140 bytes, with the page filter of `sound-assoc.c`: 22,940 bytes.
       It is a copy of CANOPY's association store, not a generic one: CANOPY's
       slot carries the sequence number its instances follow (`sa_seq`,
       `sa_put`, in the instrument seam's image table), RATTLE's slot is the
       payload alone, so a shared version would have changed installed CANOPY
       code and the seam. The clients: core/copy-watch (`rattle_copied`,
       `rattle_cleared`: every copy or fill of at least one Sound; RATTLE sets
       `cw_long_watch` once it has read the kit table and pool literals) and
       core/sound-watch (`rattle_sound_init` clears; `rattle_sound_load_*` set a
       successfully loaded Sound's values from its record; no type-write
       client). The views edit the track's Sound in the live kit
       (`*0x80004704 + 0x34 + 0x450 t`, finding 61; the object of
       `cf.project.fn.active_kit` is another one). Until 4e, `rattle_follow` sends a track the
       values of that Sound through window 5 when they change (the record's
       owner byte is the kit).
     - **Removed:** the pattern store (the 18,692-byte heap block), the `RTTL`
       entry with its writer and reader in core/track-keyboard, the pattern
       reset and track clear calls, the playing-table follow and the pattern
       working-copy write. The track keyboard's typed entries after `TKPT` stay
       for `RTLK` (4f). core/rattle no longer uses the firmware heap, the
       playing table, core/pattern-position or core/track-keyboard.
     - **The values do not survive a save yet.** Nothing writes them to the
       card before 4d, and a successful Sound load clears them, as the record
       has no RATTLE payload yet: a project or kit load, a kit reload, a +Drive
       load and the temporary kit of the page and sound reloads. Expected for
       this step; 4d gives the records their payload.
     - Tests: host (`tests/cf.test.ts`, the store through the real dispatch of
       `copy-watch.c` and `sound-watch.c`: slots, temporaries and seals, kit,
       Sound, clipboard and undo copies, the pool, fills, the initializer, a
       type change that keeps the values, loads, the 257th temporary, the
       follow and an edit); emulator (`tests/rattle-values.device.test.ts`,
       replacing `rattle-persist`): the views edit the live kit's Sound, a track
       Sound copy and paste takes the copy-time values, a machine change keeps
       RAT, a pool save and load onto another track, a pattern copy, paste and
       undo carry each track's values with the kit, the page's copy, paste and
       clear carry H and randomize leaves it, a +Drive load leaves none. No
       panel gesture in these runs called the Sound initializer (finding 386),
       so "a Sound init clears it" is proved on the host only.
     - Cost: with the owner's image set and core/rattle, cf.expansion holds
       541,704 of 1,396,736 bytes (step 4: 519,304; 4b: 519,864). core/rattle's
       object has 12,576 bytes of text (-242) and 24,681 of bss (+22,959, the
       store). core/copy-watch loses 44 bytes of text, and core/track-keyboard's
       image object 408 of text and 396 of bss (the entry buffers). The 18,692-byte
       heap block of step 4 is gone.
   - **4d. The values with the Sound on the card.** The payload, `RTKT`,
     `RTPL`; hooks: the Sound writer and loader (4b), the kit save site
     `0x400dbee4` and a new kit-loader return, the project serializer before its
     header store and a new project-loader return; the working copy's kit and
     pool records written two seconds after a change (arena `0x4099d588` +
     0x110 + the file offset), as `tk_pattern_fw_work_write` does. The preset
     trailer for CANOPY and RELAY Sounds: hooks on the two length arguments
     0x45a of the slot writer `FUN_401309a6` and reader `FUN_4012f8c0` let the
     RATTLE values follow the Sound record in the slot's 2,982 unused bytes
     (finding 385). The owner decided this on 2026-12-02: "If there's no spare
     room it's fine", and there is room. Losing those presets' values remains
     the fallback only if the file system's handling of the slot's last sector
     rules the hooks out (finding 385, open). Tests: host codecs;
     emulator: save, cold boot and stock load of plain and CANOPY tracks; the
     PATTERN menu's kit reload, the track sound reload and the page reload
     restore the saved values (from Temp); a +Drive preset of a plain Sound and
     of a CANOPY Sound (the trailer), with the slot's last sector read back; the
     pool across a save; a restart with `DKRT_SAVE_MODE` 2; a project opened on
     an image without core/rattle plays as stock. Risks: stock firmware saves
     keep stale tails (the seals catch a replaced Sound).
     - **Done in the emulator** ([finding 387](../findings/387-rattle-card-values.md)).
       core/rattle's `src/cf/card.c` and `card.s`: the payload and the three
       entries as designed, `RTKT` (at most 155 bytes), `RTPL` (37 Sounds) and
       the +Drive trailer `RTPR` (18 bytes at slot + 0x45a), each value set of a
       taken record sealed with a 16-bit hash of the record as written. Hooks
       (`ports/fw/project.toml`, `storage.toml`): the kit serializer's tail
       store `0x400dbee4`; wrappers of the kit loader `0x400db898`, the pool
       serializer `0x400dbd7c` and the project loader `0x400df95a`; the preset
       slot's sector write (`0x40130a1e`) and read (`0x4012f91c`). `RTPL` is
       written at the pool serializer's return, not before the project
       serializer's header store: that store runs only with flag 0x40, and the
       pool's mirror job (the working copy) calls the pool serializer alone.
       Every caller of the kit serializer gives a record of 0x5800 bytes.
     - **The preset slot's last sector.** The block write sends whole sectors,
       so a stock save writes three sectors of the slot, the rest of the third
       from leftover memory, and sectors 3..7 never. The trailer lies in that
       rest: the hooks cost no sector, and the fallback (losing a CANOPY or
       RELAY preset's values) is not needed.
     - **The working copy.** A view's edit marks its kit or the pool; two
       seconds after the last edit the image tick writes their records there.
       Stock changes are left to the firmware's own mirror, which runs the
       serializer hooks.
     - **Reloads.** The kit reload and the track sound reload restore RATTLE
       from Temp through the loader hooks (in the emulator: FUNC + NO on the
       main screen, the pattern reload, whose kit path is the PATTERN menu's
       kit reload `FUN_40044536`; TRK + TRIG + NO). The page reload's restore
       stays with step 4g: it copies the page's stock parameters, and RAT kept
       its value in the run. The temporary kit's Sounds have their values from
       Temp (sealed temporaries) until `FUN_400484dc` releases the kit, before
       it returns.
     - Tests: host (`tests/cf.test.ts`, the card cases of the harness);
       emulator (`tests/rattle-card.device.test.ts`, plain tracks 209 s, CANOPY
       tracks 212 s): the working copy and a restart with `DKRT_SAVE_MODE` 2, the
       pool, a +Drive preset of a plain and of a CANOPY Sound (the trailer read
       back from the slot's third sector on the card), a project save, the kit
       and track sound reloads, a cold boot and the stock load of plain and
       CANOPY tracks, the project on an image without core/rattle (track 1's
       parameters as with RATTLE, parameter 0 zero, no fault). `rattle-values`
       now expects the +Drive load to take the payload.
     - **Fixed after review:** a preset's trailer applies only to the one Sound
       load from its read's buffer and is consumed there (the stock +Drive load
       is one read and one load); before, a later kit reload of the same record
       took it back on a track whose values had been set back (finding 387).
     - **Not done:** the page reload's restore (4g); the pool entry and a RELAY
       Sound in the emulator (host only); hardware.
     - Cost: cf.expansion 546,740 of 1,396,736 bytes with the owner's image set
       (4c: 541,704). No seam changed; the image installs alone.
   - **4e. The DSP follows the Sound.** The ColdFire part (the copy client at
     `FUN_4002d438`, the due client, the UI pass for edits, the queue, the
     tail writer) and the kernel part (receiver, cook, step and glide) as
     above. Tests: rig (the SHARC cook equals the ColdFire model within 1e-6; a
     step at a block boundary; the glide's time constant; the receiver's tag,
     check and refresh); emulator against stock OVER on the same tracks: a
     queued switch (RATTLE changes in the frame where OVER does, on the track
     with trigs, and not on the track without), stopped (a pattern selection
     changes nothing, a trig copies, an encoder turn applies at once), the
     recovery after a DSP reset; RATTLE's stats rows idle and per update.
     Risks: the link's chunk area and largest transfer; the skew of k
     simultaneous changes.
     - **The frame region** ([finding 388](../findings/388-rattle-frame-region.md)).
       The 2-word region does not fit beside CANOPY: with core/track-keyboard
       linked, core/dsp-link leaves a chunk area of 19 words, of which
       CANOPY's glide frame takes 18 while the link is idle. RATTLE takes
       tail word 18 and the pad halfword before the tail instead (48 bits:
       DRIVE, TONE, SAG, RAT, CAB x OUT x ROUT in 8 bits, the track, the step
       flag, a 7-bit check). No stock code reads the pad (the DSP database;
       test/frame-pad-probe writes it every block and no sample, mirror or
       frame byte changes); the link's chunk payload is 15 words.
     - **Done in the emulator** (finding 388). ColdFire (`src/cf/follow.c`,
       `follow.s`): the copy client at `FUN_4002d438` (hook
       `cf.param.hook.mirror_copy`) queues a trig's Sound as a step;
       `rattle_due` steps a glided track at its next note; the UI pass and
       the views' edits queue glides; a track follows the Sound its last trig
       copied, and an edit of another Sound (after a pattern selection) gives
       it only the turned control, as stock OVER; the tail writer sends steps
       first, then glides, else a round-robin refresh (16 blocks). SHARC:
       `_rattle_receive` in core/pattern-position's early hook keeps an update
       whose check and
       range hold and that is new for its track; the PRE call cooks it
       (cook.c's arithmetic, bit for bit on the rig); a step takes the targets
       at the block (the mix linearly across it), a glide moves 3 % a block
       (22 ms). Window 5's buffer `_rt_stage`, link.c and the ColdFire cook
       went (cook.c stays as the host model).
     - Tests: host (`tests/cf.test.ts`); rig (`tests/follow.rig.test.ts`: the
       cook on 224 value sets, the receiver, a step, the glide's time
       constant, the costs); emulator (`tests/rattle-follow.device.test.ts`:
       a queued switch frame by frame, where RATTLE's step for track 1 is in
       the same frame as stock OVER's change, 592 frames after the boundary,
       and track 2 without trigs keeps both; stopped selections, a trig and a
       turn; an edit after a selection, stopped and playing, against stock
       OVER and BR; the DSP's state wiped and brought back by the refresh; the
       stats rows). The kernel's device tests write records directly
       (`tests/dsp-record.ts`).
     - Cost: an idle block 159 rig instructions (122 before: the receiver's
       repeat is 41), a block with an update +611 (the publish was +482), the
       cook 214; cf.expansion 541,220 of 1,396,736 (546,740).
     - **Differs from the plan:** 48 bits instead of two words; only the
       mix ramps inside a step block; the DSP reset tested as RATTLE's DSP state
       wiped (core/dsp-link stops sending after a real one). Window 5 was
       left in core/dsp-link without a user, then removed (owner, 2026-12-02).
   - **4f. Parameter locks.** The lane codes; a turn with trigs held writes
     them through `0x40054ad4` for every held step (validated first, rolled
     back on a full pattern) and marks the step edited; live recording on the
     playing step; an encoder press clears; the due client applies them; the
     lane conversion in `0x400dc94e` and `0x400dc804`, `RTLK` and the rebuild
     on load; the preset save of a held trig (`0x40047d00` writes every index
     0..70 of the trig into the saved Sound) gets back the Sound's 0, 69 and 70
     and the locked values as the saved Sound's. Tests: host codecs, `RTLK`
     sparse and dense, the rebuild, capacity; emulator: a held turn on step 5
     records RAT 100 and playback applies it in the frame of an OVER lock on
     the same trig, the next trig restores; a trigless lock holds until the
     next note trig; several held trigs; live recording; clear; trig, track and
     pattern copy, paste and undo; save, cold boot and load; the working copy
     after a lock change and a restart with `DKRT_SAVE_MODE` 2; a sound lock
     plays the pool Sound's values; CANOPY's packed locks beside RATTLE's; the
     80-lane refusal. Risk: a lane write that escapes both converted writers
     would turn a lane of 70 into an LFO1 SPEED lock.
     - **Done in the emulator** ([finding 389](../findings/389-rattle-parameter-locks.md)).
       RATTLE's locks are stock lock lanes of the track, (t, 0) RAT and DRIVE,
       (t, 69) TONE and SAG, (t, 70) CAB, OUT and ROUT, each step a 15-bit code
       whose low byte is never 0 (`src/cf/lock.c`). Both stock lane writers
       write them as unused entries (a hook at the entry of `0x400dc94e`, a
       replacement of `0x400dc804`) and leave their payloads to the track
       keyboard's record stream, which carries the steps in a typed entry
       `RTLK`; the pattern loader's hook rebuilds the lanes from it. A held
       turn writes a lock on every held step through `0x40054ad4` (checked
       first, rolled back on a full pattern: "Lock mem full!"); live recording
       is the stock's (the Sound and the playing step); an encoder released
       with trigs held clears its control's locks; the due client decodes them
       at both due sites; the preset save of a held trig (`0x40047d00`) gives
       the saved Sound its 0, 69 and 70 back and the trig's RATTLE values.
     - Tests: host (`tests/cf.test.ts`); emulator (seven files
       `tests/rattle-locks-*.device.test.ts` that Nx runs in parallel: held
       turns and playback, trig copies, track and pattern copies, live
       recording and 80 lanes, presets and the working copy, the cold boot,
       beside CANOPY): every item above but the sound lock, which the host
       covers (the stock PRESET POOL list took no panel turn in the emulator).
     - Cost: cf.expansion 571,572 of 1,396,736 (main 553,892); `RTLK`'s
       buffer is 11,626 bytes of bss.
     - **Differs from the plan:** live recording changes the Sound, as the
       stock's does; the clear is the encoder's release; `RTLK` is built with
       interrupts masked (its time on the DTII: step 4h).
   - **4g. The views.** Held-trig values and the lock highlight on H and in
     the detail view; page copy, paste and clear with trigs held; the page
     reload (FX and NO) restores RAT on the extension page and all seven in
     the detail view from Temp, as the stock page reload. Tests:
     `rattle-ui.device.test.ts` and `rattle-ui-sends.device.test.ts`
     extended (frames; beside a send cell, a held trig shows no lock there).
     - **Done in the emulator** ([finding 390](../findings/390-rattle-lock-views.md)).
       With trigs held (or live recording, on the playing step) H and the
       detail view show the first held trig's values, its locks over the
       Sound's, and invert a locked cell's value box; the help header shows
       the same value. RECORD, STOP and PLAY with a trig held are the stock's
       trig copy, paste and clear, which carry RATTLE's lanes; RATTLE's own
       page operations run only with no trig held. The page reload restores
       RAT on the extension page and all seven values in the detail view from
       the temporary kit's Sound, through a hook where `FUN_400484dc`
       releases that kit (`0x40048726`, `cf.project.hook.reload_release`).
     - Tests: `rattle-ui.device.test.ts` (the held frame and highlight, the
       detail view, the release's clear, the trig operations, both page
       reloads); `rattle-ui-sends.device.test.ts` (beside two send cells a
       held trig with lanes 0, 69 and 70 draws A and B as with none held).
       The sends test boots since the fix of the instrument seam's absent
       registry reply ([finding 391](../findings/391-rattle-lock-cost.md)).
     - Cost: cf.expansion 572,260 of 1,396,736.
     - **Differs from the plan:** page copy, paste and clear with trigs held
       are the stock's trig operations, not RATTLE's page operations.
   - **4h. Measure and record.** cf.expansion, bss, DSP PM and DM, cycles,
     the link's chunk size, a dense pattern; the owner's image set fits
     (`patchkit apply`); a finding; this plan.
     - **Done** ([finding 391](../findings/391-rattle-lock-cost.md)). The
       owner's image set fits: cf.expansion 595,540 of 1,396,736 (main
       553,892), the container 442.9 KB free, `dsp.l1` and `dsp.l2` as main
       (no DSP code in 4f to 4h), the chunk payload still 15 words. A dense
       pattern (48 lanes, every step) is an `RTLK` of 11,626 bytes. Its build
       took 1,040,100 instructions in the emulator with interrupts masked;
       both writers of the track keyboard now build it before they mask them,
       each in a buffer of its own (8,629 instructions left masked). The
       install on the owner's DTII is rehearsed in the emulator.
     - **Found on the way:** in an image with core/midi-events (so with
       core/track-keyboard) and no `instrument.dks` loaded, no legacy DSP
       part loaded: the fork's instrument seam answered -1 for the
       unavailable registry reply, against the SDK's contract (0). Fixed in
       this branch (`services/instrument/seam.toml`, then its generator).
     - **Open:** the hardware measurements listed in finding 391.
   - **LFO and MIDI CC** (not requested). An LFO would need a fork destination
     in the LFO DEST list, the ColdFire LFO's output for that destination, an
     update a block for each modulated track (a wider frame region) and a cook
     a block for it (about 150 cycles a track). MIDI CC would need a CC map for
     the seven controls, core/midi-events' input hook, and CC out on turns.
5. **Measure on the full configuration.** Hold the provisional ceiling of
   five percentage points of peak DTII DSP load (about 33,300 cycles a
   block) at 16 active stereo tracks against a matched worst-case baseline.
   Also run the owner's CANOPY ARP and POLY pattern with RATTLE engaged on
   its audio tracks. Run bounded paired A/B captures with every insert
   bypassed and with every insert engaged. Count DSP voice starts per note
   as finding 377 does; a lost note-on does not show as an underrun. Cold
   boot the device's full module selection plus RATTLE inside the 440 KiB
   arena and list the modules in the receipt. Record ColdFire expansion,
   largest free arena block, and DSP placement separately. Use the measured
   budget to decide whether the shaper or cabinet design needs trimming
   before device verification.
   [Paired benchmark tool](../../tools/devtools/coupled_ab.py)

## Release checks

- With `RAT` at 0, bypass PCM matches the baseline bit for bit (maximum
  error 0.0) in both route settings after ramps settle. At full blend, OUT
  changes only the wet level.
- With RATTLE admitted and `RAT` at 0 on every track, settled idle DSP
  matches the baseline. With `RAT` above 0 on silent tracks, it returns to
  the baseline once the tails decay.
- With matched settings on two tracks, a resonant sweep produces different
  PRE and POST output at equal loudness. Only the assigned track changes.
  Confirm the expected downstream sends and check the USB track tap against
  the stock tap's position.
- Dry-to-wet moves, route changes, CAB changes, note starts, and pattern
  switches are click-free and stay within the output gain budget. Test
  silence, transients, sustained bass, and asymmetric stereo input at
  maximum DRIVE and SAG.
- A pink-noise blend sweep of `RAT` from 0 to 127 at low, middle, and
  maximum DRIVE never falls more than 3 dB below the quieter of dry and wet
  at any frequency (provisional; set the final level in step 2).
- At maximum DRIVE, RATTLE aliases no more than stock OVER at maximum.
- A RATTLE lock and an OVER lock on the same trig reach the DSP in the same
  frame, and a queued switch changes RATTLE where it changes OVER.
- A sound-locked trig plays the pool Sound's RATTLE values.
- The sound works on stock and custom machines whose voice blocks reach the
  verified insert sites. Compare settled idle DSP, one engaged stereo
  track, and 16 engaged stereo tracks. Check the CPU/DSP harness for
  underruns or faults. On the owner's CANOPY ARP and POLY pattern, voice
  starts per note with RATTLE engaged match RATTLE bypassed. Listen on the
  DTII before release.
- Headless UI and device tests cover the track FX slot, press-to-open,
  live edits, NO, per-track isolation, the trig-held turn, and the
  save/copy lifecycle. The sound review includes a drum loop, sustained
  bass, and a resonant sweep at matched output levels.

## Open decisions

- **Budget order.** Let CANOPY and chord copies yield to RATTLE, or cap the
  number of engaged tracks (DSP budget).
- **Display code.** `RAT` reads as the ProCo RAT pedal, a different-sounding
  distortion. Keep it or pick another code before the UI strings land.
- **Lock lanes.** Lanes 0, 69 and 70 (every control lockable on every trig,
  the lane conversion in both stock lane writers, core/track-keyboard
  required), or lane 0 alone (one RATTLE control locked per trig, no
  conversion). Step 4a found the three lanes harmless at playback (finding
  385); what they cost is the conversion. Decided: lanes 0, 69 and 70, built in step 4f
  (finding 389).
- **RAM lanes.** In RAM RATTLE's locks are stock lock structures that hold
  RATTLE's codes, as CANOPY's packed locks do; on the card nothing of them is
  in a field stock reads. Confirm that this reading of the rule stands. Decided: it stands (step 4f).
- **CANOPY and RELAY presets.** Decided 2026-12-02. The owner said "If there's
  no spare room it's fine". Each +Drive preset slot has 2,982 unused bytes
  (finding 385), so 4d carries the RATTLE values of CANOPY and RELAY Sounds in a
  trailer there, through hooks on the slot writer's and reader's lengths. The
  loss of those values is the fallback only, if the file system's handling of
  the slot's last sector rules the hooks out. Done in step 4d (finding 387):
  the trailer sits in the rest of the slot's third sector, which a stock save
  fills with leftover memory, so the fallback is not needed.
- **Frame region.** Two words (one track a block) against three or four
  (two or three tracks a block, a smaller link chunk). Decided in step 4e
  (finding 388): two words do not fit beside CANOPY's glide frame, so one
  word and the pad halfword before the tail, 48 bits.
- **Lockable controls.** Whether CAB and ROUT take locks: a ROUT lock passes
  through dry at each locked trig. Decided: every control takes locks, CAB and
  ROUT included (step 4f).
