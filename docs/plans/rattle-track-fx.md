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
so no Sound index is left for `RAT`. Its value lives in RATTLE's per-track
record. Like the send knobs, `RAT` takes no parameter lock, LFO, or MIDI CC:
a trig-held turn changes the amount and records nothing. Press-and-turn keeps
its coarse step. Page copy and paste carry H with the page and sound reload
restores it. Randomize leaves H alone so it cannot jump into full breakup.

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
   trig-held turn records no lock and sends no MIDI, that the detail view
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
     amount, writes no lock and sends no MIDI; the held step is marked edited,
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
4. **Persist the track settings.** Store the seven values in a versioned
   per-track entry associated with the pattern's track. This differs from
   the send amounts on cells A and B, which are global settings: `RAT`
   changes with the pattern and the send amounts do not. RATTLE does not
   travel with Sound save and load, the sound pool, or sound locks, and no
   RATTLE byte goes into an Elektron file. A project opened on stock
   firmware loses RATTLE and otherwise loads. Read a missing entry as the
   defaults and preserve all unrelated state when saving. Check capacity on
   a dense pattern before selecting the storage location. Use a distinct
   typed entry and the existing save, copy, and undo observation paths.
   Verify old-project load, working-copy recovery after restart, pattern and
   track copy/paste, clear, undo, and a queued pattern switch between
   different RATTLE settings.
   [Track Keyboard pattern storage](../../runtime/platform/track-keyboard/src/track-pattern-fw.c) ·
   [Copy hooks](../../runtime/platform/copy-watch) ·
   [Sound persistence precedent](../findings/351-canopy-sound-persistence.md)
   - **Done in the emulator** ([finding 384](../findings/384-rattle-pattern-values.md)).
     The values of each pattern's tracks are a typed entry, `RTTL` (version
     1), after the track keyboard's record in the extension of the pattern's
     record (finding 371): the bytes the stock loader skips. They go with the
     project save and load, the pattern reload and the working copy, and
     stock firmware drops them. In memory they are one heap block
     (`src/cf/store.c`), taken at the first value that is not the initial
     one. core/copy-watch carries them with pattern and track copies, the
     clipboards and undo; core/track-keyboard's hooks with the record, the
     pattern reset and the track clear. A track plays the values of the
     pattern its current step belongs to (stopped: the scheduled pattern),
     so a queued switch changes each track's record at the switch, within a
     UI pass; no record is staged ahead. Every change but a load marks the
     pattern, and its working copy is written two seconds after the last
     change, because the firmware does not see a RATTLE change. The views show the values of the
     pattern the track plays. The Track FX page's copy, paste and clear (the
     FX key held and RECORD, STOP or PLAY) carry H; randomize and the page
     reload leave it. Dense pattern: the tail's 302 bytes hold the largest
     entry (123 bytes) beside a keyboard record of up to 179 bytes; beyond
     that the entry is left out of that save. Tests:
     `runtime/platform/rattle/tests/rattle-persist.device.test.ts`, the store
     cases of `tests/cf.test.ts`, and `native_record_entries` of the track
     keyboard's host tests.
   - **Still open.** Hardware. The plan's "no RATTLE byte goes into an
     Elektron file" is read as no byte in a field the stock format defines:
     the entry is in the project's pattern records, where stock firmware
     skips it (owner decision). A pattern too dense for both records says
     nothing on the panel. The pattern reload is a static reading, not
     driven in the emulator.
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
